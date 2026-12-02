// EZSteamVRDesktop: shows the Windows desktop as a SteamVR overlay panel while no VR game is running.
//
// Capture: DXGI Desktop Duplication on the headset's GPU. Display: a world-locked OpenVR overlay
// (works with the SteamVR dashboard disabled). The panel hides while a scene application (a game)
// owns the compositor and comes back, re-centred in front of the head, when the game exits.
// Distance, size, curvature and height are adjusted live from the settings window (tray icon).

#include <windows.h>
#include <shellapi.h>
#include <tlhelp32.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

#include <openvr.h>

#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <ctime>
#include <share.h>
#include <string>
#include <vector>

#include "common.h"
#include "settings_window.h"
#include "updater.h"
#include "version.h"

using Microsoft::WRL::ComPtr;

namespace {
FILE* g_log = nullptr;
bool g_console = false;
}  // namespace

void Log(const char* fmt, ...) {
    char msg[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    SYSTEMTIME t;
    GetLocalTime(&t);
    char line[1100];
    snprintf(line, sizeof line, "%02d:%02d:%02d.%03d %s\n", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds, msg);
    if (g_log) {
        fputs(line, g_log);
        fflush(g_log);
    }
    if (g_console) {
        fputs(msg, stdout);
        fputs("\n", stdout);
        fflush(stdout);
    }
}

std::wstring ExeDir() {
    wchar_t buf[MAX_PATH];
    DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    std::wstring path(buf, n);
    return path.substr(0, path.find_last_of(L"\\/"));
}

std::string Utf8(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

// ---------------------------------------------------------------------------------------------
// Settings (EZSteamVRDesktop.ini next to the exe, written with defaults on first run)

std::wstring IniPath() { return ExeDir() + L"\\EZSteamVRDesktop.ini"; }

namespace {

const wchar_t* const kShortcutKeys[kActionCount] = {L"open_settings", L"recenter", L"show_hide"};

float ReadFloat(const std::wstring& ini, const wchar_t* key, float def, float lo, float hi) {
    wchar_t buf[64];
    GetPrivateProfileStringW(L"overlay", key, L"", buf, 64, ini.c_str());
    wchar_t* end = nullptr;
    float v = wcstof(buf, &end);
    if (end == buf) return def;
    return v < lo ? lo : (v > hi ? hi : v);
}

}  // namespace

void SaveSettings(const Settings& st) {
    std::wstring ini = IniPath();
    auto put = [&](const wchar_t* key, const wchar_t* fmt, auto value) {
        wchar_t buf[32];
        swprintf_s(buf, fmt, value);
        WritePrivateProfileStringW(L"overlay", key, buf, ini.c_str());
    };
    put(L"monitor", L"%d", st.monitor);
    put(L"distance", L"%.2f", static_cast<double>(st.distance));
    put(L"width", L"%.2f", static_cast<double>(st.width));
    put(L"curvature", L"%.2f", static_cast<double>(st.curvature));
    put(L"height", L"%.2f", static_cast<double>(st.height));
    put(L"show_during_games", L"%d", st.showDuringGames ? 1 : 0);
    put(L"check_updates", L"%d", st.checkUpdates ? 1 : 0);
    for (int i = 0; i < kActionCount; ++i)
        WritePrivateProfileStringW(L"shortcuts", kShortcutKeys[i], BindingToString(st.shortcuts[i]).c_str(), ini.c_str());
    Log("Saved settings: monitor=%d distance=%.2f width=%.2f curvature=%.2f height=%.2f show_during_games=%d",
        st.monitor, st.distance, st.width, st.curvature, st.height, st.showDuringGames ? 1 : 0);
}

Settings LoadSettings() {
    std::wstring ini = IniPath();
    if (GetFileAttributesW(ini.c_str()) == INVALID_FILE_ATTRIBUTES) SaveSettings(Settings{});
    Settings st;
    st.monitor = static_cast<int>(GetPrivateProfileIntW(L"overlay", L"monitor", -1, ini.c_str()));
    st.distance = ReadFloat(ini, L"distance", st.distance, 0.3f, 20.0f);
    st.width = ReadFloat(ini, L"width", st.width, 0.2f, 20.0f);
    st.curvature = ReadFloat(ini, L"curvature", st.curvature, 0.0f, 1.0f);
    st.height = ReadFloat(ini, L"height", st.height, -3.0f, 3.0f);
    st.showDuringGames = GetPrivateProfileIntW(L"overlay", L"show_during_games", 0, ini.c_str()) != 0;
    st.checkUpdates = GetPrivateProfileIntW(L"overlay", L"check_updates", 1, ini.c_str()) != 0;
    for (int i = 0; i < kActionCount; ++i) {
        wchar_t buf[512];
        GetPrivateProfileStringW(L"shortcuts", kShortcutKeys[i], L"", buf, 512, ini.c_str());
        if (buf[0] && !BindingFromString(buf, &st.shortcuts[i]))
            Log("Unreadable shortcut %s=%s: using the default", Utf8(kShortcutKeys[i]).c_str(), Utf8(buf).c_str());
        Log("Shortcut %s: %s", Utf8(kShortcutKeys[i]).c_str(), Utf8(DescribeBinding(st.shortcuts[i])).c_str());
    }
    Log("Settings: monitor=%d distance=%.2f width=%.2f curvature=%.2f height=%.2f show_during_games=%d",
        st.monitor, st.distance, st.width, st.curvature, st.height, st.showDuringGames ? 1 : 0);
    return st;
}

namespace {

constexpr const char* kAppKey = "ezsteamvrdesktop.overlay";
constexpr const char* kOverlayKey = "ezsteamvrdesktop.desktop";
constexpr const char* kOverlayName = "EZ SteamVR Desktop View";

void OpenLog() {
    wchar_t local[MAX_PATH];
    if (!GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH)) return;
    std::wstring dir = std::wstring(local) + L"\\EZSteamVRDesktop";
    CreateDirectoryW(dir.c_str(), nullptr);
    g_log = _wfsopen((dir + L"\\EZSteamVRDesktop.log").c_str(), L"w", _SH_DENYWR);  // readable while running
}

// ---------------------------------------------------------------------------------------------
// Desktop capture and composition

const char kShader[] = R"(
Texture2D src : register(t0);
struct VSOut { float4 pos : SV_Position; };
VSOut vs(uint id : SV_VertexID) {
    float2 uv = float2((id << 1) & 2, id & 2);
    VSOut o;
    o.pos = float4(uv * float2(2, -2) + float2(-1, 1), 0, 1);
    return o;
}
float4 ps(VSOut i) : SV_Target { return float4(src.Load(int3(i.pos.xy, 0)).rgb, 1); }
)";

class Desktop {
public:
    bool Init(int adapterIndex) {
        ComPtr<IDXGIFactory1> factory;
        HRESULT hr = CreateDXGIFactory1(IID_PPV_ARGS(&factory));
        if (FAILED(hr)) return Fail("CreateDXGIFactory1", hr);
        if (adapterIndex < 0 || FAILED(factory->EnumAdapters1(static_cast<UINT>(adapterIndex), &adapter_))) {
            Log("Headset adapter index %d not found, using adapter 0", adapterIndex);
            hr = factory->EnumAdapters1(0, &adapter_);
            if (FAILED(hr)) return Fail("EnumAdapters1", hr);
        }
        DXGI_ADAPTER_DESC1 ad{};
        adapter_->GetDesc1(&ad);
        Log("GPU: %s", Utf8(ad.Description).c_str());

        D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
        hr = D3D11CreateDevice(adapter_.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                               levels, 2, D3D11_SDK_VERSION, &device_, nullptr, &context_);
        if (FAILED(hr)) return Fail("D3D11CreateDevice", hr);

        ComPtr<ID3DBlob> vs, ps, err;
        hr = D3DCompile(kShader, sizeof kShader - 1, "compose", nullptr, nullptr, "vs", "vs_5_0", 0, 0, &vs, &err);
        if (FAILED(hr)) return Fail("D3DCompile vs", hr);
        hr = D3DCompile(kShader, sizeof kShader - 1, "compose", nullptr, nullptr, "ps", "ps_5_0", 0, 0, &ps, &err);
        if (FAILED(hr)) return Fail("D3DCompile ps", hr);
        hr = device_->CreateVertexShader(vs->GetBufferPointer(), vs->GetBufferSize(), nullptr, &vs_);
        if (FAILED(hr)) return Fail("CreateVertexShader", hr);
        hr = device_->CreatePixelShader(ps->GetBufferPointer(), ps->GetBufferSize(), nullptr, &ps_);
        if (FAILED(hr)) return Fail("CreatePixelShader", hr);
        return true;
    }

    // Starts duplication of the configured monitor; retried at most once a second while it fails
    // (secure desktop, display mode change, monitor missing).
    bool Ensure(int monitor) {
        if (dupl_) return true;
        ULONGLONG now = GetTickCount64();
        if (now < nextTry_) return false;
        nextTry_ = now + 1000;

        ComPtr<IDXGIOutput> chosen;
        DXGI_OUTPUT_DESC desc{};
        int index = 0;
        for (UINT i = 0;; ++i) {
            ComPtr<IDXGIOutput> out;
            if (adapter_->EnumOutputs(i, &out) == DXGI_ERROR_NOT_FOUND) break;
            DXGI_OUTPUT_DESC d{};
            out->GetDesc(&d);
            if (!d.AttachedToDesktop) continue;
            bool primary = d.DesktopCoordinates.left == 0 && d.DesktopCoordinates.top == 0;
            if ((monitor < 0 && primary) || monitor == index) {
                chosen = out;
                desc = d;
                break;
            }
            ++index;
        }
        if (!chosen) return Note(E_INVALIDARG, "Monitor %d is not connected to the headset's GPU", monitor);

        ComPtr<IDXGIOutput1> out1;
        HRESULT hr = chosen.As(&out1);
        if (SUCCEEDED(hr)) hr = out1->DuplicateOutput(device_.Get(), &dupl_);
        if (FAILED(hr)) return Note(hr, "DuplicateOutput failed: 0x%08lX", static_cast<unsigned long>(hr));

        origin_ = {desc.DesktopCoordinates.left, desc.DesktopCoordinates.top};
        lastError_ = S_OK;
        haveDesk_ = false;
        Log("Capturing %s (%ldx%ld at %ld,%ld)", Utf8(desc.DeviceName).c_str(),
            desc.DesktopCoordinates.right - desc.DesktopCoordinates.left,
            desc.DesktopCoordinates.bottom - desc.DesktopCoordinates.top, origin_.x, origin_.y);
        return true;
    }

    void Release() { dupl_.Reset(); }

    // Switches to another monitor straight away.
    void Restart() {
        dupl_.Reset();
        nextTry_ = 0;
        lastError_ = S_OK;
    }

    // Monitors on the headset's GPU, in the order the `monitor` setting counts them.
    std::vector<std::wstring> MonitorNames() const {
        std::vector<std::wstring> names;
        for (UINT i = 0;; ++i) {
            ComPtr<IDXGIOutput> out;
            if (adapter_->EnumOutputs(i, &out) == DXGI_ERROR_NOT_FOUND) break;
            DXGI_OUTPUT_DESC d{};
            out->GetDesc(&d);
            if (!d.AttachedToDesktop) continue;
            const RECT& r = d.DesktopCoordinates;
            wchar_t text[160];
            swprintf_s(text, L"%zu: %s (%ld x %ld%s)", names.size() + 1, d.DeviceName + (wcsncmp(d.DeviceName, L"\\\\.\\", 4) ? 0 : 4),
                       r.right - r.left, r.bottom - r.top, r.left == 0 && r.top == 0 ? L", primary" : L"");
            names.push_back(text);
        }
        return names;
    }

    // Waits up to timeoutMs for a desktop or pointer change. Returns true when Output() has a new image.
    bool Update(UINT timeoutMs) {
        if (!dupl_) return false;
        DXGI_OUTDUPL_FRAME_INFO info{};
        ComPtr<IDXGIResource> resource;
        HRESULT hr = dupl_->AcquireNextFrame(timeoutMs, &info, &resource);
        if (hr == DXGI_ERROR_WAIT_TIMEOUT) return false;
        if (FAILED(hr)) {
            Log("AcquireNextFrame: 0x%08lX, restarting capture", static_cast<unsigned long>(hr));
            dupl_.Reset();
            nextTry_ = GetTickCount64() + 250;
            return false;
        }

        ComPtr<ID3D11Texture2D> frame;
        resource.As(&frame);
        D3D11_TEXTURE2D_DESC fd{};
        frame->GetDesc(&fd);
        bool ok = EnsureTargets(fd);
        if (ok && (info.LastPresentTime.QuadPart != 0 || !haveDesk_)) {
            context_->CopyResource(desk_.Get(), frame.Get());
            haveDesk_ = true;
        }
        dupl_->ReleaseFrame();
        if (!ok || !haveDesk_) return false;

        context_->CopyResource(work_.Get(), desk_.Get());
        DrawCursor();
        Compose();
        return true;
    }

    ID3D11Texture2D* Output() const { return out_.Get(); }

private:
    bool Fail(const char* what, HRESULT hr) {
        Log("%s failed: 0x%08lX", what, static_cast<unsigned long>(hr));
        return false;
    }

    // Logs a capture failure once per distinct error, so a retry loop does not flood the log.
    bool Note(HRESULT hr, const char* fmt, int arg) {
        if (hr != lastError_) Log(fmt, arg);
        lastError_ = hr;
        return false;
    }
    bool Note(HRESULT hr, const char* fmt, unsigned long arg) {
        if (hr != lastError_) Log(fmt, arg);
        lastError_ = hr;
        return false;
    }

    bool EnsureTargets(const D3D11_TEXTURE2D_DESC& fd) {
        if (desk_ && fd.Width == width_ && fd.Height == height_) return true;
        if (fd.Format != DXGI_FORMAT_B8G8R8A8_UNORM) {
            Log("Unexpected desktop format %d", static_cast<int>(fd.Format));
            return false;
        }
        desk_.Reset();
        work_.Reset();
        out_.Reset();
        workSrv_.Reset();
        outRtv_.Reset();
        haveDesk_ = false;

        D3D11_TEXTURE2D_DESC d{};
        d.Width = fd.Width;
        d.Height = fd.Height;
        d.MipLevels = 1;
        d.ArraySize = 1;
        d.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        d.SampleDesc.Count = 1;
        d.Usage = D3D11_USAGE_DEFAULT;
        d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        HRESULT hr = device_->CreateTexture2D(&d, nullptr, &desk_);
        // work_ receives the pointer through GDI, which needs a GDI-compatible render target.
        d.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
        d.MiscFlags = D3D11_RESOURCE_MISC_GDI_COMPATIBLE;
        if (SUCCEEDED(hr)) hr = device_->CreateTexture2D(&d, nullptr, &work_);
        d.MiscFlags = 0;
        if (SUCCEEDED(hr)) hr = device_->CreateTexture2D(&d, nullptr, &out_);
        if (SUCCEEDED(hr)) hr = device_->CreateShaderResourceView(work_.Get(), nullptr, &workSrv_);
        if (SUCCEEDED(hr)) hr = device_->CreateRenderTargetView(out_.Get(), nullptr, &outRtv_);
        if (FAILED(hr)) {
            desk_.Reset();
            return Fail("Creating capture textures", hr);
        }
        width_ = fd.Width;
        height_ = fd.Height;
        return true;
    }

    void DrawCursor() {
        CURSORINFO ci{sizeof ci};
        if (!GetCursorInfo(&ci) || !(ci.flags & CURSOR_SHOWING) || !ci.hCursor) return;
        ICONINFO ii{};
        if (!GetIconInfo(ci.hCursor, &ii)) return;
        if (ii.hbmMask) DeleteObject(ii.hbmMask);
        if (ii.hbmColor) DeleteObject(ii.hbmColor);

        ComPtr<IDXGISurface1> surface;
        if (FAILED(work_.As(&surface))) return;
        HDC dc = nullptr;
        if (FAILED(surface->GetDC(FALSE, &dc))) return;
        DrawIconEx(dc, ci.ptScreenPos.x - origin_.x - static_cast<int>(ii.xHotspot),
                   ci.ptScreenPos.y - origin_.y - static_cast<int>(ii.yHotspot), ci.hCursor, 0, 0, 0, nullptr,
                   DI_NORMAL);
        surface->ReleaseDC(nullptr);
    }

    // Copies work_ to out_ with alpha forced to opaque (GDI and the desktop leave alpha undefined).
    void Compose() {
        ID3D11RenderTargetView* rtv = outRtv_.Get();
        ID3D11ShaderResourceView* srv = workSrv_.Get();
        D3D11_VIEWPORT vp{0, 0, static_cast<float>(width_), static_cast<float>(height_), 0, 1};
        context_->OMSetRenderTargets(1, &rtv, nullptr);
        context_->RSSetViewports(1, &vp);
        context_->IASetInputLayout(nullptr);
        context_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        context_->VSSetShader(vs_.Get(), nullptr, 0);
        context_->PSSetShader(ps_.Get(), nullptr, 0);
        context_->PSSetShaderResources(0, 1, &srv);
        context_->Draw(3, 0);
        ID3D11ShaderResourceView* nullSrv = nullptr;
        context_->PSSetShaderResources(0, 1, &nullSrv);
        context_->OMSetRenderTargets(0, nullptr, nullptr);
        context_->Flush();
    }

    ComPtr<IDXGIAdapter1> adapter_;
    ComPtr<ID3D11Device> device_;
    ComPtr<ID3D11DeviceContext> context_;
    ComPtr<ID3D11VertexShader> vs_;
    ComPtr<ID3D11PixelShader> ps_;
    ComPtr<IDXGIOutputDuplication> dupl_;
    ComPtr<ID3D11Texture2D> desk_, work_, out_;
    ComPtr<ID3D11ShaderResourceView> workSrv_;
    ComPtr<ID3D11RenderTargetView> outRtv_;
    UINT width_ = 0, height_ = 0;
    POINT origin_{};
    bool haveDesk_ = false;
    ULONGLONG nextTry_ = 0;
    HRESULT lastError_ = S_OK;
};

// ---------------------------------------------------------------------------------------------
// Overlay

// Where the panel hangs: a point at head height and a level forward direction, taken from the head
// pose when the panel is (re)centred. Distance and height changes move the panel along it.
struct Anchor {
    float x = 0, y = 0, z = 0;  // head position (standing universe)
    float fx = 0, fz = -1;      // level forward direction
};

bool HeadAnchor(Anchor* a) {
    vr::TrackedDevicePose_t pose{};
    vr::VRSystem()->GetDeviceToAbsoluteTrackingPose(vr::TrackingUniverseStanding, 0.0f, &pose, 1);
    if (!pose.bPoseIsValid) return false;
    const auto& m = pose.mDeviceToAbsoluteTracking.m;
    float fx = -m[0][2], fz = -m[2][2];
    float len = std::sqrt(fx * fx + fz * fz);
    if (len < 1e-3f) {
        fx = 0.0f;
        fz = -1.0f;
    } else {
        fx /= len;
        fz /= len;
    }
    *a = {m[0][3], m[1][3], m[2][3], fx, fz};
    return true;
}

// Sets the panel `distance` metres along the anchor's forward direction, level, facing the viewer.
void ApplyTransform(vr::VROverlayHandle_t overlay, const Anchor& a, const Settings& st) {
    // Rotation about Y whose +Z (the side the overlay is seen from) points back at the head.
    float s = -a.fx, c = -a.fz;
    vr::HmdMatrix34_t t = {{{c, 0.0f, s, a.x + a.fx * st.distance},
                            {0.0f, 1.0f, 0.0f, a.y + st.height},
                            {-s, 0.0f, c, a.z + a.fz * st.distance}}};
    vr::VROverlay()->SetOverlayTransformAbsolute(overlay, vr::TrackingUniverseStanding, &t);
}

// Whether two tracking-space transforms differ by more than tracking noise (about 1 cm or half a degree).
bool Moved(const vr::HmdMatrix34_t& a, const vr::HmdMatrix34_t& b) {
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 4; ++c)
            if (std::fabs(a.m[r][c] - b.m[r][c]) > 0.01f) return true;  // metres, or ~0.6 degrees
    return false;
}

const char* ActivityName(vr::EDeviceActivityLevel level) {
    switch (level) {
    case vr::k_EDeviceActivityLevel_Idle: return "idle";
    case vr::k_EDeviceActivityLevel_UserInteraction: return "in use";
    case vr::k_EDeviceActivityLevel_UserInteraction_Timeout: return "in use, still";
    case vr::k_EDeviceActivityLevel_Standby: return "standby";
    case vr::k_EDeviceActivityLevel_Idle_Timeout: return "idle, timed out";
    default: return "unknown";
    }
}

// Whether the headset is worn and held about level and still, so "in front of the head" means
// something: a headset lying on the desk or being put on would place the panel anywhere.
bool HeadsetSteady() {
    auto level = vr::VRSystem()->GetTrackedDeviceActivityLevel(vr::k_unTrackedDeviceIndex_Hmd);
    if (level != vr::k_EDeviceActivityLevel_UserInteraction &&
        level != vr::k_EDeviceActivityLevel_UserInteraction_Timeout && level != vr::k_EDeviceActivityLevel_Unknown)
        return false;
    vr::TrackedDevicePose_t pose{};
    vr::VRSystem()->GetDeviceToAbsoluteTrackingPose(vr::TrackingUniverseStanding, 0.0f, &pose, 1);
    if (!pose.bPoseIsValid || pose.eTrackingResult != vr::TrackingResult_Running_OK) return false;
    const auto& m = pose.mDeviceToAbsoluteTracking.m;
    if (m[1][1] < 0.8f) return false;  // tilted more than about 37 degrees
    const auto& w = pose.vAngularVelocity.v;
    const auto& v = pose.vVelocity.v;
    return w[0] * w[0] + w[1] * w[1] + w[2] * w[2] < 0.6f * 0.6f && v[0] * v[0] + v[1] * v[1] + v[2] * v[2] < 0.3f * 0.3f;
}

void WaitForMessagesOrTimeout(DWORD ms) { MsgWaitForMultipleObjects(0, nullptr, FALSE, ms, QS_ALLINPUT); }

std::wstring ManifestPath() { return ExeDir() + L"\\EZSteamVRDesktop.vrmanifest"; }

// Registers the manifest so SteamVR lists the overlay under its own name. SteamVR's own autolaunch
// stays off: with the dashboard disabled SteamVR never runs it, so `--watch` starts the overlay.
void RegisterManifest() {
    auto* apps = vr::VRApplications();
    if (apps->IsApplicationInstalled(kAppKey)) return;
    vr::EVRApplicationError e = apps->AddApplicationManifest(Utf8(ManifestPath()).c_str(), false);
    Log("Registered the SteamVR manifest: %s", apps->GetApplicationsErrorNameFromEnum(e));
}

enum class SessionEnd { SteamVRQuit, UserQuit, Updating, NotRunning, Failed };

// One overlay session: runs until SteamVR quits. Never starts SteamVR itself.
SessionEnd RunSession() {
    vr::EVRInitError initError = vr::VRInitError_None;
    vr::VR_Init(&initError, vr::VRApplication_Background);
    if (initError != vr::VRInitError_None) {
        Log("SteamVR is not available: %s", vr::VR_GetVRInitErrorAsEnglishDescription(initError));
        return SessionEnd::NotRunning;
    }
    Log("Connected to SteamVR");
    RegisterManifest();

    Settings st = LoadSettings();

    int32_t adapterIndex = -1;
    vr::VRSystem()->GetDXGIOutputInfo(&adapterIndex);
    Desktop desktop;
    if (!desktop.Init(adapterIndex)) {
        vr::VR_Shutdown();
        return SessionEnd::Failed;
    }

    vr::VROverlayHandle_t overlay = vr::k_ulOverlayHandleInvalid;
    vr::EVROverlayError oe = vr::VROverlay()->CreateOverlay(kOverlayKey, kOverlayName, &overlay);
    if (oe != vr::VROverlayError_None) {
        Log("CreateOverlay failed: %s", vr::VROverlay()->GetOverlayErrorNameFromEnum(oe));
        vr::VR_Shutdown();
        return SessionEnd::Failed;
    }

    // The panel stays where it was placed in the room. It is placed again in front of the head only
    // on request, or when SteamVR's recenter or a new play area moves the tracking space, and only
    // once the headset is worn and steady.
    Anchor anchor;
    bool placed = false;          // the panel has a position
    bool placePending = true;     // place it in front of the head once the headset is steady
    ULONGLONG steadySince = 0;
    vr::HmdMatrix34_t seatedRef{}, roomRef{};  // the tracking space when the panel was placed
    auto applyLayout = [&] {
        vr::VROverlay()->SetOverlayWidthInMeters(overlay, st.width);
        vr::VROverlay()->SetOverlayCurvature(overlay, st.curvature);
        if (placed) ApplyTransform(overlay, anchor, st);
    };
    auto rememberSpace = [&] {
        seatedRef = vr::VRSystem()->GetSeatedZeroPoseToStandingAbsoluteTrackingPose();
        roomRef = vr::VRSystem()->GetRawZeroPoseToStandingAbsoluteTrackingPose();
    };
    auto place = [&] {
        if (!HeadAnchor(&anchor)) return false;
        placed = true;
        placePending = false;
        steadySince = 0;
        rememberSpace();
        ApplyTransform(overlay, anchor, st);
        Log("Panel centred %.2f m ahead of the head at (%.2f, %.2f, %.2f)", st.distance, anchor.x, anchor.y, anchor.z);
        return true;
    };
    auto recenter = [&] {  // asked for: now if the headset is worn, else once it is
        if (HeadsetSteady() && place()) return;
        placePending = true;
        Log("Recenter waits until the headset is worn and steady");
    };
    applyLayout();

    bool userToggled = false;  // flips the automatic choice until the scene application changes
    bool userQuit = false;
    bool updating = false;     // the installer of a new version runs: end the session for it
    Updater updater;
    // A copy the installer put there has its uninstaller next to it. Any other copy is portable: it
    // is told about new versions but not changed into an installed one, so it links to the release.
    const bool portable = GetFileAttributesW((ExeDir() + L"\\unins000.exe").c_str()) == INVALID_FILE_ATTRIBUTES;
    auto openPage = [](const std::wstring& page) {
        ShellExecuteW(nullptr, L"open", (page.rfind(kReleasesPage, 0) == 0 ? page : kReleasesPage).c_str(), nullptr,
                      nullptr, SW_SHOWNORMAL);
    };
    SettingsWindow ui;
    Shortcuts shortcuts;
    bool haveShortcuts = shortcuts.Create([&](Action a) {
        Log("Shortcut: %s", a == Action::OpenSettings ? "open settings" : a == Action::Recenter ? "recenter" : "show / hide");
        switch (a) {
        case Action::OpenSettings: ui.Open(); break;
        case Action::Recenter: recenter(); break;
        case Action::TogglePanel: userToggled = !userToggled; break;
        }
    });
    if (haveShortcuts) shortcuts.Apply(st.shortcuts);
    else Log("Could not create the shortcut listener");
    bool haveUi = ui.Create(&st, haveShortcuts ? &shortcuts : nullptr, [&](UiCommand c) {
        switch (c) {
        case UiCommand::Layout: applyLayout(); break;
        case UiCommand::Monitor: desktop.Restart(); break;
        case UiCommand::Recenter: recenter(); break;
        case UiCommand::TogglePanel: userToggled = !userToggled; break;
        case UiCommand::Quit: userQuit = true; break;
        case UiCommand::Update: {
            auto s = updater.Get();
            if (s.state != Updater::State::Available || s.latest.version.empty()) updater.Check();
            else if (portable) openPage(s.latest.page);
            else updater.Install();
            break;
        }
        }
    });
    if (haveUi) ui.SetMonitors(desktop.MonitorNames());
    else Log("Could not create the settings window");


    // Updates: the newest release is looked for when SteamVR starts (at most every 6 hours) and then
    // daily; installing waits for a click.
    Log(portable ? "Portable copy: new versions link to their release page" : "Installed copy: updates install");
    UpdateCache cache = LoadUpdateCache();
    updater.Seed(cache.latest, cache.page);
    const long long kRecheck = 6 * 3600;
    ULONGLONG nextCheck = 0;
    if (st.checkUpdates) {
        long long since = static_cast<long long>(time(nullptr)) - cache.lastCheck;
        nextCheck = since >= kRecheck || since < 0 ? GetTickCount64() + 10000  // once SteamVR has settled
                                                   : GetTickCount64() + static_cast<ULONGLONG>(kRecheck - since) * 1000;
    }
    unsigned updateChanges = ~0u;
    auto showUpdate = [&] {
        auto s = updater.Get();
        const std::wstring current = CurrentVersion();
        const std::wstring action = (portable ? L"Download " : L"Update to ") + s.latest.version;
        const std::wstring link = L"<a href=\"" + (s.latest.page.empty() ? std::wstring(kReleasesPage) : s.latest.page) +
                                  L"\">What's new</a>";
        switch (s.state) {
        case Updater::State::Idle:
            ui.SetUpdate(L"Version " + current, L"Check for updates", true);
            break;
        case Updater::State::Checking:
            ui.SetUpdate(L"Version " + current + L": checking...", L"Check for updates", false);
            break;
        case Updater::State::UpToDate:
            ui.SetUpdate(L"Version " + current + L" is the newest", L"Check for updates", true);
            break;
        case Updater::State::Available:
            ui.SetUpdate(L"Version " + s.latest.version + L" is out. " + link, action, true);
            break;
        case Updater::State::Downloading:
            ui.SetUpdate(L"Downloading " + s.latest.version + L": " + std::to_wstring(s.percent) + L"%",
                         L"Update to " + s.latest.version, false);
            break;
        case Updater::State::Installing:
            ui.SetUpdate(L"Installing " + s.latest.version + L"...", L"Update to " + s.latest.version, false);
            break;
        case Updater::State::Failed:
            ui.SetUpdate(s.error + (s.latest.page.empty() ? L"" : L" " + link), L"Check for updates", true);
            break;
        }
        if (s.checked) {
            cache.lastCheck = static_cast<long long>(time(nullptr));
            cache.latest = s.state == Updater::State::Available ? s.latest.version : current;
            cache.page = s.latest.page.empty() ? kReleasesPage : s.latest.page;
            SaveUpdateCache(cache);
        }
        if (s.state == Updater::State::Available && cache.notified != s.latest.version) {
            ui.Notify(L"EZ SteamVR Desktop View " + s.latest.version,
                      L"A new version is out. Click here, then " + action + L".");
            cache.notified = s.latest.version;
            SaveUpdateCache(cache);
            Log("Announced version %s", Utf8(s.latest.version).c_str());
        }
        if (s.state == Updater::State::Installing) updating = true;
    };

    const uint32_t self = GetCurrentProcessId();
    uint32_t lastScene = UINT32_MAX;
    bool shown = false;   // overlay currently visible
    bool wanted = false;  // visibility wanted last iteration
    bool hasTexture = false;
    bool quit = false;
    ULONGLONG recenterAt = 0;  // check for a SteamVR recenter once the new pose has settled
    auto activity = vr::k_EDeviceActivityLevel_Unknown;

    while (!quit && !userQuit && !updating) {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) quit = true;
            if (ui.HandleMessage(&msg)) continue;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }

        vr::VREvent_t ev;
        while (vr::VRSystem()->PollNextEvent(&ev, sizeof ev)) {
            switch (ev.eventType) {
            case vr::VREvent_Quit:
                quit = true;
                break;
            case vr::VREvent_SeatedZeroPoseReset:
            case vr::VREvent_StandingZeroPoseReset:
            case vr::VREvent_ChaperoneUniverseHasChanged:
                Log("SteamVR event %u: recenter or play area change", ev.eventType);
                recenterAt = GetTickCount64() + 300;
                break;
            default:
                break;
            }
        }
        if (quit || userQuit) break;

        if (nextCheck && GetTickCount64() >= nextCheck) {
            nextCheck = GetTickCount64() + 24ull * 3600 * 1000;
            updater.Check();
        }
        if (updater.Changes() != updateChanges) {
            updateChanges = updater.Changes();
            showUpdate();
            if (updating) break;
        }
        if (recenterAt && GetTickCount64() >= recenterAt) {
            recenterAt = 0;
            // SteamVR also sends these when the headset wakes from standby, with nothing moved.
            if (placed && (Moved(seatedRef, vr::VRSystem()->GetSeatedZeroPoseToStandingAbsoluteTrackingPose()) ||
                           Moved(roomRef, vr::VRSystem()->GetRawZeroPoseToStandingAbsoluteTrackingPose()))) {
                Log("The tracking space moved: placing the panel in front of the head");
                placePending = true;
            } else if (placed) {
                Log("The tracking space did not move: the panel stays");
            }
        }

        auto level = vr::VRSystem()->GetTrackedDeviceActivityLevel(vr::k_unTrackedDeviceIndex_Hmd);
        if (level != activity) {
            Log("Headset %s", ActivityName(level));
            activity = level;
        }

        uint32_t scene = vr::VRApplications()->GetCurrentSceneProcessId();
        if (scene == self) scene = 0;
        if (scene != lastScene) {
            if (scene) Log("VR game running (process %u): hiding the desktop", scene);
            else Log("No VR game running: showing the desktop");
            lastScene = scene;
            userToggled = false;
        }

        bool want = (scene == 0 || st.showDuringGames) != userToggled;
        if (want && !wanted && placed) {
            // Back after a game: same place in the room, unless the room itself moved. A game's
            // seated recenter doesn't move the panel, so only the room is checked.
            if (Moved(roomRef, vr::VRSystem()->GetRawZeroPoseToStandingAbsoluteTrackingPose())) {
                Log("The play area moved while hidden: placing the panel in front of the head");
                placed = false;
                placePending = true;
            } else {
                rememberSpace();
            }
        }
        wanted = want;

        if (placePending) {
            if (!HeadsetSteady()) {
                steadySince = 0;
            } else {
                ULONGLONG now = GetTickCount64();
                if (!steadySince) steadySince = now;
                else if (now - steadySince >= 500) place();
            }
        }

        if (!want) {
            if (shown) {
                vr::VROverlay()->HideOverlay(overlay);
                shown = false;
                Log("Panel hidden");
            }
            desktop.Release();  // no capture cost while a game runs
            WaitForMessagesOrTimeout(100);
            continue;
        }

        if (!desktop.Ensure(st.monitor)) {
            WaitForMessagesOrTimeout(50);
            continue;
        }
        if (desktop.Update(15)) {
            vr::Texture_t tex{desktop.Output(), vr::TextureType_DirectX, vr::ColorSpace_Gamma};
            oe = vr::VROverlay()->SetOverlayTexture(overlay, &tex);
            if (oe != vr::VROverlayError_None)
                Log("SetOverlayTexture failed: %s", vr::VROverlay()->GetOverlayErrorNameFromEnum(oe));
            else hasTexture = true;
        }
        if (hasTexture && placed && !shown) {
            vr::VROverlay()->ShowOverlay(overlay);
            shown = true;
            Log(vr::VROverlay()->IsOverlayVisible(overlay) ? "Panel shown"
                                                            : "ShowOverlay did not make the panel visible");
        }
    }

    Log(updating ? "Closing for the installer of the new version"
                 : userQuit ? "Quit from the tray menu" : "SteamVR is closing: disconnecting");
    ui.Destroy();
    shortcuts.Destroy();
    vr::VROverlay()->DestroyOverlay(overlay);
    if (quit) vr::VRSystem()->AcknowledgeQuit_Exiting();
    vr::VR_Shutdown();
    if (updating) return SessionEnd::Updating;
    return userQuit ? SessionEnd::UserQuit : SessionEnd::SteamVRQuit;
}

bool ProcessRunning(const wchar_t* exe) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W pe{sizeof pe};
    bool found = false;
    for (BOOL ok = Process32FirstW(snap, &pe); ok && !found; ok = Process32NextW(snap, &pe))
        found = _wcsicmp(pe.szExeFile, exe) == 0;
    CloseHandle(snap);
    return found;
}

// --watch: stays resident (started at logon) and attaches the overlay each time SteamVR runs.
// Checking for the compositor every two seconds costs next to nothing.
int Watch() {
    Log("Watching for SteamVR");
    for (;;) {
        while (!ProcessRunning(L"vrcompositor.exe")) Sleep(2000);
        Sleep(3000);  // let SteamVR finish starting
        SessionEnd end = RunSession();
        if (end == SessionEnd::UserQuit || end == SessionEnd::Updating) return 0;
        if (end == SessionEnd::NotRunning || end == SessionEnd::Failed) {
            Sleep(5000);
            continue;
        }
        while (ProcessRunning(L"vrserver.exe")) Sleep(1000);  // never reconnect to a closing SteamVR
        Log("Watching for SteamVR");
    }
}

// Ends other running copies (the logon watcher) so the exe can be replaced or uninstalled.
void StopOtherInstances() {
    wchar_t self[MAX_PATH];
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    const wchar_t* name = wcsrchr(self, L'\\') ? wcsrchr(self, L'\\') + 1 : self;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return;
    PROCESSENTRY32W pe{sizeof pe};
    for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe)) {
        if (_wcsicmp(pe.szExeFile, name) != 0 || pe.th32ProcessID == GetCurrentProcessId()) continue;
        if (HANDLE p = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, pe.th32ProcessID)) {
            TerminateProcess(p, 0);
            WaitForSingleObject(p, 5000);
            CloseHandle(p);
            Log("Stopped running copy (process %lu)", pe.th32ProcessID);
        }
    }
    CloseHandle(snap);
}

// ---------------------------------------------------------------------------------------------
// --install: start the watcher at every Windows logon (and now). --uninstall: undo it.

constexpr const wchar_t* kRunKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr const wchar_t* kRunValue = L"EZSteamVRDesktop";

std::wstring ExePath() {
    wchar_t buf[MAX_PATH];
    DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    return std::wstring(buf, n);
}

// The folder of the copy the logon entry starts now, or empty.
std::wstring RegisteredDir() {
    wchar_t cmd[MAX_PATH * 2]{};
    DWORD size = sizeof cmd;
    if (RegGetValueW(HKEY_CURRENT_USER, kRunKey, kRunValue, RRF_RT_REG_SZ, nullptr, cmd, &size) != ERROR_SUCCESS)
        return {};
    std::wstring s = cmd;
    if (s.size() < 2 || s[0] != L'"') return {};
    size_t end = s.find(L'"', 1);
    if (end == std::wstring::npos) return {};
    std::wstring exe = s.substr(1, end - 1);
    size_t slash = exe.find_last_of(L'\\');
    return slash == std::wstring::npos ? std::wstring() : exe.substr(0, slash);
}

// Updates SteamVR's app list when SteamVR is running; false when it is not. `previousDir` is the
// folder of an earlier copy whose manifest is replaced.
bool UpdateSteamVRRegistration(bool add, const std::wstring& previousDir = {}) {
    vr::EVRInitError initError = vr::VRInitError_None;
    vr::VR_Init(&initError, vr::VRApplication_Background);  // never starts SteamVR
    if (initError != vr::VRInitError_None) return false;
    auto* apps = vr::VRApplications();
    std::string manifest = Utf8(ManifestPath());
    vr::EVRApplicationError e = vr::VRApplicationError_None;
    if (add) {
        if (!previousDir.empty() && _wcsicmp(previousDir.c_str(), ExeDir().c_str()) != 0)
            apps->RemoveApplicationManifest(Utf8(previousDir + L"\\EZSteamVRDesktop.vrmanifest").c_str());
        e = apps->AddApplicationManifest(manifest.c_str(), false);
        apps->SetApplicationAutoLaunch(kAppKey, false);  // the watcher starts it, not SteamVR
    } else {
        apps->SetApplicationAutoLaunch(kAppKey, false);
        e = apps->RemoveApplicationManifest(manifest.c_str());
    }
    Log("SteamVR app list: %s", apps->GetApplicationsErrorNameFromEnum(e));
    vr::VR_Shutdown();
    return true;
}

int Install(bool enable) {
    StopOtherInstances();
    const std::wstring previousDir = RegisteredDir();
    if (enable && !previousDir.empty() && _wcsicmp(previousDir.c_str(), ExeDir().c_str()) != 0) {
        // Moved to a new folder (a zip copy replaced by the installer): keep its settings.
        const std::wstring from = previousDir + L"\\EZSteamVRDesktop.ini";
        if (GetFileAttributesW(IniPath().c_str()) == INVALID_FILE_ATTRIBUTES &&
            CopyFileW(from.c_str(), IniPath().c_str(), TRUE))
            Log("Took the settings from %s", Utf8(from).c_str());
    }
    if (enable) {
        std::wstring cmd = L"\"" + ExePath() + L"\" --watch";
        LSTATUS r = RegSetKeyValueW(HKEY_CURRENT_USER, kRunKey, kRunValue, REG_SZ, cmd.c_str(),
                                    static_cast<DWORD>((cmd.size() + 1) * sizeof(wchar_t)));
        if (r != ERROR_SUCCESS) {
            Log("Could not add the logon entry (error %ld)", static_cast<long>(r));
            return 1;
        }
        Log("Starts at Windows logon: %s", Utf8(cmd).c_str());
        if (!UpdateSteamVRRegistration(true, previousDir))
            Log("SteamVR is not running: it will be added to SteamVR's app list on first use.");

        STARTUPINFOW si{sizeof si};
        PROCESS_INFORMATION pi{};
        if (CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, DETACHED_PROCESS, nullptr, nullptr, &si,
                           &pi)) {
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
            Log("Watcher started (process %lu): the desktop appears whenever SteamVR runs.", pi.dwProcessId);
        } else {
            Log("Could not start the watcher now (error %lu); it starts at next logon.", GetLastError());
        }
        return 0;
    }

    LSTATUS r = RegDeleteKeyValueW(HKEY_CURRENT_USER, kRunKey, kRunValue);
    Log(r == ERROR_SUCCESS || r == ERROR_FILE_NOT_FOUND ? "Removed the logon entry" : "Could not remove the logon entry");
    if (!UpdateSteamVRRegistration(false))
        Log("SteamVR is not running: run --uninstall again while it runs to remove it from SteamVR's app list.");
    return 0;
}

}  // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR cmdLine, int) {
    std::wstring args = cmdLine ? cmdLine : L"";
    bool install = args.find(L"--install") != std::wstring::npos;
    bool uninstall = args.find(L"--uninstall") != std::wstring::npos;
    if (args.find(L"--version") != std::wstring::npos) {
        if (AttachConsole(ATTACH_PARENT_PROCESS)) {
            FILE* f = nullptr;
            freopen_s(&f, "CONOUT$", "w", stdout);
            printf("%s\n", EZ_VERSION_STRING);
        }
        return 0;
    }
    if (install || uninstall) {
        if (AttachConsole(ATTACH_PARENT_PROCESS)) {
            FILE* f = nullptr;
            freopen_s(&f, "CONOUT$", "w", stdout);
            g_console = true;
        }
        return Install(install);
    }

    // One copy at a time: the logon watcher, or a copy started by hand while SteamVR runs.
    HANDLE mutex = CreateMutexW(nullptr, FALSE, L"Local\\EZSteamVRDesktop");
    if (GetLastError() == ERROR_ALREADY_EXISTS) return 0;
    OpenLog();
    bool watch = args.find(L"--watch") != std::wstring::npos;
    Log("EZSteamVRDesktop %s starting%s", EZ_VERSION_STRING, watch ? " (watching for SteamVR)" : "");
    int rc = 0;
    if (watch) {
        rc = Watch();
    } else if (RunSession() == SessionEnd::NotRunning) {
        Log("Start SteamVR first, or use --install to show the desktop whenever SteamVR runs.");
        rc = 1;
    }
    if (mutex) CloseHandle(mutex);
    return rc;
}
