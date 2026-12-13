#include "Plugins/ChainManager.h"

namespace mvr
{

PluginEditorWindow::PluginEditorWindow(const juce::String& name,
                                       juce::AudioProcessorEditor* editor,
                                       std::function<void()> onClosed)
    : juce::DocumentWindow(name, juce::Colours::darkgrey,
                           juce::DocumentWindow::minimiseButton | juce::DocumentWindow::closeButton),
      closeCallback(std::move(onClosed))
{
    setUsingNativeTitleBar(true);
    setContentOwned(editor, true);
    setResizable(editor->isResizable(), false);
    centreWithSize(getWidth(), getHeight());
    setVisible(true);
    toFront(true);
}

void PluginEditorWindow::closeButtonPressed()
{
    setVisible(false);
    if (closeCallback)
        closeCallback(); // окно удаляется асинхронно, не внутри собственного обработчика
}

ChainManager::ChainManager(PluginHost& hostRef, AudioEngine& engineRef)
    : host(hostRef), engine(engineRef)
{
}

ChainManager::~ChainManager()
{
    onChainChanged = nullptr;
    clearChain();
}

bool ChainManager::addPlugin(const juce::PluginDescription& desc,
                             juce::String& errorOut,
                             const juce::MemoryBlock* initialState,
                             bool bypassed)
{
    auto instance = host.createPluginInstance(desc, engine.getCurrentSampleRate(),
                                              engine.getCurrentBlockSize(), errorOut);
    if (instance == nullptr)
        return false;

    if (initialState != nullptr && initialState->getSize() > 0)
        instance->setStateInformation(initialState->getData(), static_cast<int>(initialState->getSize()));

    auto node = std::make_shared<ChainNode>();
    node->id             = nextNodeId++;
    node->description    = desc;
    node->activeChannels = (instance->getMainBusNumInputChannels() == 1 && instance->getMainBusNumOutputChannels() == 1) ? 1 : 2;
    node->monoOutput     = (instance->getMainBusNumOutputChannels() == 1);
    node->bypassed.store(bypassed, std::memory_order_relaxed);
    node->instance       = std::move(instance);

    nodes.push_back(std::move(node));
    publishSnapshotToEngine();

    if (onChainChanged)
        onChainChanged();
    return true;
}

void ChainManager::removePlugin(int index)
{
    if (index < 0 || index >= static_cast<int>(nodes.size()))
        return;

    nodes[static_cast<size_t>(index)]->editorWindow.reset();
    nodes.erase(nodes.begin() + index);

    // Старый снимок (а с ним и удалённый плагин) уничтожится в GUI-потоке после смены снимка
    publishSnapshotToEngine();

    if (onChainChanged)
        onChainChanged();
}

void ChainManager::movePlugin(int fromIndex, int toIndex)
{
    const int count = static_cast<int>(nodes.size());
    if (fromIndex < 0 || fromIndex >= count || toIndex < 0 || toIndex >= count || fromIndex == toIndex)
        return;

    auto moved = std::move(nodes[static_cast<size_t>(fromIndex)]);
    nodes.erase(nodes.begin() + fromIndex);
    nodes.insert(nodes.begin() + toIndex, std::move(moved));

    publishSnapshotToEngine();

    if (onChainChanged)
        onChainChanged();
}

void ChainManager::clearChain()
{
    for (auto& n : nodes)
        n->editorWindow.reset();

    nodes.clear();
    publishSnapshotToEngine();

    if (onChainChanged)
        onChainChanged();
}

void ChainManager::setPluginBypass(int index, bool shouldBypass)
{
    if (index < 0 || index >= static_cast<int>(nodes.size()))
        return;

    nodes[static_cast<size_t>(index)]->bypassed.store(shouldBypass, std::memory_order_relaxed);
    publishSnapshotToEngine(); // пересчёт суммарной задержки

    if (onChainChanged)
        onChainChanged();
}

bool ChainManager::isPluginBypassed(int index) const
{
    if (index < 0 || index >= static_cast<int>(nodes.size()))
        return false;
    return nodes[static_cast<size_t>(index)]->bypassed.load(std::memory_order_relaxed);
}

void ChainManager::togglePluginEditor(int index)
{
    if (index < 0 || index >= static_cast<int>(nodes.size()))
        return;

    auto& node = nodes[static_cast<size_t>(index)];
    if (node->editorWindow != nullptr)
    {
        node->editorWindow.reset();
        return;
    }

    if (node->instance == nullptr)
        return;

    juce::AudioProcessorEditor* editor = node->instance->hasEditor()
        ? node->instance->createEditorIfNeeded()
        : new juce::GenericAudioProcessorEditor(*node->instance);

    if (editor == nullptr)
        return;

    std::weak_ptr<ChainNode> weakNode = node;
    node->editorWindow = std::make_unique<PluginEditorWindow>(
        node->description.name,
        editor,
        [weakNode]()
        {
            juce::MessageManager::callAsync([weakNode]()
            {
                if (auto locked = weakNode.lock())
                    locked->editorWindow.reset();
            });
        });
}

void ChainManager::prepareChainForAudio(double sampleRate, int blockSize)
{
    if (nodes.empty())
        return;

    // Пока плагины переинициализируются, аудио-callback снят (removeAudioCallback ждёт его завершения)
    engine.stop();

    for (auto& node : nodes)
        if (node->instance != nullptr)
            node->instance->prepareToPlay(sampleRate, PluginHost::getMaxBlockSizeFor(blockSize));

    publishSnapshotToEngine();
    engine.start();
}

void ChainManager::publishSnapshotToEngine()
{
    auto* snap = new ChainSnapshot();
    snap->slots.reserve(nodes.size());
    snap->lifetimeGuards.reserve(nodes.size());

    int totalLat = 0;
    int maxLat   = 0;

    for (const auto& node : nodes)
    {
        PluginSlotRef ref;
        ref.plugin      = node->instance.get();
        ref.bypassed    = &node->bypassed;
        ref.numChannels = node->activeChannels;
        ref.monoOutput  = node->monoOutput;

        snap->slots.push_back(ref);
        snap->lifetimeGuards.push_back(node);

        if (!node->bypassed.load(std::memory_order_relaxed) && node->instance != nullptr)
        {
            const int lat = node->instance->getLatencySamples();
            totalLat += lat;
            maxLat = juce::jmax(maxLat, lat);
        }
    }

    snap->totalPluginLatencySamples     = totalLat;
    snap->maxSinglePluginLatencySamples = maxLat;

    engine.submitChainSnapshot(snap);
}

const ChainNode* ChainManager::getNode(int index) const
{
    if (index < 0 || index >= static_cast<int>(nodes.size()))
        return nullptr;
    return nodes[static_cast<size_t>(index)].get();
}

int ChainManager::getPluginLatencySamples(int index) const
{
    if (const auto* n = getNode(index))
        return n->instance ? n->instance->getLatencySamples() : 0;
    return 0;
}

} // namespace mvr
