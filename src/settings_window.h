#pragma once

#include "common.h"
#include "shortcuts.h"

#include <functional>
#include <vector>

enum class UiCommand {
    Layout,           // distance, width, curvature or height changed
    Monitor,          // monitor choice changed
    Recenter,         // place the panel in front of the head
    TogglePanel,      // show or hide the panel
    Quit,             // stop EZ SteamVR Desktop View until next logon
    Update,           // the update button: check, or install the new version
};

// The settings window (always on top, so it shows on the panel while you adjust it) and the tray
// icon that opens it. Changes are written to the settings at once and saved when a slider is let go.
class SettingsWindow {
public:
    using Handler = std::function<void(UiCommand)>;

    bool Create(Settings* settings, Shortcuts* shortcuts, Handler handler);
    void Destroy();
    void SetMonitors(const std::vector<std::wstring>& names);
    void Open();
    bool HandleMessage(MSG* msg);  // keyboard navigation; true when the message was used
    // The version line: text may hold one <a href="https://github.com/...">link</a>.
    void SetUpdate(const std::wstring& text, const std::wstring& button, bool enabled);
    void Notify(const std::wstring& title, const std::wstring& text);  // a tray notification

private:
    static LRESULT CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT OnMessage(UINT msg, WPARAM wp, LPARAM lp);
    void Build();
    void SyncControls();
    void UpdateLabels();
    void AddTrayIcon();
    void ShowTrayMenu();
    void UpdateShortcutLabels();
    void StartCapture(int action);
    void OnCaptured(const Binding* b);
    void StopCapture();
    void ShortcutsChanged();
    void SetHint(const std::wstring& text);
    int Scale(int v) const { return MulDiv(v, dpi_, 96); }

    HWND hwnd_ = nullptr;
    HFONT font_ = nullptr;
    HICON trayIcon_ = nullptr;
    UINT dpi_ = 96;
    UINT taskbarCreated_ = 0;
    bool trayAdded_ = false;
    bool positioned_ = false;
    Settings* st_ = nullptr;
    Handler handler_;
    HWND labels_[4]{};
    HWND sliders_[4]{};
    HWND monitor_ = nullptr;
    HWND games_ = nullptr;
    HWND bindButtons_[kActionCount]{};
    HWND hint_ = nullptr;
    HWND updateText_ = nullptr;
    HWND updateButton_ = nullptr;
    Shortcuts* shortcuts_ = nullptr;
    int capturing_ = -1;  // the action whose shortcut is being picked
    std::vector<std::wstring> monitors_;
};
