#pragma once

#include <windows.h>

#include <string>

// What a shortcut does.
enum class Action { OpenSettings, Recenter, TogglePanel };
constexpr int kActionCount = 3;

// One shortcut: a key or mouse button with modifiers, an Xbox (XInput) controller button, or a
// button or hat direction on any other game controller (wheel, button box, joystick, gamepad).
struct Binding {
    enum Kind { None, Key, Mouse, Pad, Hid };
    Kind kind = None;
    UINT mods = 0;            // Key, Mouse: MOD_CONTROL | MOD_ALT | MOD_SHIFT | MOD_WIN
    UINT code = 0;            // Key: virtual key; Mouse: 3 middle, 4 back, 5 forward; Pad: XInput button bit
                              // (0x10000 LT, 0x20000 RT); Hid: button number, or kHat | hat << 4 | direction
    USHORT vid = 0, pid = 0;  // Hid: the controller model
    std::wstring device;      // Hid: the controller's name, for display

    static constexpr UINT kHat = 0x10000;

    bool operator==(const Binding& o) const {
        return kind == o.kind && mods == o.mods && code == o.code && vid == o.vid && pid == o.pid;
    }
};

inline Binding KeyBinding(UINT mods, UINT vk) {
    Binding b;
    b.kind = Binding::Key;
    b.mods = mods;
    b.code = vk;
    return b;
}

std::wstring BindingToString(const Binding& b);                 // the settings file form
bool BindingFromString(const std::wstring& s, Binding* out);    // false when unreadable
std::wstring DescribeBinding(const Binding& b);                 // for people, e.g. "Ctrl+Alt+Shift+S"

// Panel layout and behaviour, stored in EZSteamVRDesktop.ini next to the exe.
struct Settings {
    int monitor = -1;         // -1: primary monitor; 0..n: n-th monitor on the headset's GPU
    float distance = 1.2f;    // metres in front of the head
    float width = 1.8f;       // metres
    float curvature = 0.15f;  // 0 flat .. 1 full cylinder
    float height = 0.0f;      // metres above (+) or below (-) eye height
    bool showDuringGames = false;
    bool checkUpdates = true;  // look for a new release on GitHub when SteamVR starts, at most every 6 hours
    Binding shortcuts[kActionCount] = {
        KeyBinding(MOD_CONTROL | MOD_ALT | MOD_SHIFT, 'S'),
        KeyBinding(MOD_CONTROL | MOD_ALT | MOD_SHIFT, 'R'),
        KeyBinding(MOD_CONTROL | MOD_ALT | MOD_SHIFT, 'D'),
    };
};

void Log(const char* fmt, ...);
std::wstring ExeDir();
std::string Utf8(const std::wstring& w);

std::wstring IniPath();
Settings LoadSettings();
void SaveSettings(const Settings& st);
