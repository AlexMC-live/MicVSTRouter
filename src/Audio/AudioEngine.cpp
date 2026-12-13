#include "Audio/AudioEngine.h"
#include "Audio/MonitorOutput.h"
#include <algorithm>
#include <cmath>

namespace mvr
{

AudioEngine::AudioEngine(juce::AudioDeviceManager& manager)
    : deviceManager(manager)
{
    processBuffer.setSize(2, 4096, false, true, false);
    emptyMidi.ensureSize(256);
}

AudioEngine::~AudioEngine()
{
    stop();
    collectRetiredSnapshots();

    ChainSnapshot* p = nullptr;
    while (pendingSnapshots.pop(p))
        delete p;

    delete activeSnapshot;
    activeSnapshot = nullptr;

    const juce::ScopedLock sl(deferredLock);
    for (auto* d : deferred)
        delete d;
    deferred.clear();
}

void AudioEngine::start()
{
    if (!registered)
    {
        deviceManager.addAudioCallback(this);
        registered = true;
    }
}

void AudioEngine::stop()
{
    if (registered)
    {
        deviceManager.removeAudioCallback(this);
        registered = false;
    }
    audioRunning.store(false, std::memory_order_release);
    drainWhenStopped();
}

void AudioEngine::setInputGainDb(float db) noexcept
{
    inputGainLinear.store(juce::Decibels::decibelsToGain(db, -60.0f), std::memory_order_relaxed);
}

void AudioEngine::setOutputGainDb(float db) noexcept
{
    outputGainLinear.store(juce::Decibels::decibelsToGain(db, -60.0f), std::memory_order_relaxed);
}

void AudioEngine::swapActive(ChainSnapshot* next)
{
    if (activeSnapshot != nullptr && !retiredSnapshots.push(activeSnapshot))
        delete activeSnapshot; // аудиопоток остановлен, удалять безопасно

    activeSnapshot = next;
    pluginLatencySamples.store(next ? next->totalPluginLatencySamples : 0, std::memory_order_relaxed);
    maxSinglePluginLatency.store(next ? next->maxSinglePluginLatencySamples : 0, std::memory_order_relaxed);
}

void AudioEngine::drainWhenStopped()
{
    ChainSnapshot* next = nullptr;
    while (pendingSnapshots.pop(next))
        swapActive(next);

    const juce::ScopedLock sl(deferredLock);
    for (auto* d : deferred)
        swapActive(d);
    deferred.clear();
}

void AudioEngine::submitChainSnapshot(ChainSnapshot* newSnapshot)
{
    if (!audioRunning.load(std::memory_order_acquire))
    {
        drainWhenStopped();
        swapActive(newSnapshot);
        return;
    }

    // Очередь переполнена — откладываем, GUI-таймер дошлёт позже (порядок сохраняется)
    const juce::ScopedLock sl(deferredLock);
    if (!deferred.empty() || !pendingSnapshots.push(newSnapshot))
        deferred.push_back(newSnapshot);
}

void AudioEngine::collectRetiredSnapshots()
{
    {
        const juce::ScopedLock sl(deferredLock);
        if (audioRunning.load(std::memory_order_acquire))
            while (!deferred.empty() && pendingSnapshots.push(deferred.front()))
                deferred.erase(deferred.begin());
    }

    ChainSnapshot* old = nullptr;
    while (retiredSnapshots.pop(old))
        delete old; // плагины уничтожаются здесь, в GUI-потоке
}

LatencyInfo AudioEngine::getLatencyInfo() const noexcept
{
    LatencyInfo info;
    info.sampleRate             = currentSampleRate.load(std::memory_order_relaxed);
    info.inputBufferSamples     = inputLatencySamples.load(std::memory_order_relaxed);
    info.outputBufferSamples    = outputLatencySamples.load(std::memory_order_relaxed);
    info.pluginLatencySamples   = pluginLatencySamples.load(std::memory_order_relaxed);
    info.maxSinglePluginSamples = maxSinglePluginLatency.load(std::memory_order_relaxed);
    return info;
}

void AudioEngine::audioDeviceAboutToStart(juce::AudioIODevice* device)
{
    if (device == nullptr)
        return;

    const int bs = device->getCurrentBufferSizeSamples();

    currentSampleRate.store(device->getCurrentSampleRate(), std::memory_order_relaxed);
    currentBlockSize.store(bs, std::memory_order_relaxed);
    inputLatencySamples.store(device->getInputLatencyInSamples(), std::memory_order_relaxed);
    outputLatencySamples.store(device->getOutputLatencyInSamples(), std::memory_order_relaxed);

    processBuffer.setSize(2, juce::jmax(4096, bs * 2), false, true, false);
    audioRunning.store(true, std::memory_order_release);
}

void AudioEngine::audioDeviceStopped()
{
    audioRunning.store(false, std::memory_order_release);
    drainWhenStopped();
}

void AudioEngine::audioDeviceIOCallbackWithContext(const float* const* inputChannelData,
                                                   int numInputChannels,
                                                   float* const* outputChannelData,
                                                   int numOutputChannels,
                                                   int numSamples,
                                                   const juce::AudioIODeviceCallbackContext&)
{
    juce::ScopedNoDenormals noDenormals;

    // 1. Новый снимок цепочки (без блокировок)
    ChainSnapshot* incoming = nullptr;
    while (pendingSnapshots.pop(incoming))
    {
        if (activeSnapshot != nullptr)
            retiredSnapshots.push(activeSnapshot); // удалит GUI-поток
        activeSnapshot = incoming;
        pluginLatencySamples.store(incoming->totalPluginLatencySamples, std::memory_order_relaxed);
        maxSinglePluginLatency.store(incoming->maxSinglePluginLatencySamples, std::memory_order_relaxed);
    }

    const int safeSamples = juce::jmin(numSamples, processBuffer.getNumSamples());
    float* bufL = processBuffer.getWritePointer(0);
    float* bufR = processBuffer.getWritePointer(1);

    // 2. Вход -> стерео-буфер (1 канал -> dual-mono)
    const float inGain = inputGainLinear.load(std::memory_order_relaxed);
    float inPeak = 0.0f;

    if (numInputChannels <= 0 || inputChannelData == nullptr || inputChannelData[0] == nullptr)
    {
        juce::FloatVectorOperations::clear(bufL, safeSamples);
        juce::FloatVectorOperations::clear(bufR, safeSamples);
    }
    else if (numInputChannels == 1 || inputChannelData[1] == nullptr)
    {
        const float* src = inputChannelData[0];
        for (int i = 0; i < safeSamples; ++i)
        {
            const float s = src[i] * inGain;
            bufL[i] = s;
            bufR[i] = s;
            inPeak = juce::jmax(inPeak, std::abs(s));
        }
    }
    else
    {
        const float* srcL = inputChannelData[0];
        const float* srcR = inputChannelData[1];
        for (int i = 0; i < safeSamples; ++i)
        {
            const float l = srcL[i] * inGain;
            const float r = srcR[i] * inGain;
            bufL[i] = l;
            bufR[i] = r;
            inPeak = juce::jmax(inPeak, juce::jmax(std::abs(l), std::abs(r)));
        }
    }

    // 3. Mute
    if (muted.load(std::memory_order_relaxed))
    {
        for (int ch = 0; ch < numOutputChannels; ++ch)
            if (outputChannelData[ch] != nullptr)
                juce::FloatVectorOperations::clear(outputChannelData[ch], numSamples);

        meterQueue.push({ inPeak, 0.0f, false });
        return;
    }

    // 4. Цепочка VST3 in-place
    if (!globalBypass.load(std::memory_order_relaxed) && activeSnapshot != nullptr)
    {
        float* ptrs[2] = { bufL, bufR };
        juce::AudioBuffer<float> stereoView(ptrs, 2, safeSamples);
        juce::AudioBuffer<float> monoView(ptrs, 1, safeSamples);

        for (const auto& slot : activeSnapshot->slots)
        {
            if (slot.plugin == nullptr)
                continue;
            if (slot.bypassed != nullptr && slot.bypassed->load(std::memory_order_relaxed))
                continue;

            emptyMidi.clear();
            if (slot.numChannels == 1)
                slot.plugin->processBlock(monoView, emptyMidi);
            else
                slot.plugin->processBlock(stereoView, emptyMidi);

            if (slot.numChannels == 1 || slot.monoOutput)
                juce::FloatVectorOperations::copy(bufR, bufL, safeSamples);
        }
    }

    // 5. Выходное усиление + мягкий лимитер (вместо жёсткого клиппинга, который хрипит)
    const float outGain = outputGainLinear.load(std::memory_order_relaxed);
    float outPeak = 0.0f;
    bool clipped  = false;

    constexpr float ceiling = 0.97f;
    const double sr = currentSampleRate.load(std::memory_order_relaxed);
    const float releaseCoef = 1.0f - std::exp(-1.0f / (0.15f * static_cast<float>(sr > 0.0 ? sr : 48000.0)));
    float lim = limiterGain;

    for (int i = 0; i < safeSamples; ++i)
    {
        float l = bufL[i] * outGain;
        float r = bufR[i] * outGain;

        const float p = juce::jmax(std::abs(l), std::abs(r));
        if (p > 1.0f)
            clipped = true;

        // Мгновенная атака, плавный возврат (~150 мс)
        const float needed = p > ceiling ? ceiling / p : 1.0f;
        if (needed < lim)
            lim = needed;
        else
            lim += (1.0f - lim) * releaseCoef;

        l = std::clamp(l * lim, -1.0f, 1.0f);
        r = std::clamp(r * lim, -1.0f, 1.0f);
        bufL[i] = l;
        bufR[i] = r;
        outPeak = juce::jmax(outPeak, juce::jmax(std::abs(l), std::abs(r)));
    }
    limiterGain = lim;

    meterQueue.push({ inPeak, outPeak, clipped });

    // Прослушивание себя (если включено)
    if (auto* mon = monitorPtr.load(std::memory_order_acquire))
        mon->push(bufL, bufR, safeSamples);

    // 6. Запись в устройство вывода (CABLE Input)
    for (int ch = 0; ch < numOutputChannels; ++ch)
    {
        if (outputChannelData[ch] == nullptr)
            continue;

        if (ch < 2 && safeSamples < numSamples)
            juce::FloatVectorOperations::clear(outputChannelData[ch] + safeSamples, numSamples - safeSamples);

        if (ch == 0)
            juce::FloatVectorOperations::copy(outputChannelData[ch], bufL, safeSamples);
        else if (ch == 1)
            juce::FloatVectorOperations::copy(outputChannelData[ch], bufR, safeSamples);
        else
            juce::FloatVectorOperations::clear(outputChannelData[ch], numSamples);
    }
}

} // namespace mvr
