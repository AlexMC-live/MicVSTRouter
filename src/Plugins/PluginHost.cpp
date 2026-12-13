#include "Plugins/PluginHost.h"
#include "Core/Text.h"

namespace mvr
{

PluginHost::PluginHost() : juce::Thread("VST3OutOfProcessScanner")
{
    formatManager.addFormat(new juce::VST3PluginFormat()); // менеджер забирает владение
    searchPaths = getDefaultVst3Paths();
}

PluginHost::~PluginHost()
{
    alive->store(false);
    cancelScan();
}

juce::StringArray PluginHost::getDefaultVst3Paths()
{
    juce::StringArray defaults;
    defaults.add("C:\\Program Files\\Common Files\\VST3");

    const auto userVst3 = juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
                              .getParentDirectory()
                              .getChildFile("Local\\Programs\\Common\\VST3");
    if (userVst3.isDirectory())
        defaults.add(userVst3.getFullPathName());

    return defaults;
}

void PluginHost::setSearchPaths(const juce::StringArray& paths)
{
    const juce::ScopedLock sl(pathLock);
    searchPaths = paths;
}

juce::StringArray PluginHost::getSearchPaths() const
{
    const juce::ScopedLock sl(pathLock);
    return searchPaths;
}

juce::File PluginHost::getScannerExecutable() const
{
    return juce::File::getSpecialLocation(juce::File::currentExecutableFile)
        .getParentDirectory()
        .getChildFile("VST3Scanner.exe");
}

void PluginHost::startAsyncScan(std::function<void(const juce::String&)> onProgress,
                                std::function<void(int, const juce::StringArray&)> onFinished)
{
    if (isThreadRunning())
        return;

    progressCallback = std::move(onProgress);
    finishedCallback = std::move(onFinished);
    startThread();
}

void PluginHost::cancelScan()
{
    signalThreadShouldExit();
    stopThread(5000);
}

juce::StringArray PluginHost::collectVst3Files() const
{
    juce::StringArray files;

    for (const auto& dirPath : getSearchPaths())
    {
        const juce::File root(dirPath);
        if (!root.isDirectory())
            continue;

        // VST3 бывают и файлами, и папками-бандлами *.vst3
        juce::RangedDirectoryIterator iter(root, true, "*.vst3", juce::File::findFilesAndDirectories);
        for (const auto& entry : iter)
        {
            const auto path = entry.getFile().getFullPathName();
            if (path.containsIgnoreCase(".vst3\\Contents\\")) // внутренности бандла пропускаем
                continue;
            files.addIfNotAlreadyThere(path);
        }
    }
    return files;
}

void PluginHost::run()
{
    auto aliveFlag = alive;
    auto progressCb = progressCallback;
    auto finishedCb = finishedCallback;

    const auto scannerExe = getScannerExecutable();
    if (!scannerExe.existsAsFile())
    {
        juce::StringArray missing;
        missing.add(RU("Не найден VST3Scanner.exe рядом с программой"));
        juce::MessageManager::callAsync([aliveFlag, finishedCb, missing]() {
            if (aliveFlag->load() && finishedCb)
                finishedCb(0, missing);
        });
        return;
    }

    const auto files = collectVst3Files();
    juce::Array<juce::PluginDescription> scanned;
    juce::StringArray failed;

    for (int i = 0; i < files.size() && !threadShouldExit(); ++i)
    {
        const auto& path = files[i];
        const auto shortName = juce::File(path).getFileName();

        juce::MessageManager::callAsync([aliveFlag, progressCb, shortName, idx = i + 1, total = files.size()]() {
            if (aliveFlag->load() && progressCb)
                progressCb(RU("Сканирование (") + juce::String(idx) + "/" + juce::String(total) + "): " + shortName);
        });

        juce::ChildProcess proc;
        const juce::StringArray cmd { scannerExe.getFullPathName(), path };

        if (!proc.start(cmd, juce::ChildProcess::wantStdOut))
        {
            failed.add(shortName + RU(" (не удалось запустить сканер)"));
            continue;
        }

        if (!proc.waitForProcessToFinish(15000))
        {
            proc.kill();
            failed.add(shortName + RU(" (таймаут)"));
            continue;
        }

        if (proc.getExitCode() != 0)
        {
            failed.add(shortName + RU(" (плагин упал при загрузке, пропущен)"));
            continue;
        }

        auto output = proc.readAllProcessOutput();
        const int xmlStart = output.indexOf("<SCAN_RESULT");
        if (xmlStart < 0)
            continue;

        if (auto xml = juce::parseXML(output.substring(xmlStart)))
        {
            for (auto* child : xml->getChildIterator())
            {
                juce::PluginDescription desc;
                if (desc.loadFromXml(*child))
                    scanned.add(desc);
            }
        }
    }

    juce::MessageManager::callAsync([this, aliveFlag, scanned, failed, finishedCb]() {
        if (!aliveFlag->load())
            return;

        knownPlugins.clear();
        for (const auto& d : scanned)
            knownPlugins.addType(d);

        if (finishedCb)
            finishedCb(scanned.size(), failed);
    });
}

juce::Array<juce::PluginDescription> PluginHost::getAvailableEffectPlugins() const
{
    juce::Array<juce::PluginDescription> effects;
    for (const auto& desc : knownPlugins.getTypes())
        if (!desc.isInstrument || desc.numInputChannels > 0)
            effects.add(desc);
    return effects;
}

std::unique_ptr<juce::AudioPluginInstance> PluginHost::createPluginInstance(const juce::PluginDescription& desc,
                                                                            double sampleRate,
                                                                            int blockSize,
                                                                            juce::String& errorOut)
{
    auto instance = formatManager.createPluginInstance(desc, sampleRate, getMaxBlockSizeFor(blockSize), errorOut);
    if (instance == nullptr)
        return nullptr;

    // Sidechain и прочие дополнительные шины отключаем: в цепочку подаётся только основной стерео-буфер
    instance->disableNonMainBuses();

    const auto stereo = juce::AudioChannelSet::stereo();
    const auto mono   = juce::AudioChannelSet::mono();

    auto trySetLayout = [&instance](const juce::AudioChannelSet& cs)
    {
        return instance->setChannelLayoutOfBus(true, 0, cs) && instance->setChannelLayoutOfBus(false, 0, cs);
    };

    if (!trySetLayout(stereo))
        trySetLayout(mono);

    const int inCh  = instance->getMainBusNumInputChannels();
    const int outCh = instance->getMainBusNumOutputChannels();
    if (inCh < 1 || inCh > 2 || outCh < 1 || outCh > 2)
    {
        errorOut = RU("Плагин не поддерживает моно/стерео конфигурацию каналов.");
        return nullptr;
    }

    instance->setNonRealtime(false);
    instance->prepareToPlay(sampleRate, getMaxBlockSizeFor(blockSize));
    return instance;
}

void PluginHost::savePluginCache(const juce::File& cacheFile) const
{
    if (auto xml = knownPlugins.createXml())
        xml->writeTo(cacheFile);
}

void PluginHost::loadPluginCache(const juce::File& cacheFile)
{
    if (cacheFile.existsAsFile())
        if (auto xml = juce::parseXML(cacheFile))
            knownPlugins.recreateFromXml(*xml);
}

} // namespace mvr
