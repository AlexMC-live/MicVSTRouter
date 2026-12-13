#pragma once
#include <juce_audio_devices/juce_audio_devices.h>
#include <atomic>
#include <memory>
#include <vector>

namespace mvr
{

// Прослушивание себя: обработанный звук дополнительно выводится в выход Windows
// по умолчанию (наушники/колонки). Работает как обычное приложение со звуком.
//
// Основной движок кладёт блоки в кольцевой буфер (push), а свой аудиопоток этого
// класса забирает их с адаптивным ресемплером: он выравнивает разницу частот
// и дрейф тактов двух разных устройств. Блокировок и аллокаций в потоках нет.
class MonitorOutput : public juce::AudioIODeviceCallback
{
public:
    MonitorOutput();
    ~MonitorOutput() override;

    // GUI-поток. Возвращает пустую строку при успехе, иначе текст ошибки.
    juce::String start(double sourceSampleRate, int sourceBlockSize, const juce::String& deviceToAvoid);
    void stop();

    bool isRunning() const noexcept { return active.load(std::memory_order_acquire); }
    void setGainDb(float db) noexcept;

    // Вызывается из аудиопотока основного движка
    void push(const float* left, const float* right, int numSamples) noexcept;

    void audioDeviceIOCallbackWithContext(const float* const* inputChannelData,
                                          int numInputChannels,
                                          float* const* outputChannelData,
                                          int numOutputChannels,
                                          int numSamples,
                                          const juce::AudioIODeviceCallbackContext& context) override;
    void audioDeviceAboutToStart(juce::AudioIODevice* device) override;
    void audioDeviceStopped() override;

private:
    static constexpr size_t kRingSize = 1u << 14; // 16384 сэмплов на канал
    static constexpr size_t kMask     = kRingSize - 1;

    std::unique_ptr<juce::AudioDeviceManager> manager;

    std::vector<float> ringL, ringR;
    std::atomic<uint64_t> writeIndex { 0 };
    std::atomic<bool> active { false };
    std::atomic<float> gain { 1.0f };

    // Только поток монитора
    double readPos   = 0.0;
    bool primed      = false;
    float lastGain   = 1.0f;
    double baseRatio = 1.0;
    int targetFill   = 1024;

    // Задаются до запуска устройства
    double sourceRate = 48000.0;
    int sourceBlock   = 480;
};

} // namespace mvr
