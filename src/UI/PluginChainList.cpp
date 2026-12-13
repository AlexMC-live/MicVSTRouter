#include "UI/PluginChainList.h"
#include "Core/Text.h"

namespace mvr
{

PluginChainList::SlotRow::SlotRow(int idx, const juce::String& name, double latencyMs, bool bypassed,
                                  std::function<void(int)> onToggleBypass,
                                  std::function<void(int)> onOpenGui,
                                  std::function<void(int)> onRemove)
    : slotIndex(idx), pluginLatencyMs(latencyMs), isBypassed(bypassed)
{
    dragHandle.setText("=", juce::dontSendNotification);
    dragHandle.setJustificationType(juce::Justification::centred);
    dragHandle.setColour(juce::Label::textColourId, juce::Colours::grey);
    dragHandle.setInterceptsMouseClicks(false, false);
    addAndMakeVisible(dragHandle);

    nameLabel.setText(juce::String(idx + 1) + ". " + name, juce::dontSendNotification);
    nameLabel.setColour(juce::Label::textColourId, bypassed ? juce::Colours::grey : juce::Colours::white);
    nameLabel.setInterceptsMouseClicks(false, false);
    addAndMakeVisible(nameLabel);

    latencyLabel.setText(juce::String(latencyMs, 1) + " ms", juce::dontSendNotification);
    latencyLabel.setJustificationType(juce::Justification::centredRight);
    latencyLabel.setColour(juce::Label::textColourId,
                           latencyMs > 10.0 ? juce::Colour(0xffff9f43) : juce::Colours::lightgrey);
    latencyLabel.setInterceptsMouseClicks(false, false);
    addAndMakeVisible(latencyLabel);

    bypassBtn.setColour(juce::TextButton::buttonColourId,
                        bypassed ? juce::Colour(0xffc97a00) : juce::Colour(0xff2c3340));
    bypassBtn.onClick = [idx, onToggleBypass]() { onToggleBypass(idx); };
    addAndMakeVisible(bypassBtn);

    guiBtn.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff2b5876));
    guiBtn.onClick = [idx, onOpenGui]() { onOpenGui(idx); };
    addAndMakeVisible(guiBtn);

    delBtn.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff7f2a2a));
    delBtn.onClick = [idx, onRemove]() { onRemove(idx); };
    addAndMakeVisible(delBtn);
}

void PluginChainList::SlotRow::paint(juce::Graphics& g)
{
    auto b = getLocalBounds().reduced(2).toFloat();
    g.setColour(isBypassed ? juce::Colour(0xff1e2128) : juce::Colour(0xff252b36));
    g.fillRoundedRectangle(b, 5.0f);

    if (pluginLatencyMs > 10.0 && !isBypassed)
    {
        g.setColour(juce::Colour(0xffff9f43).withAlpha(0.6f));
        g.drawRoundedRectangle(b, 5.0f, 1.2f);
    }
}

void PluginChainList::SlotRow::resized()
{
    auto r = getLocalBounds().reduced(6, 6);
    dragHandle.setBounds(r.removeFromLeft(22));
    delBtn.setBounds(r.removeFromRight(30));
    r.removeFromRight(4);
    guiBtn.setBounds(r.removeFromRight(36));
    r.removeFromRight(4);
    bypassBtn.setBounds(r.removeFromRight(44));
    r.removeFromRight(6);
    latencyLabel.setBounds(r.removeFromRight(58));
    nameLabel.setBounds(r);
}

void PluginChainList::SlotRow::mouseDrag(const juce::MouseEvent& e)
{
    if (e.getDistanceFromDragStart() < 6)
        return;

    if (auto* container = juce::DragAndDropContainer::findParentDragContainerFor(this))
        if (!container->isDragAndDropActive())
            container->startDragging(juce::var(slotIndex), this);
}

PluginChainList::PluginChainList(ChainManager& chainRef, AudioEngine& engineRef)
    : chain(chainRef), engine(engineRef)
{
}

void PluginChainList::rebuildRows()
{
    rows.clear();
    const double sr = engine.getCurrentSampleRate();

    for (int i = 0; i < chain.getNumPlugins(); ++i)
    {
        const auto* node = chain.getNode(i);
        if (node == nullptr)
            continue;

        const double latMs = sr > 0.0 ? (chain.getPluginLatencySamples(i) * 1000.0 / sr) : 0.0;

        auto* row = new SlotRow(
            i, node->description.name, latMs, chain.isPluginBypassed(i),
            [this](int idx) { chain.setPluginBypass(idx, !chain.isPluginBypassed(idx)); },
            [this](int idx) { chain.togglePluginEditor(idx); },
            [this](int idx) { chain.removePlugin(idx); });

        addAndMakeVisible(row);
        rows.add(row);
    }

    updateSize(getWidth(), lastViewportHeight);
    resized();
    repaint();
}

void PluginChainList::updateSize(int width, int viewportHeight)
{
    lastViewportHeight = viewportHeight;
    setSize(width, juce::jmax(viewportHeight, rows.size() * kRowHeight + 8));
}

void PluginChainList::resized()
{
    int y = 4;
    for (auto* row : rows)
    {
        row->setBounds(4, y, getWidth() - 8, kRowHeight - 4);
        y += kRowHeight;
    }
}

void PluginChainList::paint(juce::Graphics& g)
{
    g.fillAll(juce::Colour(0xff161920));

    if (rows.isEmpty())
    {
        g.setColour(juce::Colours::grey);
        g.setFont(14.0f);
        g.drawFittedText(RU("Пока без эффектов\nНажмите «+ Плагин», чтобы начать."),
                         getLocalBounds().reduced(16), juce::Justification::centred, 3);
    }

    if (dropInsertIndex >= 0)
    {
        const int lineY = 4 + dropInsertIndex * kRowHeight;
        g.setColour(juce::Colour(0xff38d39f));
        g.fillRect(6, lineY - 2, getWidth() - 12, 3);
    }
}

bool PluginChainList::isInterestedInDragSource(const SourceDetails& details)
{
    return details.description.isInt();
}

int PluginChainList::computeDropIndex(int yPos) const
{
    if (rows.isEmpty())
        return 0;
    return juce::jlimit(0, rows.size() - 1, (yPos - 4) / kRowHeight);
}

void PluginChainList::itemDragMove(const SourceDetails& details)
{
    dropInsertIndex = computeDropIndex(details.localPosition.y);
    repaint();
}

void PluginChainList::itemDragExit(const SourceDetails&)
{
    dropInsertIndex = -1;
    repaint();
}

void PluginChainList::itemDropped(const SourceDetails& details)
{
    const int fromIdx = static_cast<int>(details.description);
    const int toIdx   = computeDropIndex(details.localPosition.y);
    dropInsertIndex   = -1;
    repaint();

    if (fromIdx != toIdx)
        chain.movePlugin(fromIdx, toIdx);
}

} // namespace mvr
