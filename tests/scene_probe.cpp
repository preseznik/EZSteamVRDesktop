// Test helper: acts as a minimal VR game (a scene application) for N seconds, submitting a plain
// grey frame to each eye, so EZSteamVRDesktopView's hide-during-games behaviour can be checked.
// Usage: scene_probe.exe [seconds]      act as a VR game
//        scene_probe.exe --recenter     reset the seated zero pose, as SteamVR's recenter does

#include <windows.h>
#include <d3d11.h>
#include <wrl/client.h>

#include <openvr.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

using Microsoft::WRL::ComPtr;

int main(int argc, char** argv) {
    vr::EVRInitError e = vr::VRInitError_None;
    if (argc > 1 && std::strcmp(argv[1], "--recenter") == 0) {
        // Does what SteamVR's "recenter" does, to check the panel follows it.
        vr::VR_Init(&e, vr::VRApplication_Background);
        if (e != vr::VRInitError_None) return 1;
        vr::VRChaperone()->ResetZeroPose(vr::TrackingUniverseSeated);
        std::printf("Seated zero pose reset\n");
        vr::VR_Shutdown();
        return 0;
    }
    int seconds = argc > 1 ? std::atoi(argv[1]) : 10;
    vr::VR_Init(&e, vr::VRApplication_Scene);
    if (e != vr::VRInitError_None) {
        std::printf("VR_Init: %s\n", vr::VR_GetVRInitErrorAsEnglishDescription(e));
        return 1;
    }
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION,
                                 &device, nullptr, &context))) {
        vr::VR_Shutdown();
        return 1;
    }
    uint32_t w = 0, h = 0;
    vr::VRSystem()->GetRecommendedRenderTargetSize(&w, &h);
    D3D11_TEXTURE2D_DESC d{};
    d.Width = w;
    d.Height = h;
    d.MipLevels = 1;
    d.ArraySize = 1;
    d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    d.SampleDesc.Count = 1;
    d.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    ComPtr<ID3D11Texture2D> eye;
    ComPtr<ID3D11RenderTargetView> rtv;
    device->CreateTexture2D(&d, nullptr, &eye);
    device->CreateRenderTargetView(eye.Get(), nullptr, &rtv);
    const float grey[4] = {0.2f, 0.2f, 0.2f, 1.0f};

    std::printf("scene_probe running as a VR game for %d s (process %lu)\n", seconds, GetCurrentProcessId());
    ULONGLONG end = GetTickCount64() + static_cast<ULONGLONG>(seconds) * 1000;
    vr::TrackedDevicePose_t poses[vr::k_unMaxTrackedDeviceCount];
    while (GetTickCount64() < end) {
        vr::VRCompositor()->WaitGetPoses(poses, vr::k_unMaxTrackedDeviceCount, nullptr, 0);
        context->ClearRenderTargetView(rtv.Get(), grey);
        vr::Texture_t tex{eye.Get(), vr::TextureType_DirectX, vr::ColorSpace_Gamma};
        vr::VRCompositor()->Submit(vr::Eye_Left, &tex);
        vr::VRCompositor()->Submit(vr::Eye_Right, &tex);
    }
    vr::VR_Shutdown();
    return 0;
}
