// Updater checks without SteamVR.
//
//   update_probe.exe --offline        version comparison and release selection from sample answers
//   update_probe.exe --check          asks GitHub for the newest release and prints what it found
//   update_probe.exe --download <dir> downloads the v1.1.0 zip through the verified path, then once
//                                     more with a wrong SHA-256, which must be refused and leave nothing

#include "../src/updater.h"

#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.Collections.h>

#include <cstdarg>
#include <cstdio>
#include <string>

void Log(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    printf("\n");
    fflush(stdout);
}
std::wstring ExeDir() { return L"."; }
std::wstring IniPath() { return L".\\update_probe.ini"; }
std::string Utf8(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

namespace {

int g_failures = 0;
void Check(bool ok, const char* what) {
    printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) ++g_failures;
}

std::string Release(const char* tag, const char* asset, const char* url, const char* digest, bool prerelease = false) {
    std::string s = std::string("{\"tag_name\":\"") + tag + "\",\"prerelease\":" + (prerelease ? "true" : "false") +
                    ",\"draft\":false,\"html_url\":\"https://github.com/preseznik/EZSteamVRDesktop/releases/tag/" +
                    tag + "\",\"assets\":[{\"name\":\"SHA256SUMS.txt\",\"size\":99,\"digest\":null,"
                          "\"browser_download_url\":\"https://github.com/x\"}";
    if (asset)
        s += std::string(",{\"name\":\"") + asset + "\",\"size\":1234,\"digest\":" + (digest ? digest : "null") +
             ",\"browser_download_url\":\"" + url + "\"}";
    return s + "]}";
}

int Offline() {
    int c = 9;
    Check(CompareVersions(L"1.2.0", L"1.1.0", &c) && c > 0, "1.2.0 > 1.1.0");
    Check(CompareVersions(L"v1.10.0", L"1.9.9", &c) && c > 0, "1.10.0 > 1.9.9 (numbers, not text)");
    Check(CompareVersions(L"1.1.0", L"v1.1.0", &c) && c == 0, "v1.1.0 == 1.1.0");
    Check(CompareVersions(L"1.0.9", L"1.1.0", &c) && c < 0, "1.0.9 < 1.1.0");
    Check(!CompareVersions(L"1.2.0-beta.1", L"1.1.0", &c), "prerelease versions are not offered");
    Check(!CompareVersions(L"1.2", L"1.1.0", &c), "1.2 is not a version");

    const char* url = "https://github.com/preseznik/EZSteamVRDesktop/releases/download/v1.2.0/EZSteamVRDesktop-1.2.0-Setup.exe";
    const char* digest = "\"sha256:ABCDEF0123456789abcdef0123456789abcdef0123456789abcdef0123456789\"";
    ::Release r;
    std::wstring error;
    Check(ReadLatestRelease(Release("v1.2.0", "EZSteamVRDesktop-1.2.0-Setup.exe", url, digest), &r, &error) &&
              r.version == L"1.2.0" && r.setupSize == 1234 &&
              r.sha256 == L"abcdef0123456789abcdef0123456789abcdef0123456789abcdef0123456789" &&
              r.page == L"https://github.com/preseznik/EZSteamVRDesktop/releases/tag/v1.2.0",
          "release with an installer");
    Check(ReadLatestRelease(Release("v1.2.0", "EZSteamVRDesktop-1.2.0-Setup.exe", url, nullptr), &r, &error) &&
              r.setupUrl.empty(),
          "installer without a digest is not used");
    Check(ReadLatestRelease(Release("v1.2.0", "EZSteamVRDesktop-1.2.0-Setup.exe",
                                    "https://example.com/EZSteamVRDesktop-1.2.0-Setup.exe", digest),
                            &r, &error) &&
              r.setupUrl.empty(),
          "installer from another site is not used");
    Check(ReadLatestRelease(Release("v1.2.0", "EZSteamVRDesktop-1.1.0-Setup.exe", url, digest), &r, &error) &&
              r.setupUrl.empty(),
          "installer of another version is not used");
    Check(ReadLatestRelease(Release("v1.2.0", nullptr, nullptr, nullptr), &r, &error) && r.version == L"1.2.0" &&
              r.setupUrl.empty(),
          "release without an installer: version and page only");
    Check(!ReadLatestRelease(Release("v1.2.0", "EZSteamVRDesktop-1.2.0-Setup.exe", url, digest, true), &r, &error),
          "prerelease refused");
    Check(!ReadLatestRelease(Release("latest", nullptr, nullptr, nullptr), &r, &error), "tag without a version refused");
    Check(!ReadLatestRelease("<html>rate limited</html>", &r, &error), "not JSON refused");
    printf("%d failure(s)\n", g_failures);
    return g_failures;
}

int CheckNow() {
    std::string body;
    std::wstring error;
    ::Release r;
    if (!HttpGet(kReleasesApi, &body, &error, nullptr) || !ReadLatestRelease(body, &r, &error)) {
        printf("FAIL %s\n", Utf8(error).c_str());
        return 1;
    }
    int c = 0;
    CompareVersions(r.version, CurrentVersion(), &c);
    printf("newest %s (this build %s, %s)\npage %s\ninstaller %s\nsize %llu\nsha256 %s\n", Utf8(r.version).c_str(),
           Utf8(CurrentVersion()).c_str(), c > 0 ? "newer" : c == 0 ? "same" : "older", Utf8(r.page).c_str(),
           r.setupUrl.empty() ? "(none)" : Utf8(r.setupUrl).c_str(), static_cast<unsigned long long>(r.setupSize),
           Utf8(r.sha256).c_str());
    return 0;
}

int Download(const std::wstring& dir) {
    // The v1.1.0 zip stands in for an installer: same host, same redirects, same digest check.
    std::string body;
    std::wstring error;
    if (!HttpGet(L"https://api.github.com/repos/preseznik/EZSteamVRDesktop/releases/tags/v1.1.0", &body, &error,
                 nullptr)) {
        printf("FAIL %s\n", Utf8(error).c_str());
        return 1;
    }
    namespace json = winrt::Windows::Data::Json;
    auto o = json::JsonObject::Parse(winrt::to_hstring(body));
    std::wstring url, digest;
    uint64_t size = 0;
    for (const auto& v : o.GetNamedArray(L"assets")) {
        auto a = v.GetObject();
        if (a.GetNamedString(L"name") != L"EZSteamVRDesktop-v1.1.0-win64.zip") continue;
        url = a.GetNamedString(L"browser_download_url");
        digest = std::wstring(a.GetNamedString(L"digest")).substr(7);
        size = static_cast<uint64_t>(a.GetNamedNumber(L"size"));
    }
    Check(!url.empty(), "v1.1.0 zip found");
    const std::wstring path = dir + L"\\probe-download.zip";
    int last = -1;
    bool ok = DownloadVerified(url, path, size, digest, [&](int p) { last = p; }, &error, nullptr);
    Check(ok && last == 100 && GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES,
          ok ? "downloaded and matches GitHub's SHA-256" : Utf8(error).c_str());
    DeleteFileW(path.c_str());

    std::wstring wrong = digest;
    wrong[0] = wrong[0] == L'0' ? L'1' : L'0';
    ok = DownloadVerified(url, path, size, wrong, nullptr, &error, nullptr);
    printf("  refused with: %s\n", Utf8(error).c_str());
    Check(!ok && GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES &&
              GetFileAttributesW((path + L".part").c_str()) == INVALID_FILE_ATTRIBUTES,
          "a wrong SHA-256 is refused and leaves no file");
    printf("%d failure(s)\n", g_failures);
    return g_failures;
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
    winrt::init_apartment(winrt::apartment_type::multi_threaded);
    std::wstring mode = argc > 1 ? argv[1] : L"--offline";
    if (mode == L"--offline") return Offline();
    if (mode == L"--check") return CheckNow();
    if (mode == L"--download" && argc > 2) return Download(argv[2]);
    printf("usage: update_probe --offline | --check | --download <dir>\n");
    return 2;
}
