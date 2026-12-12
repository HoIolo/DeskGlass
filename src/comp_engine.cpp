#include "comp_engine.h"

#include <dxgi1_3.h>
#include <d2d1effects.h>
#include <windows.ui.composition.interop.h>
#include <windows.graphics.effects.interop.h>
#include <winrt/Windows.Graphics.Effects.h>

namespace dg {

namespace wuc = winrt::Windows::UI::Composition;
namespace wucd = winrt::Windows::UI::Composition::Desktop;
namespace wge = winrt::Windows::Graphics::Effects;
namespace wf = winrt::Windows::Foundation;
namespace wgd = winrt::Windows::Graphics::DirectX;

namespace {

// Zero-dependency GaussianBlurEffect bridging directly to DWM's native CLSID_D2D1GaussianBlur
struct GaussianBlurEffect : winrt::implements<
    GaussianBlurEffect,
    wge::IGraphicsEffect,
    wge::IGraphicsEffectSource,
    ABI::Windows::Graphics::Effects::IGraphicsEffectD2D1Interop> {

    winrt::hstring name = L"GlassBlur";
    float blurAmount = 22.0f;
    wge::IGraphicsEffectSource source{ nullptr };

    winrt::hstring Name() { return name; }
    void Name(winrt::hstring const& v) { name = v; }

    HRESULT __stdcall GetEffectId(GUID* id) noexcept override {
        if (!id) return E_POINTER;
        *id = CLSID_D2D1GaussianBlur;
        return S_OK;
    }

    HRESULT __stdcall GetNamedPropertyMapping(
        LPCWSTR propName,
        UINT* index,
        ABI::Windows::Graphics::Effects::GRAPHICS_EFFECT_PROPERTY_MAPPING* mapping) noexcept override {
        if (!propName || !index || !mapping) return E_POINTER;
        if (wcscmp(propName, L"BlurAmount") == 0) {
            *index = D2D1_GAUSSIANBLUR_PROP_STANDARD_DEVIATION;
            *mapping = ABI::Windows::Graphics::Effects::GRAPHICS_EFFECT_PROPERTY_MAPPING_DIRECT;
            return S_OK;
        }
        return E_INVALIDARG;
    }

    HRESULT __stdcall GetPropertyCount(UINT* count) noexcept override {
        if (!count) return E_POINTER;
        *count = 3;
        return S_OK;
    }

    HRESULT __stdcall GetProperty(UINT index, ABI::Windows::Foundation::IPropertyValue** value) noexcept override {
        if (!value) return E_POINTER;
        wf::IInspectable boxed{ nullptr };
        if (index == D2D1_GAUSSIANBLUR_PROP_STANDARD_DEVIATION) {
            boxed = wf::PropertyValue::CreateSingle(blurAmount);
        } else if (index == D2D1_GAUSSIANBLUR_PROP_OPTIMIZATION) {
            boxed = wf::PropertyValue::CreateUInt32(D2D1_GAUSSIANBLUR_OPTIMIZATION_SPEED);
        } else if (index == D2D1_GAUSSIANBLUR_PROP_BORDER_MODE) {
            boxed = wf::PropertyValue::CreateUInt32(D2D1_BORDER_MODE_HARD);
        } else {
            return E_INVALIDARG;
        }
        boxed.as<ABI::Windows::Foundation::IPropertyValue>().copy_to(value);
        return S_OK;
    }

    HRESULT __stdcall GetSource(UINT index, ABI::Windows::Graphics::Effects::IGraphicsEffectSource** src) noexcept override {
        if (!src || index != 0 || !source) return E_INVALIDARG;
        source.as<ABI::Windows::Graphics::Effects::IGraphicsEffectSource>().copy_to(src);
        return S_OK;
    }

    HRESULT __stdcall GetSourceCount(UINT* count) noexcept override {
        if (!count) return E_POINTER;
        *count = 1;
        return S_OK;
    }
};

} // namespace

CompEngine::~CompEngine() {
    Shutdown();
}

bool CompEngine::InitD2D() {
    D3D_FEATURE_LEVEL levels[] = {
        D3D_FEATURE_LEVEL_11_1,
        D3D_FEATURE_LEVEL_11_0,
        D3D_FEATURE_LEVEL_10_1,
        D3D_FEATURE_LEVEL_10_0
    };

    UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_SINGLETHREADED;
    HRESULT hr = D3D11CreateDevice(
        nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags,
        levels, ARRAYSIZE(levels), D3D11_SDK_VERSION,
        &d3dDevice_, nullptr, nullptr);
    if (FAILED(hr)) {
        hr = D3D11CreateDevice(
            nullptr, D3D_DRIVER_TYPE_WARP, nullptr, flags,
            levels, ARRAYSIZE(levels), D3D11_SDK_VERSION,
            &d3dDevice_, nullptr, nullptr);
    }
    if (FAILED(hr) || !d3dDevice_) return false;

    D2D1_FACTORY_OPTIONS fopts = {};
    hr = D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory1), &fopts,
                           reinterpret_cast<void**>(&d2dFactory_));
    if (FAILED(hr) || !d2dFactory_) return false;

    IDXGIDevice* dxgiDev = nullptr;
    hr = d3dDevice_->QueryInterface(IID_PPV_ARGS(&dxgiDev));
    if (FAILED(hr) || !dxgiDev) return false;

    hr = d2dFactory_->CreateDevice(dxgiDev, &d2dDevice_);
    dxgiDev->Release();
    return SUCCEEDED(hr) && d2dDevice_ != nullptr;
}

bool CompEngine::Init() {
    if (ready_) return true;

    try {
        DispatcherQueueOptions dqOpts{ sizeof(DispatcherQueueOptions), DQTYPE_THREAD_CURRENT, DQTAT_COM_NONE };
        HRESULT hr = CreateDispatcherQueueController(dqOpts, &dqController_);
        if (FAILED(hr)) return false;

        compositor_ = wuc::Compositor();
        if (!InitD2D()) return false;

        auto compInterop = compositor_.as<ABI::Windows::UI::Composition::ICompositorInterop>();
        ABI::Windows::UI::Composition::ICompositionGraphicsDevice* rawGfx = nullptr;
        hr = compInterop->CreateGraphicsDevice(d2dDevice_, &rawGfx);
        if (FAILED(hr) || !rawGfx) return false;

        winrt::attach_abi(graphicsDevice_, rawGfx);
        sharedBackdrop_ = compositor_.CreateHostBackdropBrush();
        ready_ = true;
        return true;
    } catch (...) {
        Shutdown();
        return false;
    }
}

void CompEngine::Shutdown() {
    ready_ = false;
    sharedBackdrop_ = nullptr;
    graphicsDevice_ = nullptr;
    compositor_ = nullptr;

    if (d2dDevice_) { d2dDevice_->Release(); d2dDevice_ = nullptr; }
    if (d2dFactory_) { d2dFactory_->Release(); d2dFactory_ = nullptr; }
    if (d3dDevice_) { d3dDevice_->Release(); d3dDevice_ = nullptr; }
    if (dqController_) { dqController_->Release(); dqController_ = nullptr; }
}

wucd::DesktopWindowTarget CompEngine::CreateDesktopTarget(HWND hwnd) {
    if (!ready_ || !hwnd) return nullptr;
    auto interop = compositor_.as<ABI::Windows::UI::Composition::Desktop::ICompositorDesktopInterop>();
    wucd::DesktopWindowTarget target{ nullptr };
    HRESULT hr = interop->CreateDesktopWindowTarget(
        hwnd,
        TRUE,
        reinterpret_cast<ABI::Windows::UI::Composition::Desktop::IDesktopWindowTarget**>(winrt::put_abi(target)));
    return SUCCEEDED(hr) ? target : nullptr;
}

wuc::CompositionBrush CompEngine::CreateHostGlassBrush(float blurRadius) {
    if (!ready_ || !sharedBackdrop_) return nullptr;
    try {
        auto blur = winrt::make<GaussianBlurEffect>();
        blur.as<GaussianBlurEffect>()->blurAmount = blurRadius;
        blur.as<GaussianBlurEffect>()->source = wuc::CompositionEffectSourceParameter(L"bg");

        auto factory = compositor_.CreateEffectFactory(blur);
        auto brush = factory.CreateBrush();
        brush.SetSourceParameter(L"bg", sharedBackdrop_);
        return brush;
    } catch (...) {
        return sharedBackdrop_;
    }
}

wuc::CompositionDrawingSurface CompEngine::CreateSurface(int width, int height) {
    if (!ready_ || width <= 0 || height <= 0) return nullptr;
    return graphicsDevice_.CreateDrawingSurface(
        { (float)width, (float)height },
        wgd::DirectXPixelFormat::B8G8R8A8UIntNormalized,
        wgd::DirectXAlphaMode::Premultiplied);
}

bool CompEngine::UploadDibToSurface(const wuc::CompositionDrawingSurface& surface,
                                    const void* pargbBits, int width, int height) {
    if (!surface || !pargbBits || width <= 0 || height <= 0) return false;

    auto interop = surface.as<ABI::Windows::UI::Composition::ICompositionDrawingSurfaceInterop>();
    ID2D1DeviceContext* dc = nullptr;
    POINT offset = {};
    HRESULT hr = interop->BeginDraw(nullptr, IID_PPV_ARGS(&dc), &offset);
    if (FAILED(hr) || !dc) return false;

    dc->SetTransform(D2D1::Matrix3x2F::Translation((float)offset.x, (float)offset.y));
    dc->Clear(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f));

    D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(
        D2D1_BITMAP_OPTIONS_NONE,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));

    ID2D1Bitmap1* bmp = nullptr;
    hr = dc->CreateBitmap(D2D1::SizeU((UINT32)width, (UINT32)height), pargbBits, (UINT32)(width * 4), &props, &bmp);
    if (SUCCEEDED(hr) && bmp) {
        dc->DrawBitmap(bmp, D2D1::RectF(0.0f, 0.0f, (float)width, (float)height));
        bmp->Release();
    }

    dc->Release();
    interop->EndDraw();
    return SUCCEEDED(hr);
}

void CompEngine::TrimGpuMemory() {
    if (!d3dDevice_) return;
    IDXGIDevice3* dxgi3 = nullptr;
    if (SUCCEEDED(d3dDevice_->QueryInterface(IID_PPV_ARGS(&dxgi3))) && dxgi3) {
        dxgi3->Trim();
        dxgi3->Release();
    }
}

} // namespace dg
