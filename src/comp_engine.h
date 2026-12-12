#pragma once

#include <windows.h>
#include <d2d1_1.h>
#include <d3d11.h>
#include <dispatcherqueue.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.Numerics.h>
#include <winrt/Windows.UI.h>
#include <winrt/Windows.UI.Composition.h>
#include <winrt/Windows.UI.Composition.Desktop.h>
#include <winrt/Windows.Graphics.DirectX.h>

namespace dg {

// Shared GPU Composition Engine (1 Compositor + 1 D3D11/D2D1 device shared by all category windows).
// Runs all frosted-glass backdrop blurs and morphing animations directly inside Windows DWM (dwm.exe)
// locked to the monitor's exact hardware refresh rate (60Hz/120Hz/144Hz/165Hz/240Hz) with 0% CPU.
class CompEngine {
public:
    CompEngine() = default;
    ~CompEngine();

    bool Init();
    void Shutdown();
    bool IsReady() const { return ready_; }

    winrt::Windows::UI::Composition::Compositor Compositor() const { return compositor_; }

    winrt::Windows::UI::Composition::Desktop::DesktopWindowTarget CreateDesktopTarget(HWND hwnd);
    winrt::Windows::UI::Composition::CompositionBrush CreateHostGlassBrush(float blurRadius);
    winrt::Windows::UI::Composition::CompositionDrawingSurface CreateSurface(int width, int height);

    // Uploads a 32bpp premultiplied BGRA (PARGB) DIB pixel buffer into a GPU CompositionDrawingSurface
    bool UploadDibToSurface(const winrt::Windows::UI::Composition::CompositionDrawingSurface& surface,
                            const void* pargbBits, int width, int height);

    // Trims GPU/DXGI driver memory pools when idle
    void TrimGpuMemory();

private:
    bool InitD2D();

    bool ready_ = false;
    ABI::Windows::System::IDispatcherQueueController* dqController_ = nullptr;
    winrt::Windows::UI::Composition::Compositor compositor_{ nullptr };
    winrt::Windows::UI::Composition::CompositionGraphicsDevice graphicsDevice_{ nullptr };
    winrt::Windows::UI::Composition::CompositionBackdropBrush sharedBackdrop_{ nullptr };

    ID3D11Device* d3dDevice_ = nullptr;
    ID2D1Factory1* d2dFactory_ = nullptr;
    ID2D1Device* d2dDevice_ = nullptr;
};

} // namespace dg
