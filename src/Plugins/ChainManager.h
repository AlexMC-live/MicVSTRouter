#pragma once
#include "Audio/AudioEngine.h"
#include "Plugins/PluginHost.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include <atomic>
#include <functional>
#include <memory>
#include <vector>

namespace mvr
{

// Окно с родным GUI VST3-плагина
class PluginEditorWindow : public juce::DocumentWindow
{
public:
    PluginEditorWindow(const juce::String& name,
                       juce::AudioProcessorEditor* editor,
                       std::function<void()> onClosed);
    void closeButtonPressed() override;

private:
    std::function<void()> closeCallback;
};

struct ChainNode
{
    uint64_t id = 0;
    juce::PluginDescription description;
    std::unique_ptr<juce::AudioPluginInstance> instance;
    std::atomic<bool> bypassed { false };
    std::unique_ptr<PluginEditorWindow> editorWindow;
    int activeChannels = 2;
    bool monoOutput    = false;

    ~ChainNode()
    {
        editorWindow.reset(); // окно закрываем раньше, чем уничтожается плагин
    }
};

// Упорядоченная цепочка VST3. Любое изменение публикует новый неизменяемый
// ChainSnapshot в AudioEngine без блокировок.
class ChainManager
{
public:
    ChainManager(PluginHost& hostRef, AudioEngine& engineRef);
    ~ChainManager();

    bool addPlugin(const juce::PluginDescription& desc,
                   juce::String& errorOut,
                   const juce::MemoryBlock* initialState = nullptr,
                   bool bypassed = false);
    void removePlugin(int index);
    void movePlugin(int fromIndex, int toIndex);
    void clearChain();

    void setPluginBypass(int index, bool shouldBypass);
    bool isPluginBypassed(int index) const;
    void togglePluginEditor(int index);

    // Переподготовка плагинов при смене частоты/буфера (на время подготовки движок останавливается)
    void prepareChainForAudio(double sampleRate, int blockSize);
    void publishSnapshotToEngine();

    int getNumPlugins() const noexcept { return static_cast<int>(nodes.size()); }
    const ChainNode* getNode(int index) const;
    int getPluginLatencySamples(int index) const;

    std::function<void()> onChainChanged;

private:
    PluginHost& host;
    AudioEngine& engine;
    std::vector<std::shared_ptr<ChainNode>> nodes;
    uint64_t nextNodeId = 1;
};

} // namespace mvr
