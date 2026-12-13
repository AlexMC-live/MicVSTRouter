#include "UI/SystemTrayAndHotkeys.h"
#include "Core/Text.h"

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
 #include <cwchar>
#endif

namespace mvr
{

namespace WindowsIntegration
{
   #if JUCE_WINDOWS
    static const wchar_t* const kRunKeyPath   = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
    static const wchar_t* const kAppValueName = L"MicVSTRouter";
   #endif

    bool setAutoStartEnabled(bool enable)
    {
       #if JUCE_WINDOWS
        HKEY hKey = nullptr;
        if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKeyPath, 0, KEY_SET_VALUE, &hKey) != ERROR_SUCCESS)
            return false;

        bool ok = false;
        if (enable)
        {
            const juce::String cmd = "\"" + juce::File::getSpecialLocation(juce::File::currentExecutableFile).getFullPathName()
                                   + "\" --minimized";
            const wchar_t* wide = cmd.toWideCharPointer();
            const DWORD bytes = static_cast<DWORD>((std::wcslen(wide) + 1) * sizeof(wchar_t));
            ok = (RegSetValueExW(hKey, kAppValueName, 0, REG_SZ,
                                 reinterpret_cast<const BYTE*>(wide), bytes) == ERROR_SUCCESS);
        }
        else
        {
            const auto res = RegDeleteValueW(hKey, kAppValueName);
            ok = (res == ERROR_SUCCESS || res == ERROR_FILE_NOT_FOUND);
        }
        RegCloseKey(hKey);
        return ok;
       #else
        juce::ignoreUnused(enable);
        return false;
       #endif
    }

    bool isAutoStartEnabled()
    {
       #if JUCE_WINDOWS
        HKEY hKey = nullptr;
        if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKeyPath, 0, KEY_QUERY_VALUE, &hKey) != ERROR_SUCCESS)
            return false;

        DWORD type = 0;
        const bool exists = (RegQueryValueExW(hKey, kAppValueName, nullptr, &type, nullptr, nullptr) == ERROR_SUCCESS);
        RegCloseKey(hKey);
        return exists;
       #else
        return false;
       #endif
    }
}

#if JUCE_WINDOWS
static LRESULT CALLBACK hotkeyWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_HOTKEY && wp == 1)
    {
        auto* cb = reinterpret_cast<std::function<void()>*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (cb != nullptr && *cb)
            (*cb)();
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}
#endif

GlobalBypassHotkey::GlobalBypassHotkey(std::function<void()> onTriggered)
    : callback(std::move(onTriggered))
{
   #if JUCE_WINDOWS
    static const wchar_t* const kClassName = L"MicVSTRouterHotkeyMsgWnd";

    WNDCLASSW wc {};
    wc.lpfnWndProc   = hotkeyWndProc;
    wc.hInstance     = GetModuleHandleW(nullptr);
    wc.lpszClassName = kClassName;
    RegisterClassW(&wc); // повторная регистрация вернёт 0 — это нормально

    HWND hwnd = CreateWindowExW(0, kClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, wc.hInstance, nullptr);
    if (hwnd != nullptr)
    {
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&callback));
        messageHwnd = hwnd;
        registered = RegisterHotKey(hwnd, 1, MOD_CONTROL | MOD_SHIFT | MOD_NOREPEAT, 'B') != 0;
    }
   #endif
}

GlobalBypassHotkey::~GlobalBypassHotkey()
{
   #if JUCE_WINDOWS
    if (messageHwnd != nullptr)
    {
        auto hwnd = static_cast<HWND>(messageHwnd);
        if (registered)
            UnregisterHotKey(hwnd, 1);
        DestroyWindow(hwnd);
        messageHwnd = nullptr;
    }
   #endif
}

AppTrayIcon::AppTrayIcon(Callbacks cbs)
    : callbacks(std::move(cbs))
{
    setIconTooltip("MicVSTRouter");
    updateVisualState(false, false);
}

juce::Image AppTrayIcon::createMicIcon(juce::Colour accentColour) const
{
    juce::Image img(juce::Image::ARGB, 32, 32, true);
    juce::Graphics g(img);

    g.setColour(juce::Colour(0xff1e222a));
    g.fillEllipse(1.0f, 1.0f, 30.0f, 30.0f);

    g.setColour(accentColour);
    g.fillRoundedRectangle(11.0f, 6.0f, 10.0f, 14.0f, 5.0f);
    g.drawLine(16.0f, 22.0f, 16.0f, 26.0f, 2.5f);
    g.drawLine(11.0f, 26.0f, 21.0f, 26.0f, 2.5f);
    return img;
}

void AppTrayIcon::updateVisualState(bool bypassed, bool muted)
{
    juce::Colour c = juce::Colour(0xff38d39f); // активен
    if (muted)
        c = juce::Colour(0xffe05353);          // mute
    else if (bypassed)
        c = juce::Colour(0xfff0a500);          // bypass

    const auto icon = createMicIcon(c);
    setIconImage(icon, icon);
}

void AppTrayIcon::mouseDoubleClick(const juce::MouseEvent&)
{
    if (callbacks.onShowWindow)
        callbacks.onShowWindow();
}

void AppTrayIcon::mouseDown(const juce::MouseEvent& e)
{
    if (e.mods.isLeftButtonDown())
    {
        if (callbacks.onShowWindow)
            callbacks.onShowWindow();
        return;
    }

    juce::PopupMenu menu;
    menu.addItem(1, RU("Показать окно"));
    menu.addSeparator();
    menu.addItem(2, RU("Общий Bypass (Ctrl+Shift+B)"), true, callbacks.isBypassed && callbacks.isBypassed());
    menu.addItem(3, RU("Отключить микрофон (Mute)"), true, callbacks.isMuted && callbacks.isMuted());
    menu.addSeparator();
    menu.addItem(4, RU("Выход"));

    menu.showMenuAsync(juce::PopupMenu::Options(), [this](int id)
    {
        if (id == 1 && callbacks.onShowWindow)   callbacks.onShowWindow();
        if (id == 2 && callbacks.onToggleBypass) callbacks.onToggleBypass();
        if (id == 3 && callbacks.onToggleMute)   callbacks.onToggleMute();
        if (id == 4 && callbacks.onQuit)         callbacks.onQuit();
    });
}

} // namespace mvr
