#include "Presets/PresetManager.h"

namespace mvr
{

PresetManager::PresetManager()
{
    getAppDataDir().createDirectory();
    getPresetsDir().createDirectory();
}

juce::File PresetManager::getAppDataDir() const
{
    return juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory).getChildFile("MicVSTRouter");
}

juce::File PresetManager::getPresetsDir() const      { return getAppDataDir().getChildFile("Presets"); }
juce::File PresetManager::getPluginCacheFile() const { return getAppDataDir().getChildFile("vst3_cache.xml"); }
juce::File PresetManager::getSettingsFile() const    { return getAppDataDir().getChildFile("settings.xml"); }

juce::File PresetManager::getPresetFile(const juce::String& name) const
{
    return getPresetsDir().getChildFile(juce::File::createLegalFileName(name) + ".mvrpreset");
}

AppSettings PresetManager::loadSettings() const
{
    AppSettings s;
    s.vst3Paths = PluginHost::getDefaultVst3Paths();

    const auto file = getSettingsFile();
    if (!file.existsAsFile())
        return s;

    if (auto xml = juce::parseXML(file))
    {
        s.driverMode       = static_cast<DriverMode>(juce::jlimit(0, 2, xml->getIntAttribute("driverMode", 0)));
        s.inputDevice      = xml->getStringAttribute("inputDevice");
        s.outputDevice     = xml->getStringAttribute("outputDevice");
        s.sampleRate       = xml->getDoubleAttribute("sampleRate", 48000.0);
        s.bufferSize       = xml->getIntAttribute("bufferSize", 128);
        s.inputGainDb      = static_cast<float>(xml->getDoubleAttribute("inputGainDb", 0.0));
        s.outputGainDb     = static_cast<float>(xml->getDoubleAttribute("outputGainDb", 0.0));
        s.monitorGainDb    = juce::jlimit(-30.0f, 18.0f, static_cast<float>(xml->getDoubleAttribute("monitorGainDb", 6.0)));

        // Случайно выкрученное усиление (перегруз) не должно переживать перезапуск
        if (s.inputGainDb > 6.0f || s.inputGainDb < -12.0f)
            s.inputGainDb = 0.0f;
        if (s.outputGainDb > 6.0f || s.outputGainDb < -12.0f)
            s.outputGainDb = 0.0f;
        s.lastPresetName   = xml->getStringAttribute("lastPresetName");
        s.minimizeToTray   = xml->getBoolAttribute("minimizeToTray", true);
        s.autoStartWindows = xml->getBoolAttribute("autoStartWindows", false);

        if (auto* pathsEl = xml->getChildByName("VST3_PATHS"))
        {
            juce::StringArray loaded;
            for (auto* p : pathsEl->getChildWithTagNameIterator("PATH"))
                loaded.add(p->getStringAttribute("dir"));
            if (!loaded.isEmpty())
                s.vst3Paths = loaded;
        }
    }
    return s;
}

void PresetManager::saveSettings(const AppSettings& s) const
{
    juce::XmlElement xml("MIC_VST_ROUTER_SETTINGS");
    xml.setAttribute("driverMode", static_cast<int>(s.driverMode));
    xml.setAttribute("inputDevice", s.inputDevice);
    xml.setAttribute("outputDevice", s.outputDevice);
    xml.setAttribute("sampleRate", s.sampleRate);
    xml.setAttribute("bufferSize", s.bufferSize);
    xml.setAttribute("inputGainDb", static_cast<double>(s.inputGainDb));
    xml.setAttribute("outputGainDb", static_cast<double>(s.outputGainDb));
    xml.setAttribute("monitorGainDb", static_cast<double>(s.monitorGainDb));
    xml.setAttribute("lastPresetName", s.lastPresetName);
    xml.setAttribute("minimizeToTray", s.minimizeToTray);
    xml.setAttribute("autoStartWindows", s.autoStartWindows);

    auto* pathsEl = xml.createNewChildElement("VST3_PATHS");
    for (const auto& dir : s.vst3Paths)
        pathsEl->createNewChildElement("PATH")->setAttribute("dir", dir);

    xml.writeTo(getSettingsFile());
}

juce::StringArray PresetManager::getPresetNames() const
{
    juce::StringArray names;
    for (const auto& f : getPresetsDir().findChildFiles(juce::File::findFiles, false, "*.mvrpreset"))
        names.add(f.getFileNameWithoutExtension());
    names.sort(true);
    return names;
}

bool PresetManager::savePreset(const juce::String& name, const ChainManager& chain,
                               float inputGainDb, float outputGainDb) const
{
    if (name.trim().isEmpty())
        return false;

    juce::XmlElement root("MVR_CHAIN_PRESET");
    root.setAttribute("inputGainDb", static_cast<double>(inputGainDb));
    root.setAttribute("outputGainDb", static_cast<double>(outputGainDb));

    for (int i = 0; i < chain.getNumPlugins(); ++i)
    {
        const auto* node = chain.getNode(i);
        if (node == nullptr || node->instance == nullptr)
            continue;

        auto* slotEl = root.createNewChildElement("PLUGIN_SLOT");
        slotEl->setAttribute("bypassed", node->bypassed.load(std::memory_order_relaxed));

        if (auto descXml = node->description.createXml())
            slotEl->addChildElement(descXml.release());

        juce::MemoryBlock state;
        node->instance->getStateInformation(state);
        slotEl->setAttribute("stateBase64", state.toBase64Encoding());
    }

    return root.writeTo(getPresetFile(name));
}

bool PresetManager::loadPreset(const juce::String& name, ChainManager& chain,
                               float& outInputGainDb, float& outOutputGainDb,
                               juce::String& warningsOut) const
{
    const auto file = getPresetFile(name);
    if (!file.existsAsFile())
        return false;

    auto xml = juce::parseXML(file);
    if (xml == nullptr || !xml->hasTagName("MVR_CHAIN_PRESET"))
        return false;

    outInputGainDb  = static_cast<float>(xml->getDoubleAttribute("inputGainDb", 0.0));
    outOutputGainDb = static_cast<float>(xml->getDoubleAttribute("outputGainDb", 0.0));

    chain.clearChain();

    for (auto* slotEl : xml->getChildWithTagNameIterator("PLUGIN_SLOT"))
    {
        auto* descEl = slotEl->getChildByName("PLUGIN");
        if (descEl == nullptr)
            continue;

        juce::PluginDescription desc;
        if (!desc.loadFromXml(*descEl))
            continue;

        juce::MemoryBlock state;
        const auto b64 = slotEl->getStringAttribute("stateBase64");
        if (b64.isNotEmpty())
            state.fromBase64Encoding(b64);

        juce::String err;
        if (!chain.addPlugin(desc, err, &state, slotEl->getBoolAttribute("bypassed", false)))
            warningsOut += desc.name + ": " + err + "\n";
    }
    return true;
}

bool PresetManager::deletePreset(const juce::String& name) const
{
    return getPresetFile(name).deleteFile();
}

} // namespace mvr
