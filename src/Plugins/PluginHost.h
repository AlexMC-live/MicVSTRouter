#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <atomic>
#include <functional>
#include <memory>

namespace mvr
{

// Формат VST3, пути поиска, кеш найденных плагинов и сканирование
// в отдельном процессе VST3Scanner.exe.
class PluginHost : private juce::Thread
{
public:
    PluginHost();
    ~PluginHost() override;

    void setSearchPaths(const juce::StringArray& paths);
    juce::StringArray getSearchPaths() const;
    static juce::StringArray getDefaultVst3Paths();

    void startAsyncScan(std::function<void(const juce::String&)> onProgress,
                        std::function<void(int, const juce::StringArray&)> onFinished);
    void cancelScan();
    bool isScanning() const noexcept { return isThreadRunning(); }

    juce::Array<juce::PluginDescription> getAvailableEffectPlugins() const;

    std::unique_ptr<juce::AudioPluginInstance> createPluginInstance(const juce::PluginDescription& desc,
                                                                    double sampleRate,
                                                                    int blockSize,
                                                                    juce::String& errorOut);

    void savePluginCache(const juce::File& cacheFile) const;
    void loadPluginCache(const juce::File& cacheFile);

    // Максимальный размер блока, с которым готовятся плагины (запас на случай больших буферов)
    static int getMaxBlockSizeFor(int deviceBlockSize) noexcept
    {
        return juce::jmax(deviceBlockSize * 2, 1024);
    }

private:
    void run() override;
    juce::StringArray collectVst3Files() const;
    juce::File getScannerExecutable() const;

    juce::AudioPluginFormatManager formatManager;
    juce::KnownPluginList knownPlugins;
    juce::CriticalSection pathLock;
    juce::StringArray searchPaths;

    std::function<void(const juce::String&)> progressCallback;
    std::function<void(int, const juce::StringArray&)> finishedCallback;
    std::shared_ptr<std::atomic<bool>> alive = std::make_shared<std::atomic<bool>>(true);
};

} // namespace mvr
