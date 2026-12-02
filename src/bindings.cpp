// Shortcut bindings: their settings-file form and their names for people.
//
// Settings file forms:
//   none                          no shortcut
//   key:CAS:53                    Ctrl+Alt+Shift + virtual key 0x53 (S); modifiers C A S W, or - for none
//   mouse:C:4                     Ctrl + mouse button 4 (3 middle, 4 back, 5 forward)
//   pad:A                         Xbox (XInput) controller button
//   hid:046D:C266:b5:G923         button 5 of controller 046D:C266, named G923
//   hid:046D:C266:h0up:G923       hat 0 pushed up (up, right, down, left)

#include "common.h"

#include <cwchar>
#include <cwctype>
#include <vector>

namespace {

struct PadButton {
    UINT bit;
    const wchar_t* id;    // settings file
    const wchar_t* name;  // for people
};

const PadButton kPadButtons[] = {
    {0x1000, L"A", L"A"},
    {0x2000, L"B", L"B"},
    {0x4000, L"X", L"X"},
    {0x8000, L"Y", L"Y"},
    {0x0100, L"LB", L"LB"},
    {0x0200, L"RB", L"RB"},
    {0x10000, L"LT", L"LT"},
    {0x20000, L"RT", L"RT"},
    {0x0020, L"Back", L"View"},
    {0x0010, L"Start", L"Menu"},
    {0x0040, L"LS", L"Left stick click"},
    {0x0080, L"RS", L"Right stick click"},
    {0x0001, L"Up", L"D-pad up"},
    {0x0002, L"Down", L"D-pad down"},
    {0x0004, L"Left", L"D-pad left"},
    {0x0008, L"Right", L"D-pad right"},
};

const wchar_t* const kHatDirections[4] = {L"up", L"right", L"down", L"left"};

std::wstring ModsToString(UINT mods) {
    std::wstring s;
    if (mods & MOD_CONTROL) s += L'C';
    if (mods & MOD_ALT) s += L'A';
    if (mods & MOD_SHIFT) s += L'S';
    if (mods & MOD_WIN) s += L'W';
    return s.empty() ? L"-" : s;
}

bool ModsFromString(const std::wstring& s, UINT* mods) {
    *mods = 0;
    if (s == L"-") return true;
    for (wchar_t c : s) {
        switch (towupper(c)) {
        case L'C': *mods |= MOD_CONTROL; break;
        case L'A': *mods |= MOD_ALT; break;
        case L'S': *mods |= MOD_SHIFT; break;
        case L'W': *mods |= MOD_WIN; break;
        default: return false;
        }
    }
    return !s.empty();
}

std::wstring ModsToText(UINT mods) {
    std::wstring s;
    if (mods & MOD_CONTROL) s += L"Ctrl+";
    if (mods & MOD_ALT) s += L"Alt+";
    if (mods & MOD_SHIFT) s += L"Shift+";
    if (mods & MOD_WIN) s += L"Win+";
    return s;
}

std::wstring KeyName(UINT vk) {
    switch (vk) {  // keys whose scan code GetKeyNameText names wrongly or not at all
    case VK_PAUSE: return L"Pause";
    case VK_NUMLOCK: return L"Num Lock";
    case VK_SNAPSHOT: return L"Print Screen";
    case VK_MEDIA_PLAY_PAUSE: return L"Play/Pause";
    case VK_MEDIA_NEXT_TRACK: return L"Next track";
    case VK_MEDIA_PREV_TRACK: return L"Previous track";
    case VK_MEDIA_STOP: return L"Stop";
    case VK_VOLUME_MUTE: return L"Mute";
    case VK_VOLUME_DOWN: return L"Volume down";
    case VK_VOLUME_UP: return L"Volume up";
    default: break;
    }
    if (vk >= VK_F1 && vk <= VK_F24) return L"F" + std::to_wstring(vk - VK_F1 + 1);
    UINT sc = MapVirtualKeyW(vk, MAPVK_VK_TO_VSC_EX);
    if (sc) {
        LONG lp = static_cast<LONG>((sc & 0xFF) << 16);
        bool extended = (sc & 0xFF00) == 0xE000;
        switch (vk) {  // MapVirtualKey leaves these unmarked, and they would be named as numpad keys
        case VK_INSERT: case VK_DELETE: case VK_HOME: case VK_END: case VK_PRIOR: case VK_NEXT:
        case VK_LEFT: case VK_RIGHT: case VK_UP: case VK_DOWN: case VK_DIVIDE: case VK_APPS:
            extended = true;
            break;
        default:
            break;
        }
        if (extended) lp |= 1 << 24;
        wchar_t name[64];
        if (GetKeyNameTextW(lp, name, 64) > 0) return name;
    }
    wchar_t buf[16];
    swprintf_s(buf, L"Key %02X", vk);
    return buf;
}

std::wstring HidControlId(UINT code) {
    if (code & Binding::kHat) return L"h" + std::to_wstring((code >> 4) & 0xFFF) + kHatDirections[code & 3];
    return L"b" + std::to_wstring(code);
}

std::wstring HidControlName(UINT code) {
    if (code & Binding::kHat) {
        UINT hat = (code >> 4) & 0xFFF;
        std::wstring s = hat ? L"Hat " + std::to_wstring(hat + 1) + L" " : L"Hat ";
        return s + kHatDirections[code & 3];
    }
    return L"Button " + std::to_wstring(code);
}

bool HidControlFromString(const std::wstring& s, UINT* code) {
    if (s.size() < 2) return false;
    if (s[0] == L'b') {
        wchar_t* end = nullptr;
        unsigned long n = wcstoul(s.c_str() + 1, &end, 10);
        if (*end || n == 0 || n >= Binding::kHat) return false;
        *code = static_cast<UINT>(n);
        return true;
    }
    if (s[0] == L'h') {
        wchar_t* end = nullptr;
        unsigned long hat = wcstoul(s.c_str() + 1, &end, 10);
        if (end == s.c_str() + 1 || hat > 0xFFF) return false;
        for (UINT d = 0; d < 4; ++d)
            if (_wcsicmp(end, kHatDirections[d]) == 0) {
                *code = Binding::kHat | static_cast<UINT>(hat) << 4 | d;
                return true;
            }
    }
    return false;
}

std::vector<std::wstring> Split(const std::wstring& s, size_t maxParts) {
    std::vector<std::wstring> parts;
    size_t start = 0;
    while (parts.size() + 1 < maxParts) {
        size_t colon = s.find(L':', start);
        if (colon == std::wstring::npos) break;
        parts.push_back(s.substr(start, colon - start));
        start = colon + 1;
    }
    parts.push_back(s.substr(start));
    return parts;
}

bool Hex(const std::wstring& s, UINT* v, UINT max) {
    if (s.empty()) return false;
    wchar_t* end = nullptr;
    unsigned long n = wcstoul(s.c_str(), &end, 16);
    if (*end || n > max) return false;
    *v = static_cast<UINT>(n);
    return true;
}

}  // namespace

std::wstring BindingToString(const Binding& b) {
    wchar_t buf[32];
    switch (b.kind) {
    case Binding::Key:
        swprintf_s(buf, L"%02X", b.code);
        return L"key:" + ModsToString(b.mods) + L":" + buf;
    case Binding::Mouse:
        return L"mouse:" + ModsToString(b.mods) + L":" + std::to_wstring(b.code);
    case Binding::Pad:
        for (const auto& p : kPadButtons)
            if (p.bit == b.code) return std::wstring(L"pad:") + p.id;
        return L"none";
    case Binding::Hid:
        swprintf_s(buf, L"hid:%04X:%04X:", b.vid, b.pid);
        return buf + HidControlId(b.code) + L":" + b.device;
    default:
        return L"none";
    }
}

bool BindingFromString(const std::wstring& s, Binding* out) {
    Binding b;
    if (s == L"none") {
        *out = b;
        return true;
    }
    auto parts = Split(s, 5);
    const std::wstring& type = parts[0];
    if (type == L"key" && parts.size() == 3) {
        b.kind = Binding::Key;
        if (!ModsFromString(parts[1], &b.mods) || !Hex(parts[2], &b.code, 0xFE) || b.code == 0) return false;
    } else if (type == L"mouse" && parts.size() == 3) {
        b.kind = Binding::Mouse;
        if (!ModsFromString(parts[1], &b.mods)) return false;
        if (parts[2] != L"3" && parts[2] != L"4" && parts[2] != L"5") return false;
        b.code = static_cast<UINT>(parts[2][0] - L'0');
    } else if (type == L"pad" && parts.size() == 2) {
        b.kind = Binding::Pad;
        for (const auto& p : kPadButtons)
            if (_wcsicmp(parts[1].c_str(), p.id) == 0) b.code = p.bit;
        if (!b.code) return false;
    } else if (type == L"hid" && parts.size() >= 4) {
        b.kind = Binding::Hid;
        UINT vid = 0, pid = 0;
        if (!Hex(parts[1], &vid, 0xFFFF) || !Hex(parts[2], &pid, 0xFFFF)) return false;
        if (!HidControlFromString(parts[3], &b.code)) return false;
        b.vid = static_cast<USHORT>(vid);
        b.pid = static_cast<USHORT>(pid);
        if (parts.size() == 5) b.device = parts[4];
    } else {
        return false;
    }
    *out = b;
    return true;
}

std::wstring DescribeBinding(const Binding& b) {
    switch (b.kind) {
    case Binding::Key:
        return ModsToText(b.mods) + KeyName(b.code);
    case Binding::Mouse:
        return ModsToText(b.mods) + (b.code == 3 ? L"Middle mouse button"
                                     : b.code == 4 ? L"Mouse back button"
                                                   : L"Mouse forward button");
    case Binding::Pad:
        for (const auto& p : kPadButtons)
            if (p.bit == b.code) return std::wstring(L"Xbox controller ") + p.name;
        return L"Xbox controller";
    case Binding::Hid: {
        std::wstring device = b.device;
        if (device.empty()) {
            wchar_t buf[32];
            swprintf_s(buf, L"Controller %04X:%04X", b.vid, b.pid);
            device = buf;
        }
        return device + L" " + HidControlName(b.code);
    }
    default:
        return L"Not set";
    }
}
