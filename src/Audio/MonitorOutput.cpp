#include "Audio/MonitorOutput.h"
#include "Audio/DeviceSelector.h"
#include "Core/Text.h"
#include <algorithm>
#include <cmath>

namespace mvr
{

MonitorOutput::MonitorOutput()
{
    ringL.assign(kRingSize, 0.0f);
    ringR.assign(kRingSize, 0.0f);
}

MonitorOutput::~MonitorOutput()
{
    stop();
}

void MonitorOutput::setGainDb(float db) noexcept
{
    gain.store(juce::Decibels::decibelsToGain(db, -60.0f), std::memory_order_relaxed);
}

juce::String MonitorOutput::start(double sourceSampleRate, int sourceBlockSize, const juce::String& deviceToAvoid)
{
    stop();

    sourceRate  = sourceSampleRate > 0.0 ? sourceSampleRate : 48000.0;
    sourceBlock = sourceBlockSize > 0 ? sourceBlockSize : 480;

    // Каждый запуск — новый менеджер: открывается именно выход Windows по умолчанию
    auto mgr = std::make_unique<juce::AudioDeviceManager>();
    const auto err = mgr->initialise(0, 2, nullptr, true);

    if (err.isNotEmpty() || mgr->getCurrentAudioDevice() == nullptr)
        return RU("Не удалось открыть выход Windows по умолчанию. ") + err;

    if (mgr->getCurrentAudioDeviceType() != "Windows Audio")
    {
        mgr->setCurrentAudioDeviceType("Windows Audio", true);
        if (mgr->getCurrentAudioDevice() == nullptr)
            return RU("Не удалось открыть выход Windows по умолчанию.");
    }

    juce::String outName = mgr->getAudioDeviceSetup().outputDeviceName;
    if (outName.isEmpty())
        outName = mgr->getCurrentAudioDevice()->getName();

    // Монитор в виртуальный кабель отправил бы второй голос в Discord/OBS
    if (DeviceSelector::isCableName(outName) || (deviceToAvoid.isNotEmpty() && outName == deviceToAvoid))
    {
        return RU("Выход Windows по умолчанию сейчас — виртуальный кабель (") + outName
             + RU("). Выберите наушники или колонки устройством вывода по умолчанию и повторите.");
    }

    primed = false;
    mgr->addAudioCallback(this); // вызовет audioDeviceAboutToStart
    active.store(true, std::memory_order_release);
    manager = std::move(mgr);
    return {};
}

void MonitorOutput::stop()
{
    active.store(false, std::memory_order_release);

    if (manager != nullptr)
    {
        manager->removeAudioCallback(this);
        manager->closeAudioDevice();
        manager.reset();
    }
}

void MonitorOutput::push(const float* left, const float* right, int numSamples) noexcept
{
    if (!active.load(std::memory_order_relaxed) || numSamples <= 0)
        return;

    const uint64_t w = writeIndex.load(std::memory_order_relaxed);
    for (int i = 0; i < numSamples; ++i)
    {
        const size_t idx = static_cast<size_t>(w + static_cast<uint64_t>(i)) & kMask;
        ringL[idx] = left[i];
        ringR[idx] = right[i];
    }
    writeIndex.store(w + static_cast<uint64_t>(numSamples), std::memory_order_release);
}

void MonitorOutput::audioDeviceAboutToStart(juce::AudioIODevice* device)
{
    if (device == nullptr)
        return;

    const double dstRate = device->getCurrentSampleRate() > 0.0 ? device->getCurrentSampleRate() : sourceRate;
    const int dstBlock   = device->getCurrentBufferSizeSamples();

    baseRatio = sourceRate / dstRate;

    // Запас: блок источника + блок приёмника + небольшой хвост
    const double wanted = static_cast<double>(sourceBlock) + static_cast<double>(dstBlock) * baseRatio + 64.0;
    targetFill = juce::jlimit(256, static_cast<int>(kRingSize / 4), static_cast<int>(wanted));

    lastGain = gain.load(std::memory_order_relaxed);
    primed   = false;
}

void MonitorOutput::audioDeviceStopped()
{
    primed = false;
}

void MonitorOutput::audioDeviceIOCallbackWithContext(const float* const*,
                                                     int,
                                                     float* const* outputChannelData,
                                                     int numOutputChannels,
                                                     int numSamples,
                                                     const juce::AudioIODeviceCallbackContext&)
{
    juce::ScopedNoDenormals noDenormals;

    for (int ch = 0; ch < numOutputChannels; ++ch)
        if (outputChannelData[ch] != nullptr)
            juce::FloatVectorOperations::clear(outputChannelData[ch], numSamples);

    if (!active.load(std::memory_order_acquire) || numOutputChannels < 1 || numSamples <= 0)
        return;

    const uint64_t w     = writeIndex.load(std::memory_order_acquire);
    const double target  = static_cast<double>(targetFill);
    double avail         = static_cast<double>(w) - readPos;

    if (!primed)
    {
        if (avail < target)
            return; // ждём накопления запаса, пока тишина
        readPos = static_cast<double>(w) - target;
        avail   = target;
        primed  = true;
    }
    else if (avail > static_cast<double>(kRingSize - 4096) || avail < 0.0)
    {
        // Переполнение или сбой счётчиков: перепозиционируемся
        readPos = static_cast<double>(w) - target;
        avail   = target;
    }

    // Мягкая подстройка скорости чтения под реальный дрейф тактов устройств
    const double drift = juce::jlimit(-0.01, 0.01, (avail - target) / (target * 50.0));
    const double ratio = baseRatio * (1.0 + drift);

    const float g1    = gain.load(std::memory_order_relaxed);
    const float step  = (g1 - lastGain) / static_cast<float>(numSamples);
    float g           = lastGain;

    for (int i = 0; i < numSamples; ++i)
    {
        if (readPos + 1.0 >= static_cast<double>(w))
        {
            primed = false; // не хватило данных: остаток блока тишина, ждём накопления
            break;
        }

        const uint64_t i0 = static_cast<uint64_t>(readPos);
        const float frac  = static_cast<float>(readPos - static_cast<double>(i0));
        const size_t a    = static_cast<size_t>(i0) & kMask;
        const size_t b    = static_cast<size_t>(i0 + 1) & kMask;

        const float l = ringL[a] + (ringL[b] - ringL[a]) * frac;
        const float r = ringR[a] + (ringR[b] - ringR[a]) * frac;

        g += step;
        const float ol = std::clamp(l * g, -1.0f, 1.0f);
        const float orr = std::clamp(r * g, -1.0f, 1.0f);

        if (numOutputChannels == 1)
        {
            if (outputChannelData[0] != nullptr)
                outputChannelData[0][i] = 0.5f * (ol + orr);
        }
        else
        {
            if (outputChannelData[0] != nullptr) outputChannelData[0][i] = ol;
            if (outputChannelData[1] != nullptr) outputChannelData[1][i] = orr;
        }

        readPos += ratio;
    }

    lastGain = g1;
}

} // namespace mvr
