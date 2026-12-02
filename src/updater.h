#pragma once

#include "common.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

// Updates from the GitHub releases of preseznik/EZSteamVRDesktop, the way the F12020VR launcher does:
// the newest release (tag vX.Y.Z, prereleases ignored) is read without signing in, its installer
// EZSteamVRDesktop-X.Y.Z-Setup.exe is downloaded only when asked, checked against GitHub's SHA-256
// digest of the asset, and run silently. The installer stops this program, replaces it and starts
// the new version.

constexpr wchar_t kReleasesApi[] = L"https://api.github.com/repos/preseznik/EZSteamVRDesktop/releases/latest";
constexpr wchar_t kReleasesPage[] = L"https://github.com/preseznik/EZSteamVRDesktop/releases";
constexpr wchar_t kDownloadPrefix[] = L"https://github.com/preseznik/EZSteamVRDesktop/releases/download/";

struct Release {
    std::wstring version;    // "1.2.0"
    std::wstring page;       // the release page
    std::wstring setupName;  // empty when the release has no installer
    std::wstring setupUrl;
    uint64_t setupSize = 0;
    std::wstring sha256;  // GitHub's digest of the installer, lower-case hex
};

// Dotted versions with an optional leading v: <0, 0 or >0; false when either is not X.Y.Z.
bool CompareVersions(const std::wstring& a, const std::wstring& b, int* result);
std::wstring CurrentVersion();

// The response of the releases/latest API; false with a reason when there is nothing usable.
bool ReadLatestRelease(const std::string& json, Release* out, std::wstring* error);

// HTTPS GET into memory (API) or into a file checked against size and SHA-256 (installer).
bool HttpGet(const std::wstring& url, std::string* body, std::wstring* error, const std::atomic<bool>* cancel);
bool DownloadVerified(const std::wstring& url, const std::wstring& path, uint64_t size, const std::wstring& sha256,
                      const std::function<void(int)>& percent, std::wstring* error, const std::atomic<bool>* cancel);

// When updates were last looked for, kept in the settings file between sessions.
struct UpdateCache {
    long long lastCheck = 0;  // unix seconds
    std::wstring latest;      // newest version found
    std::wstring page;        // its release page
    std::wstring notified;    // newest version the tray already announced
};
UpdateCache LoadUpdateCache();
void SaveUpdateCache(const UpdateCache& c);

class Updater {
public:
    enum class State { Idle, Checking, UpToDate, Available, Downloading, Installing, Failed };
    struct Status {
        State state = State::Idle;
        Release latest;       // Available, Downloading, Installing
        int percent = 0;      // Downloading
        std::wstring error;   // Failed
        bool checked = false; // UpToDate or Available from GitHub just now (not from the saved state)
    };

    ~Updater();
    void Seed(const std::wstring& version, const std::wstring& page);  // a newer version found earlier
    void Check();    // looks for a newer release in the background
    void Install();  // downloads, checks and starts the installer in the background
    Status Get();
    unsigned Changes() const { return changes_; }  // goes up with every status change

private:
    void Run(std::function<void()> work);
    void Set(const Status& s);
    bool FetchLatest(Release* r);

    std::mutex mutex_;
    Status status_;
    std::atomic<unsigned> changes_{0};
    std::atomic<bool> busy_{false}, cancel_{false};
    std::thread worker_;
};
