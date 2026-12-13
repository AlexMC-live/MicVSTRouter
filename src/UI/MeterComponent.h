#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <algorithm>

namespace mvr
{

// Вертикальный индикатор уровня (-60..0 dBFS) с плавным спадом и peak-hold
class MeterComponent : public juce::Component
{
public:
    explicit MeterComponent(const juce::String& titleText) : title(titleText) {}

    void pushPeakLinear(float peakLinear, bool clippedNow = false)
    {
        const float db = juce::Decibels::gainToDecibels(peakLinear, -60.0f);

        if (db >= currentDb)
            currentDb = db;
        else
            currentDb = juce::jmax(-60.0f, currentDb - 2.2f);

        if (db >= peakHoldDb)
        {
            peakHoldDb = db;
            peakHoldTicks = 30;
        }
        else if (peakHoldTicks > 0)
        {
            --peakHoldTicks;
        }
        else
        {
            peakHoldDb = juce::jmax(-60.0f, peakHoldDb - 1.5f);
        }

        if (clippedNow)
            clipTicks = 45;
        else if (clipTicks > 0)
            --clipTicks;

        repaint();
    }

    void paint(juce::Graphics& g) override
    {
        auto bounds = getLocalBounds().toFloat();
        g.setColour(juce::Colour(0xff14171d));
        g.fillRoundedRectangle(bounds, 4.0f);

        auto labelArea = bounds.removeFromBottom(18.0f);
        g.setColour(juce::Colours::lightgrey);
        g.setFont(11.0f);
        g.drawFittedText(title, labelArea.toNearestInt(), juce::Justification::centred, 1);

        auto barArea = bounds.reduced(6.0f, 6.0f);
        g.setColour(juce::Colour(0xff232833));
        g.fillRoundedRectangle(barArea, 3.0f);

        const float norm  = std::clamp((currentDb + 60.0f) / 60.0f, 0.0f, 1.0f);
        const float fillH = barArea.getHeight() * norm;
        auto fillRect = barArea.withTop(barArea.getBottom() - fillH);

        juce::ColourGradient grad(juce::Colour(0xff28c76f), barArea.getBottomLeft(),
                                  juce::Colour(0xffea5455), barArea.getTopLeft(), false);
        grad.addColour(0.72, juce::Colour(0xffff9f43));
        g.setGradientFill(grad);
        g.fillRoundedRectangle(fillRect, 2.0f);

        const float peakNorm = std::clamp((peakHoldDb + 60.0f) / 60.0f, 0.0f, 1.0f);
        const float peakY = barArea.getBottom() - barArea.getHeight() * peakNorm;
        g.setColour(clipTicks > 0 ? juce::Colours::red : juce::Colours::white);
        g.fillRect(barArea.getX(), peakY - 1.0f, barArea.getWidth(), 2.0f);
    }

private:
    juce::String title;
    float currentDb   = -60.0f;
    float peakHoldDb  = -60.0f;
    int peakHoldTicks = 0;
    int clipTicks     = 0;
};

} // namespace mvr
