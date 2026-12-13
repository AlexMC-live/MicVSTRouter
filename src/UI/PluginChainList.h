#pragma once
#include "Plugins/ChainManager.h"
#include <juce_gui_basics/juce_gui_basics.h>
#include <functional>

namespace mvr
{

// Список цепочки VST3: перестановка Drag & Drop, Bypass, открытие родного GUI, удаление.
class PluginChainList : public juce::Component,
                        public juce::DragAndDropTarget
{
public:
    PluginChainList(ChainManager& chainRef, AudioEngine& engineRef);

    void rebuildRows();
    void updateSize(int width, int viewportHeight);

    void resized() override;
    void paint(juce::Graphics& g) override;

    bool isInterestedInDragSource(const SourceDetails& details) override;
    void itemDragMove(const SourceDetails& details) override;
    void itemDragExit(const SourceDetails&) override;
    void itemDropped(const SourceDetails& details) override;

private:
    class SlotRow : public juce::Component
    {
    public:
        SlotRow(int idx, const juce::String& name, double latencyMs, bool bypassed,
                std::function<void(int)> onToggleBypass,
                std::function<void(int)> onOpenGui,
                std::function<void(int)> onRemove);

        void resized() override;
        void paint(juce::Graphics& g) override;
        void mouseDrag(const juce::MouseEvent& e) override;

    private:
        int slotIndex = 0;
        double pluginLatencyMs = 0.0;
        bool isBypassed = false;
        juce::Label dragHandle;
        juce::Label nameLabel;
        juce::Label latencyLabel;
        juce::TextButton bypassBtn { "BYP" };
        juce::TextButton guiBtn    { "UI" };
        juce::TextButton delBtn    { "X" };
    };

    int computeDropIndex(int yPos) const;

    ChainManager& chain;
    AudioEngine& engine;
    juce::OwnedArray<SlotRow> rows;
    int dropInsertIndex = -1;
    int lastViewportHeight = 0;
    static constexpr int kRowHeight = 44;
};

} // namespace mvr
