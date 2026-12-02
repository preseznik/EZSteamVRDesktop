#include "shortcuts.h"

#include <hidsdi.h>
#include <hidpi.h>
#include <xinput.h>

#include <algorithm>
#include <cwctype>

namespace {

constexpr wchar_t kClass[] = L"EZSteamVRDesktopInput";
constexpr UINT_PTR kPadTimer = 1;
constexpr UINT kPadPollMs = 15;
constexpr USHORT kGenericDesktop = 0x01;
constexpr USHORT kUsageMouse = 0x02, kUsageJoystick = 0x04, kUsageGamepad = 0x05, kUsageKeyboard = 0x06,
                 kUsageMultiAxis = 0x08, kUsageHat = 0x39;
constexpr USHORT kButtonPage = 0x09;


// Modifier keys held, one bit per key, as raw input reports them.
enum : uint8_t { kLCtrl = 1, kRCtrl = 2, kLAlt = 4, kRAlt = 8, kLShift = 16, kRShift = 32, kLWin = 64, kRWin = 128 };

uint8_t HeldModifierKeys() {
    auto down = [](int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; };
    uint8_t keys = 0;
    if (down(VK_LCONTROL)) keys |= kLCtrl;
    if (down(VK_RCONTROL)) keys |= kRCtrl;
    if (down(VK_LMENU)) keys |= kLAlt;
    if (down(VK_RMENU)) keys |= kRAlt;
    if (down(VK_LSHIFT)) keys |= kLShift;
    if (down(VK_RSHIFT)) keys |= kRShift;
    if (down(VK_LWIN)) keys |= kLWin;
    if (down(VK_RWIN)) keys |= kRWin;
    return keys;
}

UINT ModsOf(uint8_t keys) {
    UINT mods = 0;
    if (keys & (kLCtrl | kRCtrl)) mods |= MOD_CONTROL;
    if (keys & (kLAlt | kRAlt)) mods |= MOD_ALT;
    if (keys & (kLShift | kRShift)) mods |= MOD_SHIFT;
    if (keys & (kLWin | kRWin)) mods |= MOD_WIN;
    return mods;
}

// The modifier bit of a raw key, or 0 for other keys.
uint8_t ModifierKey(const RAWKEYBOARD& k) {
    const bool e0 = (k.Flags & RI_KEY_E0) != 0;
    switch (k.VKey) {
    case VK_CONTROL: case VK_LCONTROL: case VK_RCONTROL: return e0 ? kRCtrl : kLCtrl;
    case VK_MENU: case VK_LMENU: case VK_RMENU: return e0 ? kRAlt : kLAlt;
    case VK_SHIFT: case VK_LSHIFT: case VK_RSHIFT: return k.MakeCode == 0x36 ? kRShift : kLShift;
    case VK_LWIN: return kLWin;
    case VK_RWIN: return kRWin;
    default: return 0;
    }
}

// Hat switch value -> direction bits (1 up, 2 right, 4 down, 8 left); centred or unknown -> 0.
uint8_t HatDirections(LONG value, LONG min, LONG max) {
    static const uint8_t eight[8] = {1, 1 | 2, 2, 2 | 4, 4, 4 | 8, 8, 8 | 1};
    static const uint8_t four[4] = {1, 2, 4, 8};
    if (value < min || value > max) return 0;
    LONG i = value - min, range = max - min + 1;
    if (range == 8) return eight[i];
    if (range == 4) return four[i];
    return 0;
}

}  // namespace

bool Shortcuts::Create(Fire fire) {
    fire_ = std::move(fire);
    HINSTANCE inst = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc{sizeof wc};
    if (!GetClassInfoExW(inst, kClass, &wc)) {
        wc = {sizeof wc};
        wc.lpfnWndProc = Proc;
        wc.hInstance = inst;
        wc.lpszClassName = kClass;
        if (!RegisterClassExW(&wc)) return false;
    }
    hwnd_ = CreateWindowExW(0, kClass, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, inst, this);
    return hwnd_ != nullptr;
}

void Shortcuts::Destroy() {
    if (!hwnd_) return;
    capture_ = nullptr;
    for (auto& b : bindings_) b = Binding{};
    UnregisterHotkeys();
    UpdateListening();
    DestroyWindow(hwnd_);
    hwnd_ = nullptr;
}

void Shortcuts::Apply(const Binding (&bindings)[kActionCount]) {
    for (int i = 0; i < kActionCount; ++i) bindings_[i] = bindings[i];
    if (!capture_) RegisterHotkeys();
    UpdateListening();
}

void Shortcuts::BeginCapture(Captured done) {
    capture_ = std::move(done);
    UnregisterHotkeys();  // so the keys reach the capture instead of running the action
    UpdateListening();
}

void Shortcuts::EndCapture() {
    if (!capture_) return;
    capture_ = nullptr;
    RegisterHotkeys();
    UpdateListening();
}

bool Shortcuts::Uses(Binding::Kind kind) const {
    return std::any_of(std::begin(bindings_), std::end(bindings_), [&](const Binding& b) { return b.kind == kind; });
}

void Shortcuts::RegisterHotkeys() {
    UnregisterHotkeys();
    for (int i = 0; i < kActionCount; ++i) {
        taken_[i] = false;
        const Binding& b = bindings_[i];
        if (b.kind != Binding::Key) continue;
        hotkeys_[i] = RegisterHotKey(hwnd_, i + 1, b.mods | MOD_NOREPEAT, b.code) != FALSE;
        taken_[i] = !hotkeys_[i];
        if (taken_[i]) Log("Shortcut %s is taken by another program", Utf8(DescribeBinding(b)).c_str());
    }
}

void Shortcuts::UnregisterHotkeys() {
    for (int i = 0; i < kActionCount; ++i)
        if (hotkeys_[i]) UnregisterHotKey(hwnd_, i + 1);
    std::fill(std::begin(hotkeys_), std::end(hotkeys_), false);
}

// Raw input only for the devices a shortcut uses (or all of them while capturing), so mouse movement
// and controller reports don't wake the program for nothing.
void Shortcuts::UpdateListening() {
    const bool capturing = static_cast<bool>(capture_);
    // The keyboard too while a mouse shortcut has modifiers, to know them at the moment of the click.
    bool mouseMods = std::any_of(std::begin(bindings_), std::end(bindings_),
                                 [](const Binding& b) { return b.kind == Binding::Mouse && b.mods; });
    const bool wantKeyboard = capturing || mouseMods, wantMouse = capturing || Uses(Binding::Mouse),
               wantHid = capturing || Uses(Binding::Hid), wantPads = capturing || Uses(Binding::Pad);

    std::vector<RAWINPUTDEVICE> change;
    auto add = [&](bool want, bool have, USHORT usage, DWORD extra) {
        if (want == have) return;
        change.push_back({kGenericDesktop, usage, want ? RIDEV_INPUTSINK | extra : RIDEV_REMOVE,
                          want ? hwnd_ : nullptr});
    };
    add(wantKeyboard, keyboard_, kUsageKeyboard, 0);
    add(wantMouse, mouse_, kUsageMouse, 0);
    add(wantHid, hid_, kUsageJoystick, RIDEV_DEVNOTIFY);
    add(wantHid, hid_, kUsageGamepad, RIDEV_DEVNOTIFY);
    add(wantHid, hid_, kUsageMultiAxis, RIDEV_DEVNOTIFY);
    if (!change.empty()) {
        if (RegisterRawInputDevices(change.data(), static_cast<UINT>(change.size()), sizeof(RAWINPUTDEVICE))) {
            if (wantKeyboard && !keyboard_) modifierKeys_ = HeldModifierKeys();
            keyboard_ = wantKeyboard;
            mouse_ = wantMouse;
            hid_ = wantHid;
        } else {
            Log("RegisterRawInputDevices failed (%lu)", GetLastError());
        }
    }
    if (!hid_) devices_.clear();  // held buttons are learnt again from the first report

    if (wantPads != pads_) {
        if (wantPads) SetTimer(hwnd_, kPadTimer, kPadPollMs, nullptr);
        else KillTimer(hwnd_, kPadTimer);
        pads_ = wantPads;
        for (auto& p : pad_) p = PadState{};
    }
}

LRESULT CALLBACK Shortcuts::Proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE) {
        auto* self = static_cast<Shortcuts*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    auto* self = reinterpret_cast<Shortcuts*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (self && self->hwnd_ == hwnd) return self->OnMessage(msg, wp, lp);
    return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT Shortcuts::OnMessage(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_HOTKEY:
        if (wp >= 1 && wp <= kActionCount && !capture_) fire_(static_cast<Action>(wp - 1));
        return 0;
    case WM_INPUT:
        OnRawInput(reinterpret_cast<HRAWINPUT>(lp));
        break;  // DefWindowProc frees the input
    case WM_INPUT_DEVICE_CHANGE:
        if (wp == GIDC_REMOVAL) devices_.erase(reinterpret_cast<HANDLE>(lp));
        return 0;
    case WM_TIMER:
        if (wp == kPadTimer) PollPads();
        return 0;
    }
    return DefWindowProcW(hwnd_, msg, wp, lp);
}

void Shortcuts::OnRawInput(HRAWINPUT h) {
    UINT size = 0;
    if (GetRawInputData(h, RID_INPUT, nullptr, &size, sizeof(RAWINPUTHEADER)) != 0 || size == 0) return;
    buffer_.resize((size + 7) / 8);
    if (GetRawInputData(h, RID_INPUT, buffer_.data(), &size, sizeof(RAWINPUTHEADER)) == static_cast<UINT>(-1)) return;
    const auto* ri = reinterpret_cast<const RAWINPUT*>(buffer_.data());

    switch (ri->header.dwType) {
    case RIM_TYPEKEYBOARD: {
        const RAWKEYBOARD& k = ri->data.keyboard;
        const bool up = (k.Flags & RI_KEY_BREAK) != 0;
        if (uint8_t m = ModifierKey(k)) {  // wait for the key that goes with them
            modifierKeys_ = static_cast<uint8_t>(up ? modifierKeys_ & ~m : modifierKeys_ | m);
            return;
        }
        if (!capture_ || up) return;
        UINT vk = k.VKey;
        if (vk == 0 || vk >= 0xFF) return;
        UINT mods = ModsOf(modifierKeys_);
        if (vk == VK_ESCAPE && mods == 0) {
            auto done = capture_;
            done(nullptr);
            return;
        }
        Pressed(KeyBinding(mods, vk));
        return;
    }
    case RIM_TYPEMOUSE: {
        const USHORT f = ri->data.mouse.usButtonFlags;
        Binding b;
        b.kind = Binding::Mouse;
        b.mods = keyboard_ ? ModsOf(modifierKeys_) : 0;  // the keyboard is read whenever modifiers matter
        if (f & RI_MOUSE_MIDDLE_BUTTON_DOWN) b.code = 3;
        else if (f & RI_MOUSE_BUTTON_4_DOWN) b.code = 4;
        else if (f & RI_MOUSE_BUTTON_5_DOWN) b.code = 5;
        if (b.code) Pressed(b);
        return;
    }
    case RIM_TYPEHID:
        OnHid(ri->header.hDevice, ri->data.hid);
        return;
    }
}

Shortcuts::HidDevice* Shortcuts::Device(HANDLE h) {
    auto it = devices_.find(h);
    if (it != devices_.end()) return &it->second;

    HidDevice d;
    UINT size = 0;
    GetRawInputDeviceInfoW(h, RIDI_PREPARSEDDATA, nullptr, &size);
    d.preparsed.resize(size);
    if (!size || GetRawInputDeviceInfoW(h, RIDI_PREPARSEDDATA, d.preparsed.data(), &size) == static_cast<UINT>(-1))
        d.preparsed.clear();

    RID_DEVICE_INFO info{sizeof info};
    size = sizeof info;
    if (GetRawInputDeviceInfoW(h, RIDI_DEVICEINFO, &info, &size) != static_cast<UINT>(-1)) {
        d.vid = static_cast<USHORT>(info.hid.dwVendorId);
        d.pid = static_cast<USHORT>(info.hid.dwProductId);
    }

    size = 0;
    GetRawInputDeviceInfoW(h, RIDI_DEVICENAME, nullptr, &size);
    std::wstring path(size, L'\0');
    if (size && GetRawInputDeviceInfoW(h, RIDI_DEVICENAME, path.data(), &size) != static_cast<UINT>(-1)) {
        path.resize(wcslen(path.c_str()));
        std::wstring upper = path;
        for (auto& c : upper) c = static_cast<wchar_t>(towupper(c));
        d.xinput = upper.find(L"IG_") != std::wstring::npos;  // Xbox controllers: read through XInput
        HANDLE f = CreateFileW(path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (f != INVALID_HANDLE_VALUE) {
            wchar_t name[127]{};
            if (HidD_GetProductString(f, name, sizeof name)) d.name = name;
            CloseHandle(f);
        }
    }
    while (!d.name.empty() && iswspace(d.name.back())) d.name.pop_back();

    auto* ppd = reinterpret_cast<PHIDP_PREPARSED_DATA>(d.preparsed.data());
    HIDP_CAPS caps{};
    if (!d.preparsed.empty() && HidP_GetCaps(ppd, &caps) == HIDP_STATUS_SUCCESS && caps.NumberInputValueCaps) {
        std::vector<HIDP_VALUE_CAPS> values(caps.NumberInputValueCaps);
        USHORT n = caps.NumberInputValueCaps;
        if (HidP_GetValueCaps(HidP_Input, values.data(), &n, ppd) == HIDP_STATUS_SUCCESS) {
            for (USHORT i = 0; i < n; ++i) {
                const auto& v = values[i];
                bool hat = v.UsagePage == kGenericDesktop &&
                           (v.IsRange ? v.Range.UsageMin <= kUsageHat && kUsageHat <= v.Range.UsageMax
                                      : v.NotRange.Usage == kUsageHat);
                if (hat) d.hats.push_back({v.LinkCollection, v.LogicalMin, v.LogicalMax});
            }
        }
    }
    d.hatDirs.assign(d.hats.size(), 0);
    Log("Controller %04X:%04X \"%s\"%s: %zu hat(s)", d.vid, d.pid, Utf8(d.name).c_str(),
        d.xinput ? " (Xbox, read through XInput)" : "", d.hats.size());
    return &devices_.emplace(h, std::move(d)).first->second;
}

void Shortcuts::OnHid(HANDLE device, const RAWHID& hid) {
    if (!device) return;
    HidDevice* d = Device(device);
    if (d->xinput || d->preparsed.empty()) return;
    auto* ppd = reinterpret_cast<PHIDP_PREPARSED_DATA>(d->preparsed.data());

    // Every report updates the held state first; the presses run after, since a capture that ends
    // can stop listening and forget the device.
    std::vector<UINT> presses;
    for (DWORD r = 0; r < hid.dwCount; ++r) {
        auto* report = reinterpret_cast<PCHAR>(const_cast<BYTE*>(hid.bRawData)) + static_cast<size_t>(r) * hid.dwSizeHid;

        // Buttons. A report that doesn't carry them (another report id) leaves them as they were.
        ULONG count = HidP_MaxUsageListLength(HidP_Input, kButtonPage, ppd);
        std::vector<USAGE> now(count);
        if (count && HidP_GetUsages(HidP_Input, kButtonPage, 0, now.data(), &count, ppd, report, hid.dwSizeHid) ==
                         HIDP_STATUS_SUCCESS) {
            now.resize(count);
            std::sort(now.begin(), now.end());
            if (d->haveButtons)  // buttons held when the device is first seen are not presses
                for (USAGE u : now)
                    if (!std::binary_search(d->buttons.begin(), d->buttons.end(), u)) presses.push_back(u);
            d->buttons.assign(now.begin(), now.end());
            d->haveButtons = true;
        }

        // Hats: each pushed direction is a button of its own.
        bool hatsRead = false;
        for (size_t i = 0; i < d->hats.size(); ++i) {
            const auto& hat = d->hats[i];
            ULONG value = 0;
            if (HidP_GetUsageValue(HidP_Input, kGenericDesktop, hat.link, kUsageHat, &value, ppd, report,
                                   hid.dwSizeHid) != HIDP_STATUS_SUCCESS)
                continue;
            hatsRead = true;
            uint8_t dirs = HatDirections(static_cast<LONG>(value), hat.min, hat.max);
            uint8_t pushed = d->haveHats ? static_cast<uint8_t>(dirs & ~d->hatDirs[i]) : 0;
            d->hatDirs[i] = dirs;
            for (UINT dir = 0; dir < 4; ++dir)
                if (pushed & (1u << dir)) presses.push_back(Binding::kHat | static_cast<UINT>(i) << 4 | dir);
        }
        if (hatsRead) d->haveHats = true;
    }
    if (presses.empty()) return;

    Binding b;
    b.kind = Binding::Hid;
    b.vid = d->vid;
    b.pid = d->pid;
    b.device = d->name;
    for (UINT code : presses) {
        b.code = code;
        if (Pressed(b)) return;
    }
}

void Shortcuts::PollPads() {
    const ULONGLONG now = GetTickCount64();
    for (DWORD i = 0; i < 4; ++i) {
        PadState& p = pad_[i];
        if (!p.connected && now < p.retryAt) continue;  // asking an empty slot is slow
        XINPUT_STATE s{};
        if (XInputGetState(i, &s) != ERROR_SUCCESS) {
            p = PadState{};
            p.retryAt = now + 1000;
            continue;
        }
        uint32_t buttons = s.Gamepad.wButtons & 0xF3FFu;  // the named buttons
        if (s.Gamepad.bLeftTrigger > 128) buttons |= 0x10000;
        if (s.Gamepad.bRightTrigger > 128) buttons |= 0x20000;
        uint32_t pushed = p.connected ? buttons & ~p.buttons : 0;  // held when first seen: not a press
        p.connected = true;
        p.buttons = buttons;
        for (uint32_t bit = 1; bit && bit <= 0x20000; bit <<= 1) {
            if (!(pushed & bit)) continue;
            Binding b;
            b.kind = Binding::Pad;
            b.code = bit;
            if (Pressed(b)) return;
        }
    }
}

bool Shortcuts::Pressed(const Binding& b) {
    if (capture_) {
        auto done = capture_;  // the callback may end the capture
        done(&b);
        return true;
    }
    for (int i = 0; i < kActionCount; ++i)
        if (bindings_[i].kind != Binding::Key && bindings_[i] == b) fire_(static_cast<Action>(i));
    return false;
}
