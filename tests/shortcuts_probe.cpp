// Shortcut checks without SteamVR.
//
//   shortcuts_probe.exe --strings        settings-file round trip of sample bindings
//   shortcuts_probe.exe --devices        lists the connected game controllers
//   shortcuts_probe.exe --ui [seconds]   opens the settings window; prints shortcuts as they fire
//   shortcuts_probe.exe --auto <bmp>     picks shortcuts with injected input, fires them, saves the window
//
// --auto presses Ctrl+Alt+Shift+F23 and Ctrl+Alt+Shift + the mouse back button over its own window.

#include "../src/common.h"
#include "../src/settings_window.h"

#include <hidsdi.h>

#include <cstdarg>
#include <cstdio>
#include <vector>

void Log(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    printf("\n");
    fflush(stdout);
}

std::wstring ExeDir() { return L"."; }
std::wstring IniPath() { return L".\\shortcuts_probe.ini"; }

std::string Utf8(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

Settings g_saved;
int g_saves = 0;
void SaveSettings(const Settings& st) {
    g_saved = st;
    ++g_saves;
}
Settings LoadSettings() { return {}; }

namespace {

int g_failures = 0;
void Check(bool ok, const char* what) {
    printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) ++g_failures;
}

int Strings() {
    const wchar_t* samples[] = {
        L"none", L"key:CAS:53", L"key:-:7B", L"key:CW:2E", L"mouse:-:3", L"mouse:CA:5", L"pad:A", L"pad:RT",
        L"pad:Up", L"hid:046D:C266:b5:G923 Racing Wheel for PlayStation 4 and PC", L"hid:046D:C266:h0up:Wheel",
        L"hid:1234:ABCD:h1left:", L"hid:0EB7:0E04:b112:Fanatec: Podium",
    };
    for (const wchar_t* s : samples) {
        Binding b;
        bool ok = BindingFromString(s, &b);
        std::wstring back = ok ? BindingToString(b) : L"";
        printf("%-58s -> %-44s %s\n", Utf8(s).c_str(), Utf8(DescribeBinding(b)).c_str(), Utf8(back).c_str());
        Check(ok && back == s, "round trip");
    }
    const wchar_t* bad[] = {L"", L"key", L"key:CAS:", L"key:XQ:53", L"mouse:-:1", L"pad:Guide", L"hid:046D:C266:x5",
                            L"hid:046D:C266:b0", L"hid:046D:C266:h0north"};
    for (const wchar_t* s : bad) {
        Binding b;
        Check(!BindingFromString(s, &b), "rejects bad value");
    }
    return g_failures;
}

int Devices() {
    UINT count = 0;
    GetRawInputDeviceList(nullptr, &count, sizeof(RAWINPUTDEVICELIST));
    std::vector<RAWINPUTDEVICELIST> list(count);
    count = GetRawInputDeviceList(list.data(), &count, sizeof(RAWINPUTDEVICELIST));
    for (UINT i = 0; i < count && count != static_cast<UINT>(-1); ++i) {
        if (list[i].dwType != RIM_TYPEHID) continue;
        RID_DEVICE_INFO info{sizeof info};
        UINT size = sizeof info;
        GetRawInputDeviceInfoW(list[i].hDevice, RIDI_DEVICEINFO, &info, &size);
        if (info.hid.usUsagePage != 1 || (info.hid.usUsage != 4 && info.hid.usUsage != 5 && info.hid.usUsage != 8))
            continue;
        size = 0;
        GetRawInputDeviceInfoW(list[i].hDevice, RIDI_DEVICENAME, nullptr, &size);
        std::wstring path(size, L'\0');
        GetRawInputDeviceInfoW(list[i].hDevice, RIDI_DEVICENAME, path.data(), &size);
        path.resize(wcslen(path.c_str()));
        wchar_t name[127]{};
        HANDLE f = CreateFileW(path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (f != INVALID_HANDLE_VALUE) {
            HidD_GetProductString(f, name, sizeof name);
            CloseHandle(f);
        }
        printf("%04lX:%04lX usage %u  %s\n", info.hid.dwVendorId, info.hid.dwProductId, info.hid.usUsage,
               Utf8(name).c_str());
    }
    return 0;
}

SettingsWindow* g_ui = nullptr;

void Pump(DWORD ms) {
    ULONGLONG end = GetTickCount64() + ms;
    while (GetTickCount64() < end) {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (g_ui && g_ui->HandleMessage(&msg)) continue;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        MsgWaitForMultipleObjects(0, nullptr, FALSE, 10, QS_ALLINPUT);
    }
}

void SendKeys(std::vector<WORD> vks) {
    std::vector<INPUT> in;
    for (WORD vk : vks) {
        INPUT i{INPUT_KEYBOARD};
        i.ki.wVk = vk;
        in.push_back(i);
    }
    for (auto it = vks.rbegin(); it != vks.rend(); ++it) {
        INPUT i{INPUT_KEYBOARD};
        i.ki.wVk = *it;
        i.ki.dwFlags = KEYEVENTF_KEYUP;
        in.push_back(i);
    }
    SendInput(static_cast<UINT>(in.size()), in.data(), sizeof(INPUT));
}

void SendMouseBack(HWND over) {
    POINT old;
    GetCursorPos(&old);
    RECT r;
    GetWindowRect(over, &r);
    SetCursorPos(r.left + 30, r.bottom - 15);  // on the window's own empty edge
    std::vector<INPUT> in;
    for (int vk : {VK_CONTROL, VK_MENU, VK_SHIFT}) {
        INPUT i{INPUT_KEYBOARD};
        i.ki.wVk = static_cast<WORD>(vk);
        in.push_back(i);
    }
    INPUT down{INPUT_MOUSE};
    down.mi.dwFlags = MOUSEEVENTF_XDOWN;
    down.mi.mouseData = XBUTTON1;
    INPUT up = down;
    up.mi.dwFlags = MOUSEEVENTF_XUP;
    in.push_back(down);
    in.push_back(up);
    for (int vk : {VK_SHIFT, VK_MENU, VK_CONTROL}) {
        INPUT i{INPUT_KEYBOARD};
        i.ki.wVk = static_cast<WORD>(vk);
        i.ki.dwFlags = KEYEVENTF_KEYUP;
        in.push_back(i);
    }
    SendInput(static_cast<UINT>(in.size()), in.data(), sizeof(INPUT));
    Pump(150);
    SetCursorPos(old.x, old.y);
}

bool SaveWindow(HWND hwnd, const wchar_t* path) {
    RECT r;
    GetWindowRect(hwnd, &r);
    int w = r.right - r.left, h = r.bottom - r.top;
    HDC screen = GetDC(nullptr);
    HDC dc = CreateCompatibleDC(screen);
    BITMAPINFO bi{};
    bi.bmiHeader = {sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB};
    void* bits = nullptr;
    HBITMAP bmp = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    HGDIOBJ old = SelectObject(dc, bmp);
    PrintWindow(hwnd, dc, PW_RENDERFULLCONTENT);
    GdiFlush();
    auto* px = static_cast<uint32_t*>(bits);
    for (int i = 0; i < w * h; ++i) px[i] |= 0xFF000000u;  // GDI leaves alpha at 0
    SelectObject(dc, old);
    DeleteDC(dc);
    ReleaseDC(nullptr, screen);
    FILE* f = nullptr;
    bool ok = _wfopen_s(&f, path, L"wb") == 0;
    if (ok) {
        BITMAPFILEHEADER fh{0x4D42};
        DWORD bytes = static_cast<DWORD>(w * h * 4);
        fh.bfOffBits = sizeof fh + sizeof(BITMAPINFOHEADER);
        fh.bfSize = fh.bfOffBits + bytes;
        fwrite(&fh, sizeof fh, 1, f);
        fwrite(&bi.bmiHeader, sizeof(BITMAPINFOHEADER), 1, f);
        fwrite(bits, bytes, 1, f);
        fclose(f);
    }
    DeleteObject(bmp);
    return ok;
}

int Ui(int seconds, const wchar_t* bmp) {
    Settings st;
    int fired[kActionCount]{};
    SettingsWindow ui;
    Shortcuts shortcuts;
    shortcuts.Create([&](Action a) {
        ++fired[static_cast<int>(a)];
        printf("fired action %d\n", static_cast<int>(a));
        fflush(stdout);
    });
    shortcuts.Apply(st.shortcuts);
    ui.Create(&st, &shortcuts, [](UiCommand) {});
    ui.SetMonitors({L"Monitor 1", L"Monitor 2"});
    ui.SetUpdate(L"Version 1.2.0 is out. <a href=\"https://github.com/preseznik/EZSteamVRDesktop/releases\">What's new</a>",
                 L"Update to 1.2.0", true);
    ui.Open();
    g_ui = &ui;

    if (!bmp) {
        ULONGLONG end = GetTickCount64() + static_cast<ULONGLONG>(seconds) * 1000;
        while (GetTickCount64() < end && IsWindowVisible(FindWindowW(L"EZSteamVRDesktopSettings", nullptr))) {
            MSG msg;
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                if (ui.HandleMessage(&msg)) continue;
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            MsgWaitForMultipleObjects(0, nullptr, FALSE, 50, QS_ALLINPUT);
        }
        for (int i = 0; i < kActionCount; ++i)
            printf("%d: %s\n", i, Utf8(BindingToString(st.shortcuts[i])).c_str());
        shortcuts.Destroy();
        ui.Destroy();
        return 0;
    }

    HWND hwnd = FindWindowW(L"EZSteamVRDesktopSettings", nullptr);
    const bool foreground = GetForegroundWindow() == hwnd;
    printf("settings window is %sthe foreground window\n", foreground ? "" : "not ");
    Pump(300);

    // Recenter <- Ctrl+Alt+Shift+F23 (a typing key without a modifier is refused first)
    SendMessageW(GetDlgItem(hwnd, 111), BM_CLICK, 0, 0);
    Check(shortcuts.Capturing(), "clicking the Recenter shortcut starts listening");
    if (foreground) {  // Q and Esc would reach another program otherwise
        SendKeys({'Q'});
        Pump(200);
        Check(shortcuts.Capturing(), "Q alone is refused and listening goes on");
    } else {
        printf("SKIP Q alone (not in the foreground)\n");
    }
    SendKeys({VK_CONTROL, VK_MENU, VK_SHIFT, VK_F23});
    Pump(200);
    Check(!shortcuts.Capturing(), "a key ends listening");
    Check(st.shortcuts[1] == KeyBinding(MOD_CONTROL | MOD_ALT | MOD_SHIFT, VK_F23), "Recenter is Ctrl+Alt+Shift+F23");
    Check(g_saves > 0 && g_saved.shortcuts[1] == st.shortcuts[1], "saved");
    SendKeys({VK_CONTROL, VK_MENU, VK_SHIFT, VK_F23});
    Pump(200);
    Check(fired[1] == 1, "Ctrl+Alt+Shift+F23 recentres");

    // Show / hide <- Ctrl+Alt+Shift+mouse back
    SendMessageW(GetDlgItem(hwnd, 112), BM_CLICK, 0, 0);
    SendMouseBack(hwnd);
    Check(!shortcuts.Capturing() && st.shortcuts[2].kind == Binding::Mouse && st.shortcuts[2].code == 4 &&
              st.shortcuts[2].mods == (MOD_CONTROL | MOD_ALT | MOD_SHIFT),
          "Show / hide is Ctrl+Alt+Shift+mouse back");
    SendMouseBack(hwnd);
    Check(fired[2] == 1, "Ctrl+Alt+Shift+mouse back toggles");

    // Esc cancels; the same key on another action moves it
    if (foreground) {
        SendMessageW(GetDlgItem(hwnd, 110), BM_CLICK, 0, 0);
        SendKeys({VK_ESCAPE});
        Pump(200);
        Check(!shortcuts.Capturing() && st.shortcuts[0] == KeyBinding(MOD_CONTROL | MOD_ALT | MOD_SHIFT, 'S'),
              "Esc cancels and keeps Open settings");
    } else {
        printf("SKIP Esc (not in the foreground)\n");
    }
    SendMessageW(GetDlgItem(hwnd, 110), BM_CLICK, 0, 0);
    SendKeys({VK_CONTROL, VK_MENU, VK_SHIFT, VK_F23});
    Pump(200);
    Check(st.shortcuts[0].code == VK_F23 && st.shortcuts[1].kind == Binding::None, "a used key moves");
    SaveWindow(hwnd, bmp);

    SendMessageW(GetDlgItem(hwnd, 107), BM_CLICK, 0, 0);  // Default shortcuts
    Settings defaults;
    bool same = true;
    for (int i = 0; i < kActionCount; ++i) same = same && st.shortcuts[i] == defaults.shortcuts[i];
    Check(same, "Default shortcuts restores them");

    shortcuts.Destroy();
    ui.Destroy();
    printf("%d failure(s)\n", g_failures);
    return g_failures;
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    std::wstring mode = argc > 1 ? argv[1] : L"--strings";
    if (mode == L"--strings") return Strings();
    if (mode == L"--devices") return Devices();
    if (mode == L"--ui") return Ui(argc > 2 ? _wtoi(argv[2]) : 60, nullptr);
    if (mode == L"--auto" && argc > 2) return Ui(0, argv[2]);
    printf("usage: shortcuts_probe --strings | --devices | --ui [seconds] | --auto <bmp>\n");
    return 2;
}
