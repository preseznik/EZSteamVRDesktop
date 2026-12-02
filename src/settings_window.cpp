#include "settings_window.h"

#include <commctrl.h>
#include <shellapi.h>

#include <cwchar>

namespace {

constexpr wchar_t kClass[] = L"EZSteamVRDesktopSettings";
constexpr UINT kTrayMessage = WM_APP + 1;
constexpr int kIconId = 1;  // app.rc

enum : int {
    kIdFitCurve = 101,
    kIdRecenter,
    kIdReset,
    kIdClose,
    kIdMonitor,
    kIdGames,
    kIdShortcutDefaults,
    kIdUpdate,
    kIdBind = 110,                   // + action
    kIdClear = 120,                  // + action
    kIdMenuSettings = 201,
    kIdMenuRecenter,
    kIdMenuToggle,
    kIdMenuQuit,
};

struct SliderDef {
    const wchar_t* name;
    int lo, hi;           // slider positions, in hundredths
    const wchar_t* unit;  // printed after the value
    float Settings::*field;
};

const SliderDef kSliders[4] = {
    {L"Distance", 30, 500, L" m", &Settings::distance},
    {L"Width", 30, 600, L" m", &Settings::width},
    {L"Curvature", 0, 100, L"", &Settings::curvature},
    {L"Height", -150, 150, L" m", &Settings::height},
};

// Trackbars draw negative ranges wrongly, so positions run from 0 and are offset by `lo`.
int ToPos(const SliderDef& d, float v) {
    int hundredths = static_cast<int>(v * 100.0f + (v >= 0 ? 0.5f : -0.5f));
    if (hundredths < d.lo) hundredths = d.lo;
    if (hundredths > d.hi) hundredths = d.hi;
    return hundredths - d.lo;
}
float FromPos(const SliderDef& d, int pos) { return (pos + d.lo) / 100.0f; }

const wchar_t* const kActionNames[kActionCount] = {L"Open settings", L"Recenter", L"Show / hide panel"};
constexpr wchar_t kHintIdle[] = L"Click a shortcut, then press a key, mouse button or controller button.";
constexpr wchar_t kHintCapture[] =
    L"Press a key (with Ctrl, Alt, Shift or Win), a middle / back / forward mouse button, or a button on "
    L"any controller, wheel or button box. Esc cancels.";

// Long controller names are cut so the button text fits.
std::wstring ShortDescription(const Binding& b) {
    Binding shown = b;
    if (shown.device.size() > 22) shown.device = shown.device.substr(0, 21) + L"\u2026";
    return DescribeBinding(shown);
}

// Keys that type something need a modifier other than Shift, or the shortcut would eat the typing.
bool TypingKey(const Binding& b) {
    return b.kind == Binding::Key && !(b.mods & (MOD_CONTROL | MOD_ALT | MOD_WIN)) &&
           MapVirtualKeyW(b.code, MAPVK_VK_TO_CHAR) != 0;
}

}  // namespace

bool SettingsWindow::Create(Settings* settings, Shortcuts* shortcuts, Handler handler) {
    st_ = settings;
    shortcuts_ = shortcuts;
    handler_ = std::move(handler);

    INITCOMMONCONTROLSEX icc{sizeof icc, ICC_BAR_CLASSES | ICC_STANDARD_CLASSES | ICC_LINK_CLASS};
    InitCommonControlsEx(&icc);

    HINSTANCE inst = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc{sizeof wc};
    if (!GetClassInfoExW(inst, kClass, &wc)) {
        wc = {sizeof wc};
        wc.lpfnWndProc = Proc;
        wc.hInstance = inst;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        LoadIconMetric(inst, MAKEINTRESOURCEW(kIconId), LIM_LARGE, &wc.hIcon);
        LoadIconMetric(inst, MAKEINTRESOURCEW(kIconId), LIM_SMALL, &wc.hIconSm);
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
        wc.lpszClassName = kClass;
        if (!RegisterClassExW(&wc)) return false;
    }

    taskbarCreated_ = RegisterWindowMessageW(L"TaskbarCreated");
    hwnd_ = CreateWindowExW(WS_EX_TOPMOST, kClass, L"EZ SteamVR Desktop View", WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU,
                            CW_USEDEFAULT, CW_USEDEFAULT, 100, 100, nullptr, nullptr, inst, this);
    if (!hwnd_) return false;
    dpi_ = GetDpiForWindow(hwnd_);
    Build();
    AddTrayIcon();
    return true;
}

void SettingsWindow::Destroy() {
    StopCapture();
    if (trayAdded_) {
        NOTIFYICONDATAW nid{sizeof nid};
        nid.hWnd = hwnd_;
        nid.uID = 1;
        Shell_NotifyIconW(NIM_DELETE, &nid);
        trayAdded_ = false;
    }
    if (hwnd_) DestroyWindow(hwnd_);
    hwnd_ = nullptr;
    if (font_) DeleteObject(font_);
    font_ = nullptr;
    if (trayIcon_) DestroyIcon(trayIcon_);
    trayIcon_ = nullptr;
}

void SettingsWindow::Build() {
    NONCLIENTMETRICSW ncm{sizeof ncm};
    SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof ncm, &ncm, 0, dpi_);
    font_ = CreateFontIndirectW(&ncm.lfMessageFont);

    HINSTANCE inst = GetModuleHandleW(nullptr);
    auto make = [&](const wchar_t* cls, const wchar_t* text, DWORD style, int x, int y, int w, int h, int id) {
        HWND c = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style, Scale(x), Scale(y), Scale(w), Scale(h),
                                 hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), inst, nullptr);
        SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
        return c;
    };

    const int m = 12, w = 380;
    int y = 10;
    for (int i = 0; i < 4; ++i) {
        labels_[i] = make(L"STATIC", L"", 0, m, y, w, 20, 0);
        y += 20;
        sliders_[i] = make(TRACKBAR_CLASSW, L"", WS_TABSTOP | TBS_HORZ | TBS_NOTICKS, m - 6, y, w + 12, 30, 0);
        SendMessageW(sliders_[i], TBM_SETRANGEMIN, FALSE, 0);
        SendMessageW(sliders_[i], TBM_SETRANGEMAX, FALSE, kSliders[i].hi - kSliders[i].lo);
        SendMessageW(sliders_[i], TBM_SETLINESIZE, 0, 1);
        SendMessageW(sliders_[i], TBM_SETPAGESIZE, 0, 10);
        y += 36;
    }
    const int half = (w - 8) / 2;
    make(L"BUTTON", L"Curve around me", WS_TABSTOP | BS_PUSHBUTTON, m, y, half, 28, kIdFitCurve);
    make(L"BUTTON", L"Recenter", WS_TABSTOP | BS_PUSHBUTTON, m + half + 8, y, half, 28, kIdRecenter);
    y += 40;
    make(L"STATIC", L"Monitor", SS_CENTERIMAGE, m, y, 70, 26, 0);
    monitor_ = make(WC_COMBOBOXW, L"", WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST, m + 74, y, w - 74, 200, kIdMonitor);
    y += 36;
    games_ = make(L"BUTTON", L"Keep showing while a VR game runs", WS_TABSTOP | BS_AUTOCHECKBOX, m, y, w, 24, kIdGames);
    y += 36;
    make(L"STATIC", L"Shortcuts", SS_CENTERIMAGE, m, y, 200, 26, 0);
    make(L"BUTTON", L"Default shortcuts", WS_TABSTOP | BS_PUSHBUTTON, m + w - 130, y, 130, 26, kIdShortcutDefaults);
    y += 32;
    const int labelW = 110, clearW = 56;
    for (int i = 0; i < kActionCount; ++i) {
        make(L"STATIC", kActionNames[i], SS_CENTERIMAGE, m, y, labelW, 28, 0);
        bindButtons_[i] = make(L"BUTTON", L"", WS_TABSTOP | BS_PUSHBUTTON, m + labelW, y, w - labelW - clearW - 6, 28,
                               kIdBind + i);
        make(L"BUTTON", L"Clear", WS_TABSTOP | BS_PUSHBUTTON, m + w - clearW, y, clearW, 28, kIdClear + i);
        y += 32;
    }
    hint_ = make(L"STATIC", kHintIdle, 0, m, y + 2, w, 34, 0);
    y += 44;
    updateText_ = make(WC_LINK, L"", 0, m, y + 6, w - 150, 20, 0);
    updateButton_ = make(L"BUTTON", L"Check for updates", WS_TABSTOP | BS_PUSHBUTTON, m + w - 142, y, 142, 28, kIdUpdate);
    y += 40;
    make(L"BUTTON", L"Reset to defaults", WS_TABSTOP | BS_PUSHBUTTON, m, y, half, 28, kIdReset);
    make(L"BUTTON", L"Close", WS_TABSTOP | BS_PUSHBUTTON, m + half + 8, y, half, 28, kIdClose);
    y += 28 + m;

    RECT rc{0, 0, Scale(w + 2 * m), Scale(y)};
    AdjustWindowRectExForDpi(&rc, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU, FALSE, WS_EX_TOPMOST, dpi_);
    SetWindowPos(hwnd_, nullptr, 0, 0, rc.right - rc.left, rc.bottom - rc.top, SWP_NOMOVE | SWP_NOZORDER);
    SetMonitors({});
}

void SettingsWindow::SetMonitors(const std::vector<std::wstring>& names) {
    monitors_ = names;
    if (!monitor_) return;
    SendMessageW(monitor_, CB_RESETCONTENT, 0, 0);
    SendMessageW(monitor_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Primary monitor"));
    for (const auto& n : monitors_) SendMessageW(monitor_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(n.c_str()));
    SyncControls();
}

void SettingsWindow::SyncControls() {
    if (!hwnd_ || !st_) return;
    for (int i = 0; i < 4; ++i)
        SendMessageW(sliders_[i], TBM_SETPOS, TRUE, ToPos(kSliders[i], st_->*kSliders[i].field));
    int sel = st_->monitor + 1;
    if (sel < 0 || sel > static_cast<int>(monitors_.size())) sel = 0;
    SendMessageW(monitor_, CB_SETCURSEL, sel, 0);
    SendMessageW(games_, BM_SETCHECK, st_->showDuringGames ? BST_CHECKED : BST_UNCHECKED, 0);
    UpdateLabels();
    UpdateShortcutLabels();
}

void SettingsWindow::UpdateShortcutLabels() {
    for (int i = 0; i < kActionCount; ++i) {
        std::wstring text = i == capturing_ ? L"Press a key or button..." : ShortDescription(st_->shortcuts[i]);
        if (i != capturing_ && shortcuts_ && shortcuts_->Taken(i)) text += L" (in use)";
        SetWindowTextW(bindButtons_[i], text.c_str());
    }
}

void SettingsWindow::SetHint(const std::wstring& text) { SetWindowTextW(hint_, text.c_str()); }

void SettingsWindow::SetUpdate(const std::wstring& text, const std::wstring& button, bool enabled) {
    if (!hwnd_) return;
    SetWindowTextW(updateText_, text.c_str());
    SetWindowTextW(updateButton_, button.c_str());
    EnableWindow(updateButton_, enabled);
}

void SettingsWindow::Notify(const std::wstring& title, const std::wstring& text) {
    if (!trayAdded_) return;
    NOTIFYICONDATAW nid{sizeof nid};
    nid.hWnd = hwnd_;
    nid.uID = 1;
    nid.uFlags = NIF_INFO;
    nid.dwInfoFlags = NIIF_USER | NIIF_LARGE_ICON;
    nid.hBalloonIcon = trayIcon_;
    wcsncpy_s(nid.szInfoTitle, title.c_str(), _TRUNCATE);
    wcsncpy_s(nid.szInfo, text.c_str(), _TRUNCATE);
    Shell_NotifyIconW(NIM_MODIFY, &nid);
}

void SettingsWindow::StartCapture(int action) {
    if (!shortcuts_) return;
    bool same = action == capturing_;
    StopCapture();
    if (same) {  // a second click on the same shortcut cancels
        SetHint(kHintIdle);
        return;
    }
    capturing_ = action;
    shortcuts_->BeginCapture([this](const Binding* b) { OnCaptured(b); });
    UpdateShortcutLabels();
    SetHint(kHintCapture);
}

void SettingsWindow::StopCapture() {
    if (capturing_ < 0) return;
    capturing_ = -1;
    if (shortcuts_) shortcuts_->EndCapture();
    if (hwnd_) UpdateShortcutLabels();
}

void SettingsWindow::OnCaptured(const Binding* b) {
    const int action = capturing_;
    if (action < 0) return;
    if (!b) {
        StopCapture();
        SetHint(kHintIdle);
        return;
    }
    if (TypingKey(*b)) {  // keep listening
        SetHint(DescribeBinding(*b) + L" would stop that key typing: hold Ctrl, Alt or Win with it. Esc cancels.");
        return;
    }
    std::wstring note;
    for (int j = 0; j < kActionCount; ++j) {
        if (j == action || !(st_->shortcuts[j] == *b)) continue;
        st_->shortcuts[j] = Binding{};
        note = std::wstring(L" Removed it from ") + kActionNames[j] + L".";
    }
    st_->shortcuts[action] = *b;
    capturing_ = -1;
    shortcuts_->Apply(st_->shortcuts);
    shortcuts_->EndCapture();
    ShortcutsChanged();
    if (shortcuts_->Taken(action))
        SetHint(DescribeBinding(*b) + L" is already a shortcut of another program. Pick another.");
    else
        SetHint(std::wstring(kActionNames[action]) + L": " + DescribeBinding(*b) + L"." + note);
}

void SettingsWindow::ShortcutsChanged() {
    SaveSettings(*st_);
    UpdateShortcutLabels();
}

void SettingsWindow::UpdateLabels() {
    for (int i = 0; i < 4; ++i) {
        wchar_t text[64];
        float v = st_->*kSliders[i].field;
        swprintf_s(text, i == 3 ? L"%s: %+.2f%s" : L"%s: %.2f%s", kSliders[i].name, v, kSliders[i].unit);
        SetWindowTextW(labels_[i], text);
    }
}

void SettingsWindow::Open() {
    if (!hwnd_) return;
    SyncControls();
    if (!positioned_) {  // centre on the primary monitor the first time
        RECT wa{}, wr{};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
        GetWindowRect(hwnd_, &wr);
        int ww = wr.right - wr.left, wh = wr.bottom - wr.top;
        SetWindowPos(hwnd_, nullptr, wa.left + (wa.right - wa.left - ww) / 2, wa.top + (wa.bottom - wa.top - wh) / 2, 0,
                     0, SWP_NOSIZE | SWP_NOZORDER);
        positioned_ = true;
    }
    ShowWindow(hwnd_, SW_SHOWNORMAL);
    SetForegroundWindow(hwnd_);
}

bool SettingsWindow::HandleMessage(MSG* msg) {
    if (!hwnd_ || !IsWindowVisible(hwnd_)) return false;
    // While a shortcut is picked, keys go only to the capture, not to the buttons (Space, Enter, Alt).
    if (capturing_ >= 0 && msg->message >= WM_KEYFIRST && msg->message <= WM_KEYLAST) return true;
    return IsDialogMessageW(hwnd_, msg);
}

void SettingsWindow::AddTrayIcon() {
    NOTIFYICONDATAW nid{sizeof nid};
    nid.hWnd = hwnd_;
    nid.uID = 1;
    nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    nid.uCallbackMessage = kTrayMessage;
    if (!trayIcon_) LoadIconMetric(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(kIconId), LIM_SMALL, &trayIcon_);
    nid.hIcon = trayIcon_;
    wcscpy_s(nid.szTip, L"EZ SteamVR Desktop View");
    trayAdded_ = Shell_NotifyIconW(NIM_ADD, &nid) != FALSE;
}

void SettingsWindow::ShowTrayMenu() {
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, kIdMenuSettings, L"Settings...");
    AppendMenuW(menu, MF_STRING, kIdMenuRecenter, L"Recenter panel");
    AppendMenuW(menu, MF_STRING, kIdMenuToggle, L"Show / hide panel");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kIdMenuQuit, L"Quit until next logon");
    SetMenuDefaultItem(menu, kIdMenuSettings, FALSE);
    POINT pt;
    GetCursorPos(&pt);
    SetForegroundWindow(hwnd_);  // so the menu closes when clicking elsewhere
    TrackPopupMenu(menu, TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd_, nullptr);
    PostMessageW(hwnd_, WM_NULL, 0, 0);
    DestroyMenu(menu);
}

LRESULT CALLBACK SettingsWindow::Proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE) {
        auto* self = static_cast<SettingsWindow*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    }
    auto* self = reinterpret_cast<SettingsWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (self && self->hwnd_) return self->OnMessage(msg, wp, lp);
    return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT SettingsWindow::OnMessage(UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == taskbarCreated_ && taskbarCreated_) {  // Explorer restarted: the tray icon is gone
        AddTrayIcon();
        return 0;
    }
    switch (msg) {
    case WM_HSCROLL:
        for (int i = 0; i < 4; ++i) {
            if (reinterpret_cast<HWND>(lp) != sliders_[i]) continue;
            int pos = static_cast<int>(SendMessageW(sliders_[i], TBM_GETPOS, 0, 0));
            st_->*kSliders[i].field = FromPos(kSliders[i], pos);
            UpdateLabels();
            handler_(UiCommand::Layout);
            if (LOWORD(wp) == TB_ENDTRACK) SaveSettings(*st_);
        }
        return 0;

    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case kIdFitCurve: {
            // A cylinder centred on the head: curvature = width / (2 * pi * radius).
            float c = st_->width / (2.0f * 3.14159265f * st_->distance);
            st_->curvature = c > 1.0f ? 1.0f : c;
            SyncControls();
            handler_(UiCommand::Layout);
            SaveSettings(*st_);
            return 0;
        }
        case kIdRecenter:
        case kIdMenuRecenter:
            handler_(UiCommand::Recenter);
            return 0;
        case kIdReset: {
            int monitor = st_->monitor;
            *st_ = Settings{};
            st_->monitor = monitor;
            SyncControls();
            handler_(UiCommand::Layout);
            SaveSettings(*st_);
            return 0;
        }
        case kIdClose:
        case IDCANCEL:
            StopCapture();
            ShowWindow(hwnd_, SW_HIDE);
            return 0;
        case kIdShortcutDefaults: {
            if (!shortcuts_) return 0;
            StopCapture();
            const Settings defaults;
            for (int i = 0; i < kActionCount; ++i) st_->shortcuts[i] = defaults.shortcuts[i];
            shortcuts_->Apply(st_->shortcuts);
            ShortcutsChanged();
            SetHint(L"Shortcuts set back to Ctrl+Alt+Shift+S, R and D.");
            return 0;
        }
        case kIdMonitor:
            if (HIWORD(wp) == CBN_SELCHANGE) {
                st_->monitor = static_cast<int>(SendMessageW(monitor_, CB_GETCURSEL, 0, 0)) - 1;
                SaveSettings(*st_);
                handler_(UiCommand::Monitor);
            }
            return 0;
        case kIdGames:
            st_->showDuringGames = SendMessageW(games_, BM_GETCHECK, 0, 0) == BST_CHECKED;
            SaveSettings(*st_);
            return 0;
        case kIdMenuSettings:
            Open();
            return 0;
        case kIdUpdate:
            handler_(UiCommand::Update);
            return 0;
        case kIdMenuToggle:
            handler_(UiCommand::TogglePanel);
            return 0;
        case kIdMenuQuit:
            handler_(UiCommand::Quit);
            return 0;
        }
        if (LOWORD(wp) >= kIdBind && LOWORD(wp) < kIdBind + kActionCount && shortcuts_) {
            StartCapture(LOWORD(wp) - kIdBind);
            return 0;
        }
        if (LOWORD(wp) >= kIdClear && LOWORD(wp) < kIdClear + kActionCount && shortcuts_) {
            StopCapture();
            int i = LOWORD(wp) - kIdClear;
            st_->shortcuts[i] = Binding{};
            shortcuts_->Apply(st_->shortcuts);
            ShortcutsChanged();
            SetHint(std::wstring(kActionNames[i]) + L" has no shortcut now.");
            return 0;
        }
        break;

    case WM_ACTIVATE:
        if (LOWORD(wp) == WA_INACTIVE && capturing_ >= 0) {  // don't pick up keys typed in other programs
            StopCapture();
            SetHint(kHintIdle);
        }
        break;

    case WM_NOTIFY: {
        auto* nm = reinterpret_cast<NMHDR*>(lp);
        if (nm->hwndFrom == updateText_ && (nm->code == NM_CLICK || nm->code == NM_RETURN)) {
            const wchar_t* url = reinterpret_cast<NMLINK*>(lp)->item.szUrl;
            if (wcsncmp(url, L"https://github.com/preseznik/EZSteamVRDesktop/", 46) == 0)
                ShellExecuteW(hwnd_, L"open", url, nullptr, nullptr, SW_SHOWNORMAL);
            return 0;
        }
        break;
    }

    case kTrayMessage:
        if (lp == NIN_BALLOONUSERCLICK) Open();
        else if (lp == WM_LBUTTONUP || lp == WM_LBUTTONDBLCLK) Open();
        else if (lp == WM_RBUTTONUP || lp == WM_CONTEXTMENU) ShowTrayMenu();
        return 0;

    case WM_CLOSE:
        StopCapture();
        ShowWindow(hwnd_, SW_HIDE);
        return 0;
    }
    return DefWindowProcW(hwnd_, msg, wp, lp);
}
