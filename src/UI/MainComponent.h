#pragma once
#include "Audio/AudioEngine.h"
#include "Audio/DeviceSelector.h"
#include "Audio/MonitorOutput.h"
#include "Core/Text.h"
#include "Plugins/ChainManager.h"
#include "Plugins/PluginHost.h"
#include "Presets/PresetManager.h"
#include "UI/MeterComponent.h"
#include "UI/PluginChainList.h"
#include "UI/SystemTrayAndHotkeys.h"
#include <juce_gui_basics/juce_gui_basics.h>

namespace mvr
{

class MainComponent : public juce::Component,
                      public juce::DragAndDropContainer,
                      private juce::Timer
{
public:
    MainComponent(std::function<void()> onRequestShowWindow,
                  std::function<void()> onRequestQuit);
    ~MainComponent() override;

    void paint(juce::Graphics& g) override;
    void resized() override;

    bool shouldMinimizeToTray() const noexcept { return settings.minimizeToTray; }
    void toggleGlobalBypass();
    void toggleMute();

private:
    void timerCallback() override;

    void setupUiControls();
    void populateDeviceLists();
    void applySelectedAudioSettings();
    void handleDeviceSelectionResult(const DeviceSelectionResult& res);
    void updateLatencyDisplay();
    void refreshPresetCombo();
    void showAddPluginMenu();
    void editVst3PathsDialog();
    void setListening(bool shouldListen);
    void updateSettingsVisibility();
    void saveCurrentSettings();

    // Порядок важен: объекты уничтожаются в обратном порядке.
    // Движок должен жить дольше цепочки, а хост плагинов — дольше движка.
    juce::AudioDeviceManager deviceManager;
    DeviceSelector deviceSelector;
    PluginHost pluginHost;
    MonitorOutput monitor;
    AudioEngine audioEngine;
    ChainManager chainManager;
    PresetManager presetManager;
    AppSettings settings;

    std::unique_ptr<GlobalBypassHotkey> globalHotkey;
    std::unique_ptr<AppTrayIcon> trayIcon;

    // Баннер ошибок / ссылка на VB-Cable
    juce::Label alertLabel;
    juce::HyperlinkButton cableDownloadLink;
    bool showCableLink = false;

    // Аудиоустройства
    juce::Label driverLabel { {}, RU("Драйвер:") };
    juce::ComboBox driverCombo;
    juce::TextButton flexAsioBtn { "FlexASIO?" };
    juce::Label srLabel  { {}, RU("Частота:") };
    juce::ComboBox sampleRateCombo;
    juce::Label bufLabel { {}, RU("Буфер:") };
    juce::ComboBox bufferSizeCombo;
    juce::TextButton bypassBtn { RU("Обход эффектов") };
    juce::TextButton muteBtn   { "MUTE" };

    juce::Label inputLabel  { {}, RU("Микрофон (вход):") };
    juce::ComboBox inputCombo;
    juce::Label outputLabel { {}, RU("Выход (VB-Cable):") };
    juce::ComboBox outputCombo;

    // Верхняя панель: настройки, «Слушать себя» + громкость
    juce::TextButton settingsBtn { RU("Настройки") };
    juce::TextButton listenBtn   { RU("Слушать себя") };
    juce::Slider listenVolume;
    bool settingsOpen = false;
    juce::Rectangle<int> settingsPanelBounds;

    juce::Label latencyLabel;
    juce::Label statusLabel;
    juce::Label latencyNoteLabel;

    // Индикаторы и усиление
    MeterComponent inputMeter  { "IN" };
    MeterComponent outputMeter { "OUT" };
    juce::Slider inputGainSlider;
    juce::Slider outputGainSlider;
    juce::Label inGainLbl  { {}, "In dB" };
    juce::Label outGainLbl { {}, "Out dB" };

    // Цепочка VST3
    juce::TextButton addPluginBtn { RU("+ Плагин") };
    juce::TextButton scanBtn      { RU("Сканировать VST3") };
    juce::TextButton pathsBtn     { RU("Пути VST3") };
    juce::Label scanStatusLabel;
    juce::Label chainTitle { {}, RU("Цепочка эффектов") };
    juce::Viewport chainViewport;
    std::unique_ptr<PluginChainList> chainList;

    // Пресеты и опции
    juce::Label presetLbl { {}, RU("Пресет:") };
    juce::ComboBox presetCombo;
    juce::TextButton savePresetBtn   { RU("Сохранить") };
    juce::TextButton saveAsPresetBtn { RU("Сохранить как...") };
    juce::TextButton delPresetBtn    { RU("Удалить") };
    juce::ToggleButton trayToggle      { RU("В трей при закрытии") };
    juce::ToggleButton autoStartToggle { RU("Автозапуск Windows") };

    bool suppressComboCallbacks = false;
    int timerTicks = 0;
};

} // namespace mvr
