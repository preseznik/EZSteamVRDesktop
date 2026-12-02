#include "updater.h"

#include "version.h"

#include <bcrypt.h>
#include <shellapi.h>
#include <winhttp.h>

#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.Collections.h>

#include <cstdio>
#include <ctime>
#include <cwchar>
#include <cwctype>
#include <vector>

namespace json = winrt::Windows::Data::Json;

namespace {

constexpr wchar_t kUserAgent[] = L"EZSteamVRDesktop/" EZ_VERSION_STRING;

bool ParseVersion(const std::wstring& text, int (&v)[3]) {
    const wchar_t* p = text.c_str();
    if (*p == L'v' || *p == L'V') ++p;
    for (int i = 0; i < 3; ++i) {
        if (!iswdigit(*p)) return false;
        wchar_t* end = nullptr;
        unsigned long n = wcstoul(p, &end, 10);
        if (n > 100000) return false;
        v[i] = static_cast<int>(n);
        p = end;
        if (i < 2) {
            if (*p != L'.') return false;
            ++p;
        }
    }
    return *p == 0;  // prerelease versions (1.2.0-beta.1) are never offered
}

std::wstring Str(const json::JsonObject& o, const wchar_t* key) {
    if (!o.HasKey(key)) return {};
    auto v = o.GetNamedValue(key);
    return v.ValueType() == json::JsonValueType::String ? std::wstring(v.GetString()) : std::wstring();
}

bool Bool(const json::JsonObject& o, const wchar_t* key) {
    if (!o.HasKey(key)) return false;
    auto v = o.GetNamedValue(key);
    return v.ValueType() == json::JsonValueType::Boolean && v.GetBoolean();
}

struct Internet {
    HINTERNET h = nullptr;
    ~Internet() {
        if (h) WinHttpCloseHandle(h);
    }
};

std::wstring LastError(const wchar_t* what) {
    wchar_t buf[96];
    swprintf_s(buf, L"%s failed (%lu)", what, GetLastError());
    return buf;
}

// GET over HTTPS (redirects followed), handing the body to `sink` as it arrives.
bool Request(const std::wstring& url, const wchar_t* accept, const std::function<bool(const char*, DWORD)>& sink,
             uint64_t* length, std::wstring* error, const std::atomic<bool>* cancel) {
    URL_COMPONENTS uc{sizeof uc};
    wchar_t host[256], path[2048], extra[1024];
    uc.lpszHostName = host;
    uc.dwHostNameLength = 256;
    uc.lpszUrlPath = path;
    uc.dwUrlPathLength = 2048;
    uc.lpszExtraInfo = extra;
    uc.dwExtraInfoLength = 1024;
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &uc) || uc.nScheme != INTERNET_SCHEME_HTTPS) {
        *error = L"Not an https address";
        return false;
    }
    Internet session, connection, request;
    session.h = WinHttpOpen(kUserAgent, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                            WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session.h) return *error = LastError(L"WinHttpOpen"), false;
    WinHttpSetTimeouts(session.h, 10000, 10000, 15000, 30000);
    connection.h = WinHttpConnect(session.h, host, uc.nPort, 0);
    if (!connection.h) return *error = LastError(L"Connecting to GitHub"), false;
    std::wstring object = std::wstring(path) + extra;
    request.h = WinHttpOpenRequest(connection.h, L"GET", object.c_str(), nullptr, WINHTTP_NO_REFERER,
                                   WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
    if (!request.h) return *error = LastError(L"WinHttpOpenRequest"), false;
    std::wstring headers = std::wstring(L"Accept: ") + accept + L"\r\nX-GitHub-Api-Version: 2022-11-28\r\n";
    if (!WinHttpSendRequest(request.h, headers.c_str(), static_cast<DWORD>(-1L), WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(request.h, nullptr))
        return *error = LastError(L"Reaching GitHub"), false;

    DWORD status = 0, size = sizeof status;
    WinHttpQueryHeaders(request.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                        &status, &size, WINHTTP_NO_HEADER_INDEX);
    if (status != 200) {
        wchar_t buf[64];
        swprintf_s(buf, status == 404 ? L"GitHub has no release yet (HTTP 404)" : L"GitHub answered HTTP %lu", status);
        *error = buf;
        return false;
    }
    if (length) {
        wchar_t buf[32]{};
        size = sizeof buf;
        *length = WinHttpQueryHeaders(request.h, WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX, buf, &size,
                                      WINHTTP_NO_HEADER_INDEX)
                      ? _wcstoui64(buf, nullptr, 10)
                      : 0;
    }

    std::vector<char> chunk(64 * 1024);
    for (;;) {
        if (cancel && *cancel) return *error = L"Cancelled", false;
        DWORD read = 0;
        if (!WinHttpReadData(request.h, chunk.data(), static_cast<DWORD>(chunk.size()), &read))
            return *error = LastError(L"Downloading"), false;
        if (read == 0) return true;
        if (!sink(chunk.data(), read)) return false;
    }
}

struct Sha256 {
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    Sha256() {
        if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0)
            BCryptCreateHash(alg, &hash, nullptr, 0, nullptr, 0, 0);
    }
    ~Sha256() {
        if (hash) BCryptDestroyHash(hash);
        if (alg) BCryptCloseAlgorithmProvider(alg, 0);
    }
    void Add(const char* data, DWORD n) {
        if (hash) BCryptHashData(hash, reinterpret_cast<PUCHAR>(const_cast<char*>(data)), n, 0);
    }
    std::wstring Hex() {
        UCHAR d[32];
        if (!hash || BCryptFinishHash(hash, d, sizeof d, 0) != 0) return {};
        wchar_t out[65];
        for (int i = 0; i < 32; ++i) swprintf_s(out + i * 2, 3, L"%02x", d[i]);
        return out;
    }
};

std::wstring UpdatesDir() {
    wchar_t local[MAX_PATH];
    if (!GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH)) return {};
    std::wstring dir = std::wstring(local) + L"\\EZSteamVRDesktop";
    CreateDirectoryW(dir.c_str(), nullptr);
    dir += L"\\updates";
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir;
}

}  // namespace

bool CompareVersions(const std::wstring& a, const std::wstring& b, int* result) {
    int x[3], y[3];
    if (!ParseVersion(a, x) || !ParseVersion(b, y)) return false;
    *result = 0;
    for (int i = 0; i < 3 && !*result; ++i) *result = x[i] < y[i] ? -1 : (x[i] > y[i] ? 1 : 0);
    return true;
}

std::wstring CurrentVersion() { return L"" EZ_VERSION_STRING; }

bool ReadLatestRelease(const std::string& text, Release* out, std::wstring* error) {
    try {
        json::JsonObject o{nullptr};
        if (!json::JsonObject::TryParse(winrt::to_hstring(text), o)) {
            *error = L"GitHub's answer could not be read";
            return false;
        }
        if (Bool(o, L"draft") || Bool(o, L"prerelease")) {
            *error = L"The newest release is not a final one";
            return false;
        }
        Release r;
        std::wstring tag = Str(o, L"tag_name");
        int unused = 0;
        if (tag.size() < 2 || tag[0] != L'v' || !CompareVersions(tag, tag, &unused)) {
            *error = L"The newest release has no version tag (" + tag + L")";
            return false;
        }
        r.version = tag.substr(1);
        r.page = Str(o, L"html_url");
        if (r.page.rfind(kReleasesPage, 0) != 0) r.page = kReleasesPage;

        const std::wstring wanted = L"EZSteamVRDesktop-" + r.version + L"-Setup.exe";
        if (o.HasKey(L"assets") && o.GetNamedValue(L"assets").ValueType() == json::JsonValueType::Array) {
            for (const auto& v : o.GetNamedArray(L"assets")) {
                if (v.ValueType() != json::JsonValueType::Object) continue;
                auto a = v.GetObject();
                if (Str(a, L"name") != wanted) continue;
                std::wstring url = Str(a, L"browser_download_url");
                std::wstring digest = Str(a, L"digest");
                double size = a.HasKey(L"size") && a.GetNamedValue(L"size").ValueType() == json::JsonValueType::Number
                                  ? a.GetNamedNumber(L"size")
                                  : 0.0;
                // Only this repository's own downloads, and only with GitHub's SHA-256 to check them against.
                if (url.rfind(kDownloadPrefix, 0) != 0 || digest.size() != 71 || digest.rfind(L"sha256:", 0) != 0 ||
                    size <= 0)
                    continue;
                std::wstring hex = digest.substr(7);
                bool ok = true;
                for (auto& c : hex) {
                    c = static_cast<wchar_t>(towlower(c));
                    ok = ok && iswxdigit(c);
                }
                if (!ok) continue;
                r.setupName = wanted;
                r.setupUrl = url;
                r.setupSize = static_cast<uint64_t>(size);
                r.sha256 = hex;
            }
        }
        *out = r;
        return true;
    } catch (...) {
        *error = L"GitHub's answer could not be read";
        return false;
    }
}

bool HttpGet(const std::wstring& url, std::string* body, std::wstring* error, const std::atomic<bool>* cancel) {
    body->clear();
    return Request(
        url, L"application/vnd.github+json",
        [&](const char* d, DWORD n) {
            if (body->size() + n > 4 * 1024 * 1024) {  // an API answer is a few kilobytes
                *error = L"GitHub's answer is too large";
                return false;
            }
            body->append(d, n);
            return true;
        },
        nullptr, error, cancel);
}

bool DownloadVerified(const std::wstring& url, const std::wstring& path, uint64_t size, const std::wstring& sha256,
                      const std::function<void(int)>& percent, std::wstring* error, const std::atomic<bool>* cancel) {
    const std::wstring part = path + L".part";
    FILE* f = nullptr;
    if (_wfopen_s(&f, part.c_str(), L"wb") != 0 || !f) {
        *error = L"Could not write " + part;
        return false;
    }
    Sha256 hash;
    uint64_t got = 0;
    int shown = -1;
    bool ok = Request(
        url, L"application/octet-stream",
        [&](const char* d, DWORD n) {
            got += n;
            if (got > size) {
                *error = L"The download is larger than GitHub said";
                return false;
            }
            if (fwrite(d, 1, n, f) != n) {
                *error = L"Could not write " + part;
                return false;
            }
            hash.Add(d, n);
            int p = static_cast<int>(got * 100 / size);
            if (p != shown && percent) percent(shown = p);
            return true;
        },
        nullptr, error, cancel);
    fclose(f);
    if (ok && got != size) {
        *error = L"The download is incomplete";
        ok = false;
    }
    if (ok && hash.Hex() != sha256) {
        *error = L"The download does not match GitHub's SHA-256: not installed";
        ok = false;
    }
    if (ok && !MoveFileExW(part.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        *error = LastError(L"Saving the installer");
        ok = false;
    }
    if (!ok) DeleteFileW(part.c_str());
    return ok;
}

UpdateCache LoadUpdateCache() {
    const std::wstring ini = IniPath();
    UpdateCache c;
    wchar_t buf[512];
    GetPrivateProfileStringW(L"update", L"last_check", L"0", buf, 512, ini.c_str());
    c.lastCheck = _wtoi64(buf);
    GetPrivateProfileStringW(L"update", L"latest", L"", buf, 512, ini.c_str());
    c.latest = buf;
    GetPrivateProfileStringW(L"update", L"page", L"", buf, 512, ini.c_str());
    c.page = std::wstring(buf).rfind(kReleasesPage, 0) == 0 ? buf : kReleasesPage;
    GetPrivateProfileStringW(L"update", L"notified", L"", buf, 512, ini.c_str());
    c.notified = buf;
    return c;
}

void SaveUpdateCache(const UpdateCache& c) {
    const std::wstring ini = IniPath();
    WritePrivateProfileStringW(L"update", L"last_check", std::to_wstring(c.lastCheck).c_str(), ini.c_str());
    WritePrivateProfileStringW(L"update", L"latest", c.latest.c_str(), ini.c_str());
    WritePrivateProfileStringW(L"update", L"page", c.page.c_str(), ini.c_str());
    WritePrivateProfileStringW(L"update", L"notified", c.notified.c_str(), ini.c_str());
}

Updater::~Updater() {
    cancel_ = true;
    if (worker_.joinable()) worker_.join();
}

void Updater::Set(const Status& s) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        status_ = s;
    }
    ++changes_;
}

Updater::Status Updater::Get() {
    std::lock_guard<std::mutex> lock(mutex_);
    return status_;
}

void Updater::Seed(const std::wstring& version, const std::wstring& page) {
    int cmp = 0;
    if (!CompareVersions(version, CurrentVersion(), &cmp) || cmp <= 0) return;
    Status s;
    s.state = State::Available;
    s.latest.version = version;
    s.latest.page = page;
    Set(s);
}

void Updater::Run(std::function<void()> work) {
    if (busy_) return;
    if (worker_.joinable()) worker_.join();
    busy_ = true;
    worker_ = std::thread([this, work = std::move(work)] {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
        work();
        winrt::uninit_apartment();
        busy_ = false;
    });
}

bool Updater::FetchLatest(Release* r) {
    std::string body;
    std::wstring error;
    if (!HttpGet(kReleasesApi, &body, &error, &cancel_) || !ReadLatestRelease(body, r, &error)) {
        Status s;
        s.state = State::Failed;
        s.error = error;
        Set(s);
        Log("Update check failed: %s", Utf8(error).c_str());
        return false;
    }
    return true;
}

void Updater::Check() {
    Run([this] {
        Status s = Get();
        s.state = State::Checking;
        s.checked = false;  // only a finished check updates the saved state
        Set(s);
        Release r;
        if (!FetchLatest(&r)) return;
        int cmp = 0;
        CompareVersions(r.version, CurrentVersion(), &cmp);
        Status done;
        done.state = cmp > 0 ? State::Available : State::UpToDate;
        done.latest = r;
        done.checked = true;
        Set(done);
        Log("Newest release %s (this is %s)%s", Utf8(r.version).c_str(), EZ_VERSION_STRING,
            cmp > 0 && r.setupUrl.empty() ? ", without an installer" : "");
    });
}

void Updater::Install() {
    Run([this] {
        Status s = Get();
        s.state = State::Checking;
        s.checked = false;  // only a finished check updates the saved state
        Set(s);
        Release r;  // read again: the installer must be the newest one, with its current digest
        if (!FetchLatest(&r)) return;
        int cmp = 0;
        CompareVersions(r.version, CurrentVersion(), &cmp);
        if (cmp <= 0 || r.setupUrl.empty()) {
            Status done;
            done.state = cmp <= 0 ? State::UpToDate : State::Failed;
            done.latest = r;
            done.checked = cmp <= 0;
            if (cmp > 0) done.error = L"Release " + r.version + L" has no installer: download it from its page";
            Set(done);
            return;
        }

        const std::wstring dir = UpdatesDir();
        WIN32_FIND_DATAW fd;
        HANDLE find = FindFirstFileW((dir + L"\\*").c_str(), &fd);
        if (find != INVALID_HANDLE_VALUE) {  // earlier downloads
            do {
                if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) DeleteFileW((dir + L"\\" + fd.cFileName).c_str());
            } while (FindNextFileW(find, &fd));
            FindClose(find);
        }

        Status d;
        d.state = State::Downloading;
        d.latest = r;
        Set(d);
        Log("Downloading %s", Utf8(r.setupUrl).c_str());
        const std::wstring path = dir + L"\\" + r.setupName;
        std::wstring error;
        bool ok = DownloadVerified(
            r.setupUrl, path, r.setupSize, r.sha256,
            [&](int p) {
                d.percent = p;
                Set(d);
            },
            &error, &cancel_);
        if (!ok) {
            Status f;
            f.state = State::Failed;
            f.latest = r;
            f.error = error;
            Set(f);
            Log("Update download failed: %s", Utf8(error).c_str());
            return;
        }
        Log("Installer %s matches GitHub's SHA-256 %s", Utf8(r.setupName).c_str(), Utf8(r.sha256).c_str());

        SHELLEXECUTEINFOW sei{sizeof sei};
        sei.fMask = SEE_MASK_NOASYNC;
        sei.lpVerb = L"open";
        sei.lpFile = path.c_str();
        sei.lpParameters = L"/SILENT /SUPPRESSMSGBOXES /NORESTART";
        sei.nShow = SW_SHOWNORMAL;
        Status i;
        i.latest = r;
        if (ShellExecuteExW(&sei)) {
            i.state = State::Installing;
            Log("Started the installer for %s", Utf8(r.version).c_str());
        } else {
            i.state = State::Failed;
            i.error = LastError(L"Starting the installer");
            Log("%s", Utf8(i.error).c_str());
        }
        Set(i);
    });
}
