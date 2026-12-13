#include "UI/MainComponent.h"

namespace mvr
{

MainComponent::MainComponent(std::function<void()> onRequestShowWindow,
                             std::function<void()> onRequestQuit)
    : deviceSelector(deviceManager),
      audioEngine(deviceManager),
      chainManager(pluginHost, audioEngine)
{
    settings = presetManager.loadSettings();
    pluginHost.setSearchPaths(settings.vst3Paths);
    pluginHost.loadPluginCache(presetManager.getPluginCacheFile());

    // Менеджер устройств: 1 вход (микрофон) и 2 выхода (стерео).
    // initialise() может открыть устройства по умолчанию — сразу закрываем,
    // чтобы микрофон не прозвучал в колонках до выбора кабеля.
    deviceManager.initialise(1, 2, nullptr, false);
    deviceManager.closeAudioDevice();

    if (!deviceSelector.setDriverMode(settings.driverMode))
        deviceSelector.setDriverMode(DriverMode::WasapiShared);
    settings.driverMode = deviceSelector.getDriverMode();

    setupUiControls();

    AppTrayIcon::Callbacks trayCbs;
    trayCbs.onShowWindow   = std::move(onRequestShowWindow);
    trayCbs.onToggleBypass = [this]() { toggleGlobalBypass(); };
    trayCbs.onToggleMute   = [this]() { toggleMute(); };
    trayCbs.onQuit         = std::move(onRequestQuit);
    trayCbs.isBypassed     = [this]() { return audioEngine.isGlobalBypassed(); };
    trayCbs.isMuted        = [this]() { return audioEngine.isMuted(); };
    trayIcon = std::make_unique<AppTrayIcon>(std::move(trayCbs));

    juce::Component::SafePointer<MainComponent> safeThis(this);

    globalHotkey = std::make_unique<GlobalBypassHotkey>([safeThis]() {
        juce::MessageManager::callAsync([safeThis]() {
            if (safeThis != nullptr)
                safeThis->toggleGlobalBypass();
        });
    });

    deviceSelector.onHotPlugReconnected = [this](const DeviceSelectionResult& res) {
        populateDeviceLists();
        handleDeviceSelectionResult(res);
    };

    // Список перестраивается асинхронно: нельзя удалять строку из её же обработчика клика
    chainManager.onChainChanged = [safeThis]() {
        juce::MessageManager::callAsync([safeThis]() {
            if (safeThis != nullptr)
            {
                if (safeThis->chainList != nullptr)
                    safeThis->chainList->rebuildRows();
                safeThis->updateLatencyDisplay();
            }
        });
    };

    audioEngine.setInputGainDb(settings.inputGainDb);
    audioEngine.setOutputGainDb(settings.outputGainDb);
    audioEngine.setMonitor(&monitor);
    monitor.setGainDb(settings.monitorGainDb);
    audioEngine.start();

    populateDeviceLists();
    handleDeviceSelectionResult(deviceSelector.autoConfigureDevices(
        settings.inputDevice, settings.outputDevice, settings.sampleRate, settings.bufferSize));

    refreshPresetCombo();
    if (settings.lastPresetName.isNotEmpty())
    {
        float inG = settings.inputGainDb, outG = settings.outputGainDb;
        juce::String warn;
        if (presetManager.loadPreset(settings.lastPresetName, chainManager, inG, outG, warn))
        {
            inputGainSlider.setValue(inG, juce::sendNotificationSync);
            outputGainSlider.setValue(outG, juce::sendNotificationSync);
            presetCombo.setText(settings.lastPresetName, juce::dontSendNotification);
        }
    }

    setSize(840, 580);
    startTimerHz(30);
}

MainComponent::~MainComponent()
{
    stopTimer();
    saveCurrentSettings();

    deviceSelector.onHotPlugReconnected = nullptr;
    chainManager.onChainChanged = nullptr;

    globalHotkey.reset();
    trayIcon.reset();

    chainViewport.setViewedComponent(nullptr, false);
    chainList.reset();

    monitor.stop();
    audioEngine.setMonitor(nullptr);
    audioEngine.stop();
    chainManager.clearChain();          // закрывает окна плагинов
    audioEngine.collectRetiredSnapshots(); // плагины уничтожаются здесь, в GUI-потоке
    deviceManager.closeAudioDevice();
}

void MainComponent::setupUiControls()
{
    // Баннер ошибок
    alertLabel.setColour(juce::Label::backgroundColourId, juce::Colour(0xff5e1f1f));
    alertLabel.setColour(juce::Label::textColourId, juce::Colours::white);
    alertLabel.setJustificationType(juce::Justification::centredLeft);
    addChildComponent(alertLabel);

    cableDownloadLink.setButtonText("vb-audio.com/Cable");
    cableDownloadLink.setURL(juce::URL("https://vb-audio.com/Cable/"));
    cableDownloadLink.setColour(juce::HyperlinkButton::textColourId, juce::Colour(0xff66d9ff));
    addChildComponent(cableDownloadLink);

    // Драйвер
    addAndMakeVisible(driverLabel);
    driverCombo.addItem("WASAPI Shared", 1);
    driverCombo.addItem("WASAPI Exclusive", 2);
    driverCombo.addItem(deviceSelector.isAsioCompiledIn() ? juce::String("ASIO (FlexASIO)")
                                                          : RU("ASIO (нужен ASIO SDK)"), 3);
    driverCombo.setSelectedId(static_cast<int>(settings.driverMode) + 1, juce::dontSendNotification);
    driverCombo.onChange = [this]() {
        if (suppressComboCallbacks)
            return;

        const auto mode = static_cast<DriverMode>(driverCombo.getSelectedId() - 1);
        const bool switched = deviceSelector.setDriverMode(mode);

        if (!switched)
        {
            juce::AlertWindow::showMessageBoxAsync(
                juce::MessageBoxIconType::InfoIcon, "Driver",
                mode == DriverMode::Asio
                    ? RU("Эта сборка сделана без Steinberg ASIO SDK.\n\n") + DeviceSelector::getFlexAsioHelpText()
                    : RU("Этот режим драйвера недоступен."));

            suppressComboCallbacks = true;
            driverCombo.setSelectedId(static_cast<int>(deviceSelector.getDriverMode()) + 1, juce::dontSendNotification);
            suppressComboCallbacks = false;
            return;
        }

        settings.driverMode = mode;
        populateDeviceLists();
        handleDeviceSelectionResult(deviceSelector.autoConfigureDevices({}, {}, settings.sampleRate, settings.bufferSize));
        saveCurrentSettings();
    };
    addAndMakeVisible(driverCombo);

    flexAsioBtn.onClick = []() {
        juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::InfoIcon,
                                               RU("Настройка ASIO / FlexASIO"),
                                               DeviceSelector::getFlexAsioHelpText());
    };
    addAndMakeVisible(flexAsioBtn);

    addAndMakeVisible(srLabel);
    addAndMakeVisible(sampleRateCombo);
    addAndMakeVisible(bufLabel);
    addAndMakeVisible(bufferSizeCombo);
    addAndMakeVisible(inputLabel);
    addAndMakeVisible(inputCombo);
    addAndMakeVisible(outputLabel);
    addAndMakeVisible(outputCombo);

    auto onSetupChanged = [this]() {
        if (!suppressComboCallbacks)
            applySelectedAudioSettings();
    };
    inputCombo.onChange      = onSetupChanged;
    outputCombo.onChange     = onSetupChanged;
    sampleRateCombo.onChange = onSetupChanged;
    bufferSizeCombo.onChange = onSetupChanged;

    bypassBtn.onClick = [this]() { toggleGlobalBypass(); };
    muteBtn.onClick   = [this]() { toggleMute(); };
    addAndMakeVisible(bypassBtn);
    addAndMakeVisible(muteBtn);

    // Верхняя панель
    settingsBtn.setClickingTogglesState(true);
    settingsBtn.onClick = [this]() {
        settingsOpen = settingsBtn.getToggleState();
        resized();
        repaint();
    };
    addAndMakeVisible(settingsBtn);

    // «Слушать себя»: обработанный звук идёт в выход Windows по умолчанию
    listenBtn.setClickingTogglesState(true);
    listenBtn.setColour(juce::TextButton::buttonOnColourId, juce::Colour(0xff247a5b));
    listenBtn.onClick = [this]() { setListening(listenBtn.getToggleState()); };
    addAndMakeVisible(listenBtn);

    listenVolume.setSliderStyle(juce::Slider::LinearHorizontal);
    listenVolume.setTextBoxStyle(juce::Slider::TextBoxRight, false, 62, 20);
    listenVolume.setRange(-30.0, 18.0, 0.5);
    listenVolume.setTextValueSuffix(" dB");
    listenVolume.setDoubleClickReturnValue(true, 6.0);
    listenVolume.setValue(settings.monitorGainDb, juce::dontSendNotification);
    listenVolume.onValueChange = [this]() {
        settings.monitorGainDb = static_cast<float>(listenVolume.getValue());
        monitor.setGainDb(settings.monitorGainDb);
    };
    addAndMakeVisible(listenVolume);

    // Задержка
    latencyLabel.setFont(juce::Font(juce::FontOptions(13.5f, juce::Font::bold)));
    addAndMakeVisible(latencyLabel);

    statusLabel.setFont(juce::Font(juce::FontOptions(12.0f)));
    statusLabel.setColour(juce::Label::textColourId, juce::Colours::lightgrey);
    addAndMakeVisible(statusLabel);

    latencyNoteLabel.setFont(juce::Font(juce::FontOptions(11.5f)));
    latencyNoteLabel.setColour(juce::Label::textColourId, juce::Colours::grey);
    latencyNoteLabel.setText(RU("* Сам VB-Cable добавляет собственную буферизацию (~10–20 мс сверх указанной)."),
                             juce::dontSendNotification);
    addAndMakeVisible(latencyNoteLabel);

    // Индикаторы и усиление
    addAndMakeVisible(inputMeter);
    addAndMakeVisible(outputMeter);
    inGainLbl.setJustificationType(juce::Justification::centred);
    outGainLbl.setJustificationType(juce::Justification::centred);
    addAndMakeVisible(inGainLbl);
    addAndMakeVisible(outGainLbl);

    auto configureGainSlider = [](juce::Slider& sl, float initVal) {
        sl.setSliderStyle(juce::Slider::LinearVertical);
        sl.setTextBoxStyle(juce::Slider::TextBoxBelow, false, 52, 20);
        sl.setRange(-24.0, 12.0, 0.5);
        sl.setDoubleClickReturnValue(true, 0.0); // двойной клик = 0 dB
        sl.setValue(initVal, juce::dontSendNotification);
    };
    configureGainSlider(inputGainSlider, settings.inputGainDb);
    configureGainSlider(outputGainSlider, settings.outputGainDb);

    inputGainSlider.onValueChange = [this]() {
        settings.inputGainDb = static_cast<float>(inputGainSlider.getValue());
        audioEngine.setInputGainDb(settings.inputGainDb);
    };
    outputGainSlider.onValueChange = [this]() {
        settings.outputGainDb = static_cast<float>(outputGainSlider.getValue());
        audioEngine.setOutputGainDb(settings.outputGainDb);
    };
    addAndMakeVisible(inputGainSlider);
    addAndMakeVisible(outputGainSlider);

    // Цепочка VST3
    addPluginBtn.setColour(juce::TextButton::buttonColourId, juce::Colour(0xff247a5b));
    addPluginBtn.onClick = [this]() { showAddPluginMenu(); };
    addAndMakeVisible(addPluginBtn);

    scanBtn.onClick = [this]() {
        if (pluginHost.isScanning())
        {
            pluginHost.cancelScan();
            scanBtn.setButtonText(RU("Сканировать VST3"));
            scanStatusLabel.setText(RU("Сканирование отменено"), juce::dontSendNotification);
            return;
        }

        scanBtn.setButtonText(RU("Остановить"));
        pluginHost.startAsyncScan(
            [this](const juce::String& status) {
                scanStatusLabel.setText(status, juce::dontSendNotification);
            },
            [this](int count, const juce::StringArray& failed) {
                scanBtn.setButtonText(RU("Сканировать VST3"));
                pluginHost.savePluginCache(presetManager.getPluginCacheFile());

                juce::String msg = RU("Найдено VST3: ") + juce::String(count);
                if (!failed.isEmpty())
                    msg += RU(" (проблемных, пропущено: ") + juce::String(failed.size()) + ")";
                scanStatusLabel.setText(msg, juce::dontSendNotification);
            });
    };
    addAndMakeVisible(scanBtn);

    pathsBtn.onClick = [this]() { editVst3PathsDialog(); };
    addAndMakeVisible(pathsBtn);

    scanStatusLabel.setColour(juce::Label::textColourId, juce::Colours::lightgrey);
    scanStatusLabel.setText(RU("В кеше плагинов: ") + juce::String(pluginHost.getAvailableEffectPlugins().size()),
                            juce::dontSendNotification);
    addAndMakeVisible(scanStatusLabel);

    chainTitle.setFont(juce::Font(juce::FontOptions(17.0f, juce::Font::bold)));
    addAndMakeVisible(chainTitle);
    chainList = std::make_unique<PluginChainList>(chainManager, audioEngine);
    chainViewport.setViewedComponent(chainList.get(), false);
    chainViewport.setScrollBarsShown(true, false);
    addAndMakeVisible(chainViewport);

    // Пресеты
    addAndMakeVisible(presetLbl);
    presetCombo.onChange = [this]() {
        if (suppressComboCallbacks)
            return;
        const auto name = presetCombo.getText();
        if (name.isEmpty())
            return;

        float inG = 0.0f, outG = 0.0f;
        juce::String warn;
        if (presetManager.loadPreset(name, chainManager, inG, outG, warn))
        {
            inputGainSlider.setValue(inG, juce::sendNotificationSync);
            outputGainSlider.setValue(outG, juce::sendNotificationSync);
            settings.lastPresetName = name;
            saveCurrentSettings();
            if (warn.isNotEmpty())
                juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon,
                                                       RU("Предупреждение загрузки пресета"), warn);
        }
    };
    addAndMakeVisible(presetCombo);

    savePresetBtn.onClick = [this]() {
        const auto name = presetCombo.getText();
        if (name.isEmpty())
        {
            saveAsPresetBtn.triggerClick();
            return;
        }
        presetManager.savePreset(name, chainManager, settings.inputGainDb, settings.outputGainDb);
        settings.lastPresetName = name;
        saveCurrentSettings();
    };
    addAndMakeVisible(savePresetBtn);

    saveAsPresetBtn.onClick = [this]() {
        auto* aw = new juce::AlertWindow(RU("Сохранить пресет"), RU("Введите название пресета:"),
                                         juce::MessageBoxIconType::NoIcon);
        aw->addTextEditor("name", settings.lastPresetName.isEmpty() ? juce::String("VoiceChain") : settings.lastPresetName);
        aw->addButton(RU("Сохранить"), 1);
        aw->addButton(RU("Отмена"), 0);

        aw->enterModalState(true, juce::ModalCallbackFunction::create([this, aw](int result) {
            if (result == 1)
            {
                const auto name = aw->getTextEditorContents("name").trim();
                if (name.isNotEmpty())
                {
                    presetManager.savePreset(name, chainManager, settings.inputGainDb, settings.outputGainDb);
                    settings.lastPresetName = name;
                    refreshPresetCombo();
                    presetCombo.setText(name, juce::dontSendNotification);
                    saveCurrentSettings();
                }
            }
        }), true); // окно удаляется само после колбэка
    };
    addAndMakeVisible(saveAsPresetBtn);

    delPresetBtn.onClick = [this]() {
        const auto name = presetCombo.getText();
        if (name.isEmpty())
            return;
        presetManager.deletePreset(name);
        if (settings.lastPresetName == name)
            settings.lastPresetName.clear();
        refreshPresetCombo();
        saveCurrentSettings();
    };
    addAndMakeVisible(delPresetBtn);

    trayToggle.setToggleState(settings.minimizeToTray, juce::dontSendNotification);
    trayToggle.onClick = [this]() {
        settings.minimizeToTray = trayToggle.getToggleState();
        saveCurrentSettings();
    };
    addAndMakeVisible(trayToggle);

    autoStartToggle.setToggleState(WindowsIntegration::isAutoStartEnabled(), juce::dontSendNotification);
    autoStartToggle.onClick = [this]() {
        const bool enable = autoStartToggle.getToggleState();
        if (WindowsIntegration::setAutoStartEnabled(enable))
            settings.autoStartWindows = enable;
        else
            autoStartToggle.setToggleState(!enable, juce::dontSendNotification);
        saveCurrentSettings();
    };
    addAndMakeVisible(autoStartToggle);
}

void MainComponent::populateDeviceLists()
{
    suppressComboCallbacks = true;

    inputCombo.clear(juce::dontSendNotification);
    outputCombo.clear(juce::dontSendNotification);

    const auto inputs = deviceSelector.getFilteredInputDevices();
    for (int i = 0; i < inputs.size(); ++i)
        inputCombo.addItem(inputs[i], i + 1);

    const auto outputs = deviceSelector.getOutputDevices();
    for (int i = 0; i < outputs.size(); ++i)
        outputCombo.addItem(outputs[i], i + 1);

    outputCombo.setEnabled(deviceSelector.getDriverMode() != DriverMode::Asio);

    suppressComboCallbacks = false;
}

void MainComponent::applySelectedAudioSettings()
{
    const double sr = sampleRateCombo.getText().getDoubleValue();
    const int bs    = bufferSizeCombo.getText().getIntValue();

    handleDeviceSelectionResult(deviceSelector.applyDeviceSetup(
        inputCombo.getText(), outputCombo.getText(),
        sr > 0.0 ? sr : 48000.0, bs > 0 ? bs : 128));
    saveCurrentSettings();
}

void MainComponent::handleDeviceSelectionResult(const DeviceSelectionResult& res)
{
    suppressComboCallbacks = true;

    if (res.inputDevice.isNotEmpty())
        inputCombo.setText(res.inputDevice, juce::dontSendNotification);
    if (res.outputDevice.isNotEmpty())
        outputCombo.setText(res.outputDevice, juce::dontSendNotification);

    sampleRateCombo.clear(juce::dontSendNotification);
    for (double r : deviceSelector.getSupportedSampleRates())
        if (r == 44100.0 || r == 48000.0)
            sampleRateCombo.addItem(juce::String(static_cast<int>(r)), static_cast<int>(r));
    sampleRateCombo.setText(juce::String(static_cast<int>(res.appliedSampleRate)), juce::dontSendNotification);

    bufferSizeCombo.clear(juce::dontSendNotification);
    for (int b : deviceSelector.getSupportedBufferSizes())
        bufferSizeCombo.addItem(juce::String(b), b);
    bufferSizeCombo.setText(juce::String(res.appliedBufferSize), juce::dontSendNotification);

    suppressComboCallbacks = false;

    const juce::String bannerText = res.success ? res.warning : res.statusMessage;
    alertLabel.setVisible(bannerText.isNotEmpty());
    alertLabel.setText("  " + bannerText, juce::dontSendNotification);

    showCableLink = !res.cableFound && deviceSelector.getDriverMode() != DriverMode::Asio;
    cableDownloadLink.setVisible(showCableLink);

    if (res.success)
    {
        settings.inputDevice  = res.inputDevice;
        settings.outputDevice = res.outputDevice;
        settings.sampleRate   = res.appliedSampleRate;
        settings.bufferSize   = res.appliedBufferSize;
        statusLabel.setText(res.statusMessage, juce::dontSendNotification);
        chainManager.prepareChainForAudio(res.appliedSampleRate, res.appliedBufferSize);

        // Параметры основного устройства изменились: перезапускаем прослушивание
        if (listenBtn.getToggleState())
            setListening(true);
    }
    else
    {
        statusLabel.setText(RU("Аудио остановлено"), juce::dontSendNotification);

        monitor.stop();
        listenBtn.setToggleState(false, juce::dontSendNotification);

        // Что-то не так с устройствами: сразу показываем настройки
        settingsOpen = true;
        settingsBtn.setToggleState(true, juce::dontSendNotification);
    }

    updateLatencyDisplay();
    resized();
}

void MainComponent::updateLatencyDisplay()
{
    const auto info = audioEngine.getLatencyInfo();

    juce::String txt = RU("Задержка ") + juce::String(info.getTotalMs(), 1) + RU(" мс")
                     + RU("  (вход ") + juce::String(info.samplesToMs(info.inputBufferSamples), 1)
                     + " + VST3 " + juce::String(info.getPluginMs(), 1)
                     + RU(" + выход ") + juce::String(info.samplesToMs(info.outputBufferSamples), 1) + ")";

    if (info.hasHighLatencyPlugin())
    {
        txt += RU("   [!] плагин с большой задержкой (lookahead)");
        latencyLabel.setColour(juce::Label::textColourId, juce::Colour(0xffff9f43));
    }
    else
    {
        latencyLabel.setColour(juce::Label::textColourId, juce::Colour(0xff38d39f));
    }
    latencyLabel.setText(txt, juce::dontSendNotification);
}

void MainComponent::setListening(bool shouldListen)
{
    if (!shouldListen)
    {
        monitor.stop();
        listenBtn.setToggleState(false, juce::dontSendNotification);
        return;
    }

    const auto err = monitor.start(audioEngine.getCurrentSampleRate(),
                                   audioEngine.getCurrentBlockSize(),
                                   settings.outputDevice);
    if (err.isNotEmpty())
    {
        monitor.stop();
        listenBtn.setToggleState(false, juce::dontSendNotification);
        juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon,
                                               RU("Слушать себя"), err);
    }
}

void MainComponent::updateSettingsVisibility()
{
    juce::Component* items[] = { &driverLabel, &driverCombo, &flexAsioBtn,
                                 &srLabel, &sampleRateCombo, &bufLabel, &bufferSizeCombo,
                                 &inputLabel, &inputCombo, &outputLabel, &outputCombo,
                                 &trayToggle, &autoStartToggle, &latencyNoteLabel, &pathsBtn, &scanBtn, &scanStatusLabel, &latencyLabel };
    for (auto* c : items)
        c->setVisible(settingsOpen);
}

void MainComponent::toggleGlobalBypass()
{
    const bool next = !audioEngine.isGlobalBypassed();
    audioEngine.setGlobalBypass(next);
    bypassBtn.setButtonText(next ? RU("Эффекты выключены") : RU("Обход эффектов"));
    bypassBtn.setColour(juce::TextButton::buttonColourId,
                        next ? juce::Colour(0xffc97a00) : juce::Colour(0xff2c3340));
    if (trayIcon != nullptr)
        trayIcon->updateVisualState(next, audioEngine.isMuted());
}

void MainComponent::toggleMute()
{
    const bool next = !audioEngine.isMuted();
    audioEngine.setMuted(next);
    muteBtn.setButtonText(next ? RU("Без звука") : RU("Mute"));
    muteBtn.setColour(juce::TextButton::buttonColourId,
                      next ? juce::Colour(0xffb52b2b) : juce::Colour(0xff2c3340));
    if (trayIcon != nullptr)
        trayIcon->updateVisualState(audioEngine.isGlobalBypassed(), next);
}

void MainComponent::showAddPluginMenu()
{
    const auto plugins = pluginHost.getAvailableEffectPlugins();
    if (plugins.isEmpty())
    {
        settingsOpen = true;
        settingsBtn.setToggleState(true, juce::dontSendNotification);
        resized();
        repaint();
        scanBtn.grabKeyboardFocus();
        return;
    }

    juce::PopupMenu menu;
    for (int i = 0; i < plugins.size(); ++i)
        menu.addItem(i + 1, plugins[i].name + "  [" + plugins[i].manufacturerName + "]");

    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&addPluginBtn),
                       [this, plugins](int id) {
        if (id > 0 && id <= plugins.size())
        {
            juce::String err;
            if (!chainManager.addPlugin(plugins[id - 1], err))
                juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon,
                                                       RU("Ошибка загрузки VST3"), err);
        }
    });
}

void MainComponent::editVst3PathsDialog()
{
    auto* aw = new juce::AlertWindow(RU("Пути поиска VST3"),
                                     RU("Папки с плагинами VST3, разделитель — точка с запятой:"),
                                     juce::MessageBoxIconType::NoIcon);
    aw->addTextEditor("paths", settings.vst3Paths.joinIntoString(";"));
    aw->addButton("OK", 1);
    aw->addButton(RU("Отмена"), 0);

    aw->enterModalState(true, juce::ModalCallbackFunction::create([this, aw](int result) {
        if (result == 1)
        {
            juce::StringArray newPaths;
            newPaths.addTokens(aw->getTextEditorContents("paths"), ";", "\"");
            newPaths.trim();
            newPaths.removeEmptyStrings();
            if (!newPaths.isEmpty())
            {
                settings.vst3Paths = newPaths;
                pluginHost.setSearchPaths(newPaths);
                saveCurrentSettings();
            }
        }
    }), true);
}

void MainComponent::refreshPresetCombo()
{
    suppressComboCallbacks = true;
    presetCombo.clear(juce::dontSendNotification);
    const auto names = presetManager.getPresetNames();
    for (int i = 0; i < names.size(); ++i)
        presetCombo.addItem(names[i], i + 1);
    suppressComboCallbacks = false;
}

void MainComponent::saveCurrentSettings()
{
    presetManager.saveSettings(settings);
}

void MainComponent::timerCallback()
{
    MeterTelemetry latest {};
    MeterTelemetry tmp {};
    bool got = false;

    while (audioEngine.popMeterTelemetry(tmp))
    {
        latest.inputPeak  = juce::jmax(latest.inputPeak, tmp.inputPeak);
        latest.outputPeak = juce::jmax(latest.outputPeak, tmp.outputPeak);
        latest.clipped    = latest.clipped || tmp.clipped;
        got = true;
    }

    inputMeter.pushPeakLinear(got ? latest.inputPeak : 0.0f, false);
    outputMeter.pushPeakLinear(got ? latest.outputPeak : 0.0f, got && latest.clipped);

    audioEngine.collectRetiredSnapshots();

    if (++timerTicks % 30 == 0)
        updateLatencyDisplay();
}

void MainComponent::paint(juce::Graphics& g)
{
    g.fillAll(juce::Colour(0xff1b1f27));

    if (settingsOpen && !settingsPanelBounds.isEmpty())
    {
        g.setColour(juce::Colour(0xff232833));
        g.fillRoundedRectangle(settingsPanelBounds.toFloat(), 6.0f);
    }
}

void MainComponent::resized()
{
    updateSettingsVisibility();
    auto area = getLocalBounds().reduced(12);

    if (alertLabel.isVisible())
    {
        auto banner = area.removeFromTop(34);
        if (cableDownloadLink.isVisible())
            cableDownloadLink.setBounds(banner.removeFromRight(160));
        alertLabel.setBounds(banner);
        area.removeFromTop(8);
    }

    // Верхняя панель: Настройки | Слушать себя + громкость | MUTE | BYPASS
    auto top = area.removeFromTop(34);
    settingsBtn.setBounds(top.removeFromLeft(110));
    top.removeFromLeft(12);
    listenBtn.setBounds(top.removeFromLeft(130));
    top.removeFromLeft(8);
    listenVolume.setBounds(top.removeFromLeft(200));
    bypassBtn.setBounds(top.removeFromRight(190));
    top.removeFromRight(6);
    muteBtn.setBounds(top.removeFromRight(70));

    area.removeFromTop(6);

    statusLabel.setBounds(area.removeFromTop(18));
    area.removeFromTop(6);

    // Панель настроек аудио (скрыта по умолчанию)
    settingsPanelBounds = {};
    if (settingsOpen)
    {
        auto panel = area.removeFromTop(192);
        settingsPanelBounds = panel;
        auto p = panel.reduced(10, 8);

        auto row1 = p.removeFromTop(28);
        driverLabel.setBounds(row1.removeFromLeft(62));
        driverCombo.setBounds(row1.removeFromLeft(160));
        row1.removeFromLeft(4);
        flexAsioBtn.setBounds(row1.removeFromLeft(74));
        row1.removeFromLeft(10);
        srLabel.setBounds(row1.removeFromLeft(58));
        sampleRateCombo.setBounds(row1.removeFromLeft(76));
        row1.removeFromLeft(8);
        bufLabel.setBounds(row1.removeFromLeft(50));
        bufferSizeCombo.setBounds(row1.removeFromLeft(70));

        p.removeFromTop(6);
        auto row2 = p.removeFromTop(28);
        inputLabel.setBounds(row2.removeFromLeft(118));
        inputCombo.setBounds(row2.removeFromLeft(290));
        row2.removeFromLeft(14);
        outputLabel.setBounds(row2.removeFromLeft(122));
        outputCombo.setBounds(row2);

        p.removeFromTop(6);
        auto row3 = p.removeFromTop(24);
        trayToggle.setBounds(row3.removeFromLeft(190));
        autoStartToggle.setBounds(row3.removeFromLeft(170));

        p.removeFromTop(4);
        latencyLabel.setBounds(p.removeFromTop(20));
        latencyNoteLabel.setBounds(p.removeFromTop(18));
        p.removeFromTop(5);
        auto library = p.removeFromTop(28);
        scanBtn.setBounds(library.removeFromLeft(144));
        library.removeFromLeft(6);
        pathsBtn.setBounds(library.removeFromLeft(96));
        library.removeFromLeft(8);
        scanStatusLabel.setBounds(library);

        area.removeFromTop(8);
    }

    // Нижняя панель: пресеты
    auto bottomBar = area.removeFromBottom(30);
    area.removeFromBottom(8);
    presetLbl.setBounds(bottomBar.removeFromLeft(58));
    presetCombo.setBounds(bottomBar.removeFromLeft(170));
    bottomBar.removeFromLeft(6);
    savePresetBtn.setBounds(bottomBar.removeFromLeft(84));
    bottomBar.removeFromLeft(4);
    saveAsPresetBtn.setBounds(bottomBar.removeFromLeft(112));
    bottomBar.removeFromLeft(4);
    delPresetBtn.setBounds(bottomBar.removeFromLeft(70));

    // Центр: IN | цепочка | OUT
    auto leftStrip = area.removeFromLeft(105);
    area.removeFromLeft(10);
    auto rightStrip = area.removeFromRight(105);
    area.removeFromRight(10);

    inGainLbl.setBounds(leftStrip.removeFromTop(18));
    inputMeter.setBounds(leftStrip.removeFromLeft(42));
    inputGainSlider.setBounds(leftStrip);

    outGainLbl.setBounds(rightStrip.removeFromTop(18));
    outputMeter.setBounds(rightStrip.removeFromRight(42));
    outputGainSlider.setBounds(rightStrip);

    auto chainHeader = area.removeFromTop(28);
    addPluginBtn.setBounds(chainHeader.removeFromRight(110));
    chainTitle.setBounds(chainHeader);
    area.removeFromTop(6);
    chainViewport.setBounds(area);
    if (chainList != nullptr)
        chainList->updateSize(juce::jmax(100, chainViewport.getMaximumVisibleWidth()),
                              chainViewport.getMaximumVisibleHeight());
}

} // namespace mvr
