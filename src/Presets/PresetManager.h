#pragma once
#include "Audio/DeviceSelector.h"
#include "Plugins/ChainManager.h"
#include <juce_core/juce_core.h>

namespace mvr
{

struct AppSettings
{
    DriverMode driverMode = DriverMode::WasapiShared;
    juce::String inputDevice;
    juce::String outputDevice;
    double sampleRate     = 48000.0;
    int bufferSize        = 128;
    float inputGainDb     = 0.0f;
    float outputGainDb    = 0.0f;
    float monitorGainDb   = 6.0f;
    juce::StringArray vst3Paths;
    juce::String lastPresetName;
    bool minimizeToTray   = true;
    bool autoStartWindows = false;
};

// Настройки приложения и пресеты цепочки (плагины + их состояния) в %APPDATA%\MicVSTRouter
class PresetManager
{
public:
    PresetManager();

    juce::File getAppDataDir() const;
    juce::File getPresetsDir() const;
    juce::File getPluginCacheFile() const;

    AppSettings loadSettings() const;
    void saveSettings(const AppSettings& s) const;

    juce::StringArray getPresetNames() const;
    bool savePreset(const juce::String& name, const ChainManager& chain,
                    float inputGainDb, float outputGainDb) const;
    bool loadPreset(const juce::String& name, ChainManager& chain,
                    float& outInputGainDb, float& outOutputGainDb,
                    juce::String& warningsOut) const;
    bool deletePreset(const juce::String& name) const;

private:
    juce::File getSettingsFile() const;
    juce::File getPresetFile(const juce::String& name) const;
};

} // namespace mvr
