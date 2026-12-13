#pragma once
#include "Core/LockFreeStructures.h"
#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_audio_processors/juce_audio_processors.h>
#include <atomic>
#include <memory>
#include <vector>

namespace mvr
{

class MonitorOutput;

// Узел цепочки, как его видит аудиопоток (только сырые указатели и atomic)
struct PluginSlotRef
{
    juce::AudioPluginInstance* plugin = nullptr;
    std::atomic<bool>* bypassed       = nullptr;
    int numChannels                   = 2;     // 1 = моно-плагин, 2 = стерео
    bool monoOutput                   = false; // у плагина 1 выходной канал -> копируем L в R
};

// Неизменяемый снимок цепочки. Аудиопоток берёт его без блокировок.
// lifetimeGuards держат плагины живыми, пока снимок не удалён в GUI-потоке.
struct ChainSnapshot
{
    std::vector<PluginSlotRef> slots;
    std::vector<std::shared_ptr<void>> lifetimeGuards;
    int totalPluginLatencySamples     = 0;
    int maxSinglePluginLatencySamples = 0;
};

struct LatencyInfo
{
    double sampleRate          = 48000.0;
    int inputBufferSamples     = 0;
    int pluginLatencySamples   = 0;
    int outputBufferSamples    = 0;
    int maxSinglePluginSamples = 0;

    double samplesToMs(int s) const noexcept
    {
        return sampleRate > 0.0 ? (static_cast<double>(s) * 1000.0 / sampleRate) : 0.0;
    }
    double getTotalMs() const noexcept { return samplesToMs(inputBufferSamples + pluginLatencySamples + outputBufferSamples); }
    double getPluginMs() const noexcept { return samplesToMs(pluginLatencySamples); }
    bool hasHighLatencyPlugin() const noexcept { return samplesToMs(maxSinglePluginSamples) > 10.0; }
};

// Real-time движок: микрофон -> цепочка VST3 -> устройство вывода (CABLE Input).
// В аудио-callback нет аллокаций, мьютексов, логов и ввода-вывода.
class AudioEngine : public juce::AudioIODeviceCallback
{
public:
    explicit AudioEngine(juce::AudioDeviceManager& manager);
    ~AudioEngine() override;

    void start();
    void stop();

    void submitChainSnapshot(ChainSnapshot* newSnapshot);
    void collectRetiredSnapshots(); // вызывать из GUI-потока по таймеру

    void setInputGainDb(float db) noexcept;
    void setOutputGainDb(float db) noexcept;
    void setMuted(bool m) noexcept         { muted.store(m, std::memory_order_relaxed); }
    void setGlobalBypass(bool b) noexcept  { globalBypass.store(b, std::memory_order_relaxed); }
    bool isMuted() const noexcept          { return muted.load(std::memory_order_relaxed); }
    bool isGlobalBypassed() const noexcept { return globalBypass.load(std::memory_order_relaxed); }

    // Прослушивание себя: движок кладёт готовый звук в монитор (nullptr = выключено)
    void setMonitor(MonitorOutput* m) noexcept { monitorPtr.store(m, std::memory_order_release); }

    bool popMeterTelemetry(MeterTelemetry& out) noexcept { return meterQueue.pop(out); }
    LatencyInfo getLatencyInfo() const noexcept;

    double getCurrentSampleRate() const noexcept { return currentSampleRate.load(std::memory_order_relaxed); }
    int getCurrentBlockSize() const noexcept     { return currentBlockSize.load(std::memory_order_relaxed); }

    void audioDeviceIOCallbackWithContext(const float* const* inputChannelData,
                                          int numInputChannels,
                                          float* const* outputChannelData,
                                          int numOutputChannels,
                                          int numSamples,
                                          const juce::AudioIODeviceCallbackContext& context) override;
    void audioDeviceAboutToStart(juce::AudioIODevice* device) override;
    void audioDeviceStopped() override;

private:
    void swapActive(ChainSnapshot* next);   // только когда аудиопоток не работает
    void drainWhenStopped();

    juce::AudioDeviceManager& deviceManager;
    bool registered = false;

    juce::AudioBuffer<float> processBuffer;
    juce::MidiBuffer emptyMidi;

    LockFreeQueue<ChainSnapshot*, 16>  pendingSnapshots; // GUI -> аудио
    LockFreeQueue<ChainSnapshot*, 256> retiredSnapshots; // аудио -> GUI
    LockFreeQueue<MeterTelemetry, 64>  meterQueue;       // аудио -> GUI

    juce::CriticalSection deferredLock;      // только GUI-поток, аудио его не трогает
    std::vector<ChainSnapshot*> deferred;

    ChainSnapshot* activeSnapshot = nullptr;
    std::atomic<bool> audioRunning { false };

    std::atomic<float> inputGainLinear  { 1.0f };
    std::atomic<float> outputGainLinear { 1.0f };
    std::atomic<bool> muted             { false };
    std::atomic<bool> globalBypass      { false };
    std::atomic<MonitorOutput*> monitorPtr { nullptr };
    float limiterGain = 1.0f; // состояние лимитера, трогает только аудиопоток

    std::atomic<double> currentSampleRate   { 48000.0 };
    std::atomic<int> currentBlockSize       { 128 };
    std::atomic<int> inputLatencySamples    { 0 };
    std::atomic<int> outputLatencySamples   { 0 };
    std::atomic<int> pluginLatencySamples   { 0 };
    std::atomic<int> maxSinglePluginLatency { 0 };
};

} // namespace mvr
