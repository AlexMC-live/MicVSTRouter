#pragma once
#include <juce_gui_extra/juce_gui_extra.h>
#include <functional>

namespace mvr
{

// Автозапуск через реестр (HKCU\...\Run)
namespace WindowsIntegration
{
    bool setAutoStartEnabled(bool enable);
    bool isAutoStartEnabled();
}

// Глобальная горячая клавиша Ctrl+Shift+B (Win32 RegisterHotKey).
// Работает, даже если окно свёрнуто в трей, а фокус в игре или Discord.
class GlobalBypassHotkey
{
public:
    explicit GlobalBypassHotkey(std::function<void()> onTriggered);
    ~GlobalBypassHotkey();

    bool isRegistered() const noexcept { return registered; }

private:
    void* messageHwnd = nullptr;
    bool registered   = false;
    std::function<void()> callback;
};

// Иконка в системном трее
class AppTrayIcon : public juce::SystemTrayIconComponent
{
public:
    struct Callbacks
    {
        std::function<void()> onShowWindow;
        std::function<void()> onToggleBypass;
        std::function<void()> onToggleMute;
        std::function<void()> onQuit;
        std::function<bool()> isBypassed;
        std::function<bool()> isMuted;
    };

    explicit AppTrayIcon(Callbacks cbs);

    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDoubleClick(const juce::MouseEvent&) override;
    void updateVisualState(bool bypassed, bool muted);

private:
    juce::Image createMicIcon(juce::Colour accentColour) const;
    Callbacks callbacks;
};

} // namespace mvr
