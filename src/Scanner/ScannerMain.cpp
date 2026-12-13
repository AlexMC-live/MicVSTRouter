#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_events/juce_events.h>
#include <cstdio>
#include <cstdlib>

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
 #include <shellapi.h>
#endif

// Отдельный процесс: проверяет один VST3-файл и печатает XML с описанием плагина.
// Если плагин при загрузке падает, падает только этот процесс, а основное приложение
// помечает файл как проблемный и идёт дальше.
int main(int argc, char* argv[])
{
    juce::String pluginPath;

   #if JUCE_WINDOWS
    juce::ignoreUnused(argc, argv);
    int wideArgc = 0;
    LPWSTR* wideArgv = CommandLineToArgvW(GetCommandLineW(), &wideArgc);
    if (wideArgv != nullptr)
    {
        if (wideArgc >= 2)
            pluginPath = juce::String(wideArgv[1]); // путь с кириллицей в имени пользователя
        LocalFree(wideArgv);
    }
   #else
    if (argc >= 2)
        pluginPath = juce::String::fromUTF8(argv[1]);
   #endif

    if (pluginPath.isEmpty())
        return 1;

    juce::ScopedJuceInitialiser_GUI juceInit;

    juce::VST3PluginFormat vst3Format;
    juce::OwnedArray<juce::PluginDescription> foundTypes;
    vst3Format.findAllTypesForFile(foundTypes, pluginPath);

    juce::XmlElement root("SCAN_RESULT");
    for (auto* desc : foundTypes)
        if (auto xml = desc->createXml())
            root.addChildElement(xml.release());

    const juce::String text = root.toString();
    std::fputs(text.toRawUTF8(), stdout);
    std::fflush(stdout);

    // Выходим сразу: часть плагинов падает при выгрузке DLL
    std::_Exit(0);
}
