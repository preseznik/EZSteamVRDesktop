#include "settings_window.h"

#include <commctrl.h>
#include <shellapi.h>

#include <cwchar>

namespace {

constexpr wchar_t kClass[] = L"EZSteamVRDesktopViewSettings";
constexpr UINT kTrayMessage = WM_APP + 1;
constexpr int kIconId = 1;  // app.rc

enum : int {
    kIdFitCurve = 101,
    kIdRecenter,
    kIdReset,
    kIdClose,
    kIdMonitor,
    kIdGames,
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

}  // namespace

bool SettingsWindow::Create(Settings* settings, Handler handler) {
    st_ = settings;
    handler_ = std::move(handler);

    INITCOMMONCONTROLSEX icc{sizeof icc, ICC_BAR_CLASSES | ICC_STANDARD_CLASSES};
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

    const int m = 12, w = 330;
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
    return hwnd_ && IsWindowVisible(hwnd_) && IsDialogMessageW(hwnd_, msg);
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
            ShowWindow(hwnd_, SW_HIDE);
            return 0;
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
        case kIdMenuToggle:
            handler_(UiCommand::TogglePanel);
            return 0;
        case kIdMenuQuit:
            handler_(UiCommand::Quit);
            return 0;
        }
        break;

    case kTrayMessage:
        if (lp == WM_LBUTTONUP || lp == WM_LBUTTONDBLCLK) Open();
        else if (lp == WM_RBUTTONUP || lp == WM_CONTEXTMENU) ShowTrayMenu();
        return 0;

    case WM_CLOSE:
        ShowWindow(hwnd_, SW_HIDE);
        return 0;
    }
    return DefWindowProcW(hwnd_, msg, wp, lp);
}
