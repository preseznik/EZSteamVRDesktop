#pragma once

#include <windows.h>

#include <string>

// Panel layout and behaviour, stored in EZSteamVRDesktopView.ini next to the exe.
struct Settings {
    int monitor = -1;         // -1: primary monitor; 0..n: n-th monitor on the headset's GPU
    float distance = 1.2f;    // metres in front of the head
    float width = 1.8f;       // metres
    float curvature = 0.15f;  // 0 flat .. 1 full cylinder
    float height = 0.0f;      // metres above (+) or below (-) eye height
    bool showDuringGames = false;
};

void Log(const char* fmt, ...);
std::wstring ExeDir();
std::string Utf8(const std::wstring& w);

Settings LoadSettings();
void SaveSettings(const Settings& st);
