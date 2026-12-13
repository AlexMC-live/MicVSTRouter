#include "Audio/DeviceSelector.h"
#include "Core/Text.h"
#include <cmath>
#include <cstdlib>

namespace mvr
{

DeviceSelector::DeviceSelector(juce::AudioDeviceManager& manager)
    : deviceManager(manager)
{
}

DeviceSelector::~DeviceSelector()
{
    stopTimer();
    detachDeviceListListener();
}

bool DeviceSelector::isAsioCompiledIn() const noexcept
{
#if JUCE_ASIO
    return true;
#else
    return false;
#endif
}

juce::String DeviceSelector::getJuceTypeName(DriverMode mode) const
{
    switch (mode)
    {
        case DriverMode::WasapiShared:    return "Windows Audio";
        case DriverMode::WasapiExclusive: return "Windows Audio (Exclusive Mode)";
        case DriverMode::Asio:            return "ASIO";
    }
    return "Windows Audio";
}

bool DeviceSelector::setDriverMode(DriverMode mode)
{
    const juce::String target = getJuceTypeName(mode);

    bool found = false;
    for (auto* type : deviceManager.getAvailableDeviceTypes())
    {
        if (type->getTypeName() == target)
        {
            found = true;
            break;
        }
    }
    if (!found)
        return false;

    detachDeviceListListener();

    // Закрываем устройство до и после смены типа, чтобы случайно не открылись
    // устройства «по умолчанию» (иначе микрофон на секунду зазвучит в колонках).
    deviceManager.closeAudioDevice();
    deviceManager.setCurrentAudioDeviceType(target, true);
    deviceManager.closeAudioDevice();
    currentMode = mode;

    if (auto* type = deviceManager.getCurrentDeviceTypeObject())
        type->scanForDevices();

    attachDeviceListListener();
    return true;
}

void DeviceSelector::attachDeviceListListener()
{
    if (auto* type = deviceManager.getCurrentDeviceTypeObject())
    {
        type->addListener(this);
        listenedType = type;
    }
}

void DeviceSelector::detachDeviceListListener()
{
    if (listenedType != nullptr)
    {
        listenedType->removeListener(this);
        listenedType = nullptr;
    }
}

bool DeviceSelector::isCableName(const juce::String& name)
{
    const auto l = name.toLowerCase();
    return l.contains("cable") || l.contains("voicemeeter") || l.contains("vb-audio");
}

bool DeviceSelector::isVirtualLoopbackInput(const juce::String& deviceName)
{
    const auto lower = deviceName.toLowerCase();

    juce::StringArray blocked;
    blocked.add("cable output");
    blocked.add("cable out");
    blocked.add("vb-audio");
    blocked.add("voicemeeter");
    blocked.add("steam streaming");
    blocked.add("stereo mix");
    blocked.add(RU("стерео микшер").toLowerCase());
    blocked.add("what u hear");
    blocked.add("loopback");

    for (const auto& token : blocked)
        if (lower.contains(token))
            return true;

    return false;
}

bool DeviceSelector::isPotentialFeedbackPair(const juce::String& inputName, const juce::String& outputName)
{
    if (inputName.isEmpty() || outputName.isEmpty())
        return false;

    const auto inL  = inputName.toLowerCase();
    const auto outL = outputName.toLowerCase();

    // Вход CABLE Output -> выход CABLE Input: звук ходит по кругу
    const bool inIsCable  = inL.contains("cable out") || inL.contains("cable output") || inL.contains("vb-audio virtual cable");
    const bool outIsCable = outL.contains("cable in") || outL.contains("cable input") || outL.contains("vb-audio virtual cable");
    if (inIsCable && outIsCable)
        return true;

    if (inL == outL && isCableName(inL))
        return true;

    if (inL.contains("voicemeeter") && outL.contains("voicemeeter"))
        return true;

    return false;
}

juce::String DeviceSelector::findBestVirtualCableOutput(const juce::StringArray& outputDevices)
{
    // Приоритет: "CABLE Input" -> "CABLE In 16ch" -> "VoiceMeeter" -> "VB-Audio"
    const char* const priorities[] = { "cable input", "cable in 16ch", "voicemeeter", "vb-audio" };

    for (const auto* pattern : priorities)
        for (const auto& dev : outputDevices)
            if (dev.toLowerCase().contains(pattern))
                return dev;

    return {};
}

juce::StringArray DeviceSelector::getFilteredInputDevices() const
{
    juce::StringArray result;
    if (auto* type = deviceManager.getCurrentDeviceTypeObject())
    {
        const auto rawInputs = type->getDeviceNames(true);

        // В ASIO имя драйвера общее для входа и выхода (например FlexASIO)
        if (currentMode == DriverMode::Asio)
            return rawInputs;

        for (const auto& name : rawInputs)
            if (!isVirtualLoopbackInput(name))
                result.add(name);
    }
    return result;
}

juce::StringArray DeviceSelector::getOutputDevices() const
{
    if (auto* type = deviceManager.getCurrentDeviceTypeObject())
        return type->getDeviceNames(false);
    return {};
}

juce::Array<double> DeviceSelector::getSupportedSampleRates() const
{
    if (auto* dev = deviceManager.getCurrentAudioDevice())
        return dev->getAvailableSampleRates();
    return { 48000.0, 44100.0 };
}

juce::Array<int> DeviceSelector::getSupportedBufferSizes() const
{
    if (auto* dev = deviceManager.getCurrentAudioDevice())
        return dev->getAvailableBufferSizes();
    return { 64, 128, 192, 256, 480, 512 };
}

double DeviceSelector::pickBestSampleRate(const juce::Array<double>& available, double preferred) const
{
    if (available.isEmpty())
        return 48000.0;
    if (available.contains(preferred))
        return preferred;
    if (available.contains(48000.0))
        return 48000.0;
    if (available.contains(44100.0))
        return 44100.0;

    double best = available[0];
    for (double r : available)
        if (std::abs(r - preferred) < std::abs(best - preferred))
            best = r;
    return best;
}

int DeviceSelector::pickBestBufferSize(const juce::Array<int>& available, int preferred) const
{
    if (available.isEmpty())
        return 128;
    if (preferred > 0 && available.contains(preferred))
        return preferred;

    const int target = preferred > 0 ? preferred : 128;
    int best = available[0];
    for (int b : available)
        if (std::abs(b - target) < std::abs(best - target))
            best = b;
    return best;
}

DeviceSelectionResult DeviceSelector::autoConfigureDevices(const juce::String& savedInput,
                                                           const juce::String& savedOutput,
                                                           double preferredRate,
                                                           int preferredBuffer)
{
    DeviceSelectionResult res;
    auto* type = deviceManager.getCurrentDeviceTypeObject();
    if (type == nullptr)
    {
        res.statusMessage = RU("Аудиодрайвер недоступен.");
        return res;
    }

    const auto allOutputs     = type->getDeviceNames(false);
    const auto filteredInputs = getFilteredInputDevices();

    // 1. Выход: сохранённый -> автопоиск VB-Cable (в ASIO — FlexASIO)
    juce::String chosenOutput;
    if (currentMode == DriverMode::Asio)
    {
        if (savedOutput.isNotEmpty() && allOutputs.contains(savedOutput))
            chosenOutput = savedOutput;

        if (chosenOutput.isEmpty())
            for (const auto& name : allOutputs)
                if (name.toLowerCase().contains("flexasio")) { chosenOutput = name; break; }

        if (chosenOutput.isEmpty() && !allOutputs.isEmpty())
            chosenOutput = allOutputs[0];

        res.cableFound = true;
    }
    else
    {
        if (savedOutput.isNotEmpty() && allOutputs.contains(savedOutput))
            chosenOutput = savedOutput;
        else
            chosenOutput = findBestVirtualCableOutput(allOutputs);

        // «Кабель найден», если он вообще есть в системе
        res.cableFound = findBestVirtualCableOutput(allOutputs).isNotEmpty();
    }

    if (!res.cableFound || chosenOutput.isEmpty())
    {
        deviceManager.closeAudioDevice();
        res.cableFound    = res.cableFound && chosenOutput.isNotEmpty();
        res.statusMessage = RU("VB-Audio Virtual Cable не найден. Установите бесплатный драйвер с vb-audio.com/Cable, перезагрузите ПК и перезапустите программу.");
        return res;
    }

    // 2. Вход: сохранённый -> микрофон по умолчанию -> первый реальный
    juce::String chosenInput;
    if (currentMode == DriverMode::Asio)
    {
        chosenInput = chosenOutput;
    }
    else if (savedInput.isNotEmpty() && filteredInputs.contains(savedInput))
    {
        chosenInput = savedInput;
    }
    else
    {
        const auto rawInputs = type->getDeviceNames(true);
        const int defIdx = type->getDefaultDeviceIndex(true);
        if (defIdx >= 0 && defIdx < rawInputs.size() && !isVirtualLoopbackInput(rawInputs[defIdx]))
            chosenInput = rawInputs[defIdx];
        else if (!filteredInputs.isEmpty())
            chosenInput = filteredInputs[0];
    }

    if (chosenInput.isEmpty())
    {
        deviceManager.closeAudioDevice();
        res.outputDevice  = chosenOutput;
        res.statusMessage = RU("Не найден ни один реальный микрофон. Подключите микрофон.");
        return res;
    }

    auto applied = applyDeviceSetup(chosenInput, chosenOutput, preferredRate, preferredBuffer);
    applied.cableFound = res.cableFound;
    return applied;
}

DeviceSelectionResult DeviceSelector::applyDeviceSetup(const juce::String& inputName,
                                                       const juce::String& outputName,
                                                       double preferredRate,
                                                       int preferredBuffer)
{
    DeviceSelectionResult res;
    res.inputDevice  = inputName;
    res.outputDevice = outputName;
    res.cableFound   = true;

    if (inputName.isEmpty() || outputName.isEmpty())
    {
        deviceManager.closeAudioDevice();
        res.statusMessage = RU("Не выбраны устройства ввода и вывода.");
        return res;
    }

    // Защита от петли: вход CABLE Output + выход CABLE Input
    if (currentMode != DriverMode::Asio && isPotentialFeedbackPair(inputName, outputName))
    {
        deviceManager.closeAudioDevice();
        res.feedbackBlocked = true;
        res.statusMessage = RU("ОБНАРУЖЕНА ПЕТЛЯ ОБРАТНОЙ СВЯЗИ: вход и выход — один и тот же виртуальный кабель. Запуск заблокирован.");
        return res;
    }

    lastDesiredInput  = inputName;
    lastDesiredOutput = outputName;
    lastDesiredRate   = preferredRate;
    lastDesiredBuffer = preferredBuffer;

    juce::AudioDeviceManager::AudioDeviceSetup setup;
    setup.inputDeviceName  = inputName;
    setup.outputDeviceName = (currentMode == DriverMode::Asio) ? inputName : outputName;
    setup.useDefaultInputChannels  = true;
    setup.useDefaultOutputChannels = true;
    setup.sampleRate = preferredRate > 0.0 ? preferredRate : 48000.0;
    setup.bufferSize = preferredBuffer > 0 ? preferredBuffer : 128;

    juce::String err = deviceManager.setAudioDeviceSetup(setup, true);

    // Параметры не подошли: открываем со значениями устройства и подбираем ближайшие рабочие
    if (err.isNotEmpty())
    {
        setup.sampleRate = 0.0;
        setup.bufferSize = 0;
        err = deviceManager.setAudioDeviceSetup(setup, true);

        if (err.isEmpty())
        {
            if (auto* dev = deviceManager.getCurrentAudioDevice())
            {
                setup.sampleRate = pickBestSampleRate(dev->getAvailableSampleRates(), preferredRate);
                setup.bufferSize = pickBestBufferSize(dev->getAvailableBufferSizes(), preferredBuffer);
                err = deviceManager.setAudioDeviceSetup(setup, true);
            }
        }
    }

    if (err.isNotEmpty() || deviceManager.getCurrentAudioDevice() == nullptr)
    {
        deviceManager.closeAudioDevice();
        res.statusMessage = RU("Не удалось открыть аудиоустройства: ") + err;
        return res;
    }

    auto* dev = deviceManager.getCurrentAudioDevice();
    res.success           = true;
    res.appliedSampleRate = dev->getCurrentSampleRate();
    res.appliedBufferSize = dev->getCurrentBufferSizeSamples();
    res.statusMessage     = RU("Активно: ") + dev->getTypeName() + " | "
                          + juce::String(res.appliedSampleRate / 1000.0, 1) + " kHz / "
                          + juce::String(res.appliedBufferSize) + " smp";

    if (currentMode != DriverMode::Asio && !isCableName(outputName))
        res.warning = RU("Выбран выход, который не является виртуальным кабелем: ваш голос будет звучать в нём.");

    return res;
}

void DeviceSelector::audioDeviceListChanged()
{
    // Windows присылает несколько событий подряд; собственные переключения игнорируем
    if (busy || juce::Time::getMillisecondCounter() < ignoreEventsUntilMs)
        return;
    startTimer(700);
}

void DeviceSelector::timerCallback()
{
    stopTimer();
    busy = true;
    auto res = autoConfigureDevices(lastDesiredInput, lastDesiredOutput, lastDesiredRate, lastDesiredBuffer);
    busy = false;
    ignoreEventsUntilMs = juce::Time::getMillisecondCounter() + 1500;

    if (onHotPlugReconnected)
        onHotPlugReconnected(res);
}

juce::String DeviceSelector::getFlexAsioHelpText()
{
    return RU(
        "В режиме ASIO один драйвер обслуживает и вход, и выход.\n"
        "Для связки «Микрофон -> VB-Cable» через FlexASIO создайте файл:\n"
        "%USERPROFILE%\\FlexASIO.toml\n\n"
        "Пример содержимого:\n\n"
        "backend = \"Windows WASAPI\"\n"
        "bufferSizeSamples = 128\n\n"
        "[input]\n"
        "device = \"Микрофон (fifine Microphone)\"\n\n"
        "[output]\n"
        "device = \"CABLE Input (VB-Audio Virtual Cable)\"\n\n"
        "Точные названия устройств копируйте из списков в режиме WASAPI.");
}

} // namespace mvr
