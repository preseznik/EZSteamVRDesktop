#pragma once

#include "common.h"

#include <cstdint>
#include <functional>
#include <unordered_map>
#include <vector>

// Watches the shortcuts on every connected input device and runs their actions, whichever program
// has the focus. Keys are global hotkeys (RegisterHotKey, so they don't also reach the game); mouse
// buttons and HID game controllers are read with raw input; Xbox controllers with XInput. Devices
// that no shortcut uses are not listened to.
class Shortcuts {
public:
    using Fire = std::function<void(Action)>;
    // Called with the next key or button pressed on any device, or nullptr when Esc cancels.
    using Captured = std::function<void(const Binding*)>;

    bool Create(Fire fire);
    void Destroy();

    void Apply(const Binding (&bindings)[kActionCount]);
    bool Taken(int action) const { return taken_[action]; }  // the key is another program's hotkey

    // Listens on all devices for the next press instead of running actions, until EndCapture.
    void BeginCapture(Captured done);
    void EndCapture();
    bool Capturing() const { return static_cast<bool>(capture_); }

private:
    struct HidDevice {
        std::vector<uint8_t> preparsed;
        USHORT vid = 0, pid = 0;
        std::wstring name;
        bool xinput = false;                    // also read through XInput, so skipped here
        struct Hat { USHORT link; LONG min, max; };
        std::vector<Hat> hats;
        bool haveButtons = false, haveHats = false;  // first report seen (held buttons don't fire)
        std::vector<USHORT> buttons;
        std::vector<uint8_t> hatDirs;
    };
    struct PadState {
        bool connected = false;
        uint32_t buttons = 0;
        ULONGLONG retryAt = 0;
    };

    static LRESULT CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT OnMessage(UINT msg, WPARAM wp, LPARAM lp);
    void RegisterHotkeys();
    void UnregisterHotkeys();
    void UpdateListening();
    void OnRawInput(HRAWINPUT h);
    void OnHid(HANDLE device, const RAWHID& hid);
    HidDevice* Device(HANDLE h);
    void PollPads();
    bool Pressed(const Binding& b);  // true when a capture took it
    bool Uses(Binding::Kind kind) const;

    HWND hwnd_ = nullptr;
    Fire fire_;
    Captured capture_;
    Binding bindings_[kActionCount];
    bool taken_[kActionCount]{};
    bool hotkeys_[kActionCount]{};
    bool keyboard_ = false, mouse_ = false, hid_ = false, pads_ = false;  // listening now
    uint8_t modifierKeys_ = 0;  // Ctrl, Alt, Shift and Win keys held, while the keyboard is read
    std::unordered_map<HANDLE, HidDevice> devices_;
    PadState pad_[4];
    std::vector<uint64_t> buffer_;
};
