#pragma once
#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_events/juce_events.h>
#include <functional>

namespace mvr
{

enum class DriverMode
{
    WasapiShared = 0,
    WasapiExclusive,
    Asio
};

struct DeviceSelectionResult
{
    bool success         = false;
    bool cableFound      = false;
    bool feedbackBlocked = false;
    juce::String inputDevice;
    juce::String outputDevice;
    double appliedSampleRate = 48000.0;
    int appliedBufferSize    = 128;
    juce::String statusMessage; // что показать при успехе/ошибке
    juce::String warning;       // мягкое предупреждение при успехе
};

// Выбор драйвера (WASAPI Shared/Exclusive, ASIO), автопоиск VB-Audio Virtual Cable,
// фильтрация виртуальных микрофонов, защита от петли обратной связи, hot-plug.
class DeviceSelector : private juce::AudioIODeviceType::Listener,
                       private juce::Timer
{
public:
    explicit DeviceSelector(juce::AudioDeviceManager& manager);
    ~DeviceSelector() override;

    bool setDriverMode(DriverMode mode);
    DriverMode getDriverMode() const noexcept { return currentMode; }
    bool isAsioCompiledIn() const noexcept;

    juce::StringArray getFilteredInputDevices() const;
    juce::StringArray getOutputDevices() const;
    juce::Array<double> getSupportedSampleRates() const;
    juce::Array<int> getSupportedBufferSizes() const;

    DeviceSelectionResult autoConfigureDevices(const juce::String& savedInput,
                                               const juce::String& savedOutput,
                                               double preferredRate,
                                               int preferredBuffer);

    DeviceSelectionResult applyDeviceSetup(const juce::String& inputName,
                                           const juce::String& outputName,
                                           double preferredRate,
                                           int preferredBuffer);

    static bool isCableName(const juce::String& name);
    static bool isVirtualLoopbackInput(const juce::String& deviceName);
    static bool isPotentialFeedbackPair(const juce::String& inputName, const juce::String& outputName);
    static juce::String findBestVirtualCableOutput(const juce::StringArray& outputDevices);
    static juce::String getFlexAsioHelpText();

    // Вызывается в GUI-потоке после автопереподключения (USB-микрофон выдернули/вставили)
    std::function<void(const DeviceSelectionResult&)> onHotPlugReconnected;

private:
    void audioDeviceListChanged() override;
    void timerCallback() override;

    juce::String getJuceTypeName(DriverMode mode) const;
    void attachDeviceListListener();
    void detachDeviceListListener();
    int pickBestBufferSize(const juce::Array<int>& available, int preferred) const;
    double pickBestSampleRate(const juce::Array<double>& available, double preferred) const;

    juce::AudioDeviceManager& deviceManager;
    juce::AudioIODeviceType* listenedType = nullptr;
    DriverMode currentMode = DriverMode::WasapiShared;

    juce::String lastDesiredInput;
    juce::String lastDesiredOutput;
    double lastDesiredRate = 48000.0;
    int lastDesiredBuffer  = 128;

    bool busy = false;
    juce::uint32 ignoreEventsUntilMs = 0;
};

} // namespace mvr
