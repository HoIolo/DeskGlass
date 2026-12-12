#include "icon_cache.h"
#include "config.h"

#include <shellapi.h>
#include <shobjidl.h>
#include <commoncontrols.h>
#include <commctrl.h>
#include <objbase.h>
#include <vector>
#include <algorithm>

namespace dg {

namespace {

bool IsImageExtension(const std::wstring& path) {
    size_t dot = path.find_last_of(L'.');
    if (dot == std::wstring::npos) return false;
    std::wstring ext = ToLowerW(path.substr(dot));
    static const wchar_t* kExts[] = {
        L".png", L".jpg", L".jpeg", L".bmp", L".gif", L".webp", L".tif", L".tiff", L".ico", L".heic", L".avif"
    };
    for (auto* e : kExts) {
        if (ext == e) return true;
    }
    return false;
}

} // namespace

IconCache::~IconCache() {
    CancelPreload();
}

void IconCache::CancelPreload() {
    cancelPreload_.store(true);
    if (preloadThread_.joinable()) {
        preloadThread_.join();
    }
}

void IconCache::Clear() {
    CancelPreload();
    std::lock_guard<std::mutex> lock(mtx_);
    cache_.clear();
}

void IconCache::Remove(const std::wstring& fullPath) {
    std::lock_guard<std::mutex> lock(mtx_);
    cache_.erase(ToLowerW(fullPath));
}

void IconCache::PreloadAsync(std::vector<std::wstring> fullPaths, int cacheSize, bool allowThumbnail) {
    CancelPreload();
    if (fullPaths.empty()) return;

    cancelPreload_.store(false);
    preloadThread_ = std::thread([this, paths = std::move(fullPaths), cacheSize, allowThumbnail]() {
        HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        for (const auto& p : paths) {
            if (cancelPreload_.load()) break;
            GetIcon(p, cacheSize, allowThumbnail);
        }
        if (SUCCEEDED(hr)) CoUninitialize();
    });
}

std::shared_ptr<Gdiplus::Bitmap> IconCache::GetIcon(const std::wstring& fullPath, int cacheSize, bool allowThumbnail) {
    std::wstring key = ToLowerW(fullPath);
    {
        std::lock_guard<std::mutex> lock(mtx_);
        auto it = cache_.find(key);
        if (it != cache_.end() && it->second.size == cacheSize && it->second.isThumb == allowThumbnail) {
            return it->second.bmp;
        }
    }

    // Load outside lock so UI thread never stalls behind background preload
    auto bmp = LoadIconBitmap(fullPath, cacheSize, allowThumbnail);
    if (!bmp) return nullptr;

    std::lock_guard<std::mutex> lock(mtx_);
    if (cache_.size() > 320) {
        cache_.clear();
    }
    cache_[key] = Entry{ bmp, cacheSize, allowThumbnail };
    return bmp;
}

std::shared_ptr<Gdiplus::Bitmap> IconCache::ConvertHBitmapToPARGB(HBITMAP hBmp, int targetSize) {
    if (!hBmp) return nullptr;

    BITMAP bm = {};
    if (!GetObjectW(hBmp, sizeof(bm), &bm) || bm.bmWidth <= 0 || bm.bmHeight <= 0) {
        return nullptr;
    }

    int w = bm.bmWidth;
    int h = bm.bmHeight;

    BITMAPINFO bi = {};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    std::vector<DWORD> pixels((size_t)w * (size_t)h, 0);
    HDC hdc = GetDC(nullptr);
    int res = GetDIBits(hdc, hBmp, 0, h, pixels.data(), &bi, DIB_RGB_COLORS);
    ReleaseDC(nullptr, hdc);
    if (res == 0) return nullptr;

    bool hasAlpha = false;
    bool exceedsAlpha = false;
    for (DWORD px : pixels) {
        BYTE a = (BYTE)(px >> 24);
        BYTE r = (BYTE)((px >> 16) & 0xFF);
        BYTE g = (BYTE)((px >> 8) & 0xFF);
        BYTE b = (BYTE)(px & 0xFF);
        if (a != 0) hasAlpha = true;
        if (r > a || g > a || b > a) exceedsAlpha = true;
    }
    if (!hasAlpha) {
        for (DWORD& px : pixels) px |= 0xFF000000u;
        exceedsAlpha = false;
    }

    Gdiplus::PixelFormat srcFmt = exceedsAlpha ? PixelFormat32bppARGB : PixelFormat32bppPARGB;
    auto src = std::make_unique<Gdiplus::Bitmap>(w, h, srcFmt);
    Gdiplus::Rect rc(0, 0, w, h);
    Gdiplus::BitmapData bd = {};
    if (src->LockBits(&rc, Gdiplus::ImageLockModeWrite, srcFmt, &bd) == Gdiplus::Ok) {
        for (int y = 0; y < h; ++y) {
            memcpy((BYTE*)bd.Scan0 + y * bd.Stride, pixels.data() + (size_t)y * w, (size_t)w * 4);
        }
        src->UnlockBits(&bd);
    }

    auto dst = std::make_shared<Gdiplus::Bitmap>(targetSize, targetSize, PixelFormat32bppPARGB);
    Gdiplus::Graphics g(dst.get());
    g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
    g.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
    g.Clear(Gdiplus::Color(0, 0, 0, 0));

    float scale = std::min((float)targetSize / (float)w, (float)targetSize / (float)h);
    float dw = w * scale;
    float dh = h * scale;
    float dx = (targetSize - dw) * 0.5f;
    float dy = (targetSize - dh) * 0.5f;
    g.DrawImage(src.get(), dx, dy, dw, dh);
    return dst;
}

std::shared_ptr<Gdiplus::Bitmap> IconCache::ConvertHIconToPARGB(HICON hIcon, int targetSize) {
    if (!hIcon) return nullptr;

    ICONINFO ii = {};
    if (!GetIconInfo(hIcon, &ii)) return nullptr;

    BITMAP bm = {};
    bool ok = (ii.hbmColor && GetObjectW(ii.hbmColor, sizeof(bm), &bm) > 0);
    int w = ok ? bm.bmWidth : targetSize;
    int h = ok ? bm.bmHeight : targetSize;
    if (w <= 0) w = targetSize;
    if (h <= 0) h = targetSize;

    BITMAPINFO bi = {};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    std::vector<DWORD> colorBits((size_t)w * (size_t)h, 0);
    std::vector<DWORD> maskBits((size_t)w * (size_t)h, 0);

    HDC hdc = GetDC(nullptr);
    bool gotColor = ii.hbmColor && (GetDIBits(hdc, ii.hbmColor, 0, h, colorBits.data(), &bi, DIB_RGB_COLORS) != 0);
    bool gotMask = ii.hbmMask && (GetDIBits(hdc, ii.hbmMask, 0, h, maskBits.data(), &bi, DIB_RGB_COLORS) != 0);
    ReleaseDC(nullptr, hdc);

    if (ii.hbmColor) DeleteObject(ii.hbmColor);
    if (ii.hbmMask) DeleteObject(ii.hbmMask);

    if (!gotColor) {
        void* bits = nullptr;
        HDC memDC = CreateCompatibleDC(nullptr);
        HBITMAP hDib = CreateDIBSection(memDC, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
        HGDIOBJ old = SelectObject(memDC, hDib);
        memset(bits, 0, (size_t)w * (size_t)h * 4);
        DrawIconEx(memDC, 0, 0, hIcon, w, h, 0, nullptr, DI_NORMAL);
        memcpy(colorBits.data(), bits, (size_t)w * (size_t)h * 4);
        SelectObject(memDC, old);
        DeleteObject(hDib);
        DeleteDC(memDC);
    } else {
        bool hasAlpha = false;
        for (DWORD px : colorBits) {
            if ((px >> 24) != 0) { hasAlpha = true; break; }
        }
        if (!hasAlpha && gotMask) {
            for (size_t i = 0; i < colorBits.size(); ++i) {
                bool transparent = ((maskBits[i] & 0x00FFFFFFu) != 0);
                colorBits[i] = transparent ? 0 : (colorBits[i] | 0xFF000000u);
            }
        }
    }

    auto src = std::make_unique<Gdiplus::Bitmap>(w, h, PixelFormat32bppARGB);
    Gdiplus::Rect rc(0, 0, w, h);
    Gdiplus::BitmapData bd = {};
    if (src->LockBits(&rc, Gdiplus::ImageLockModeWrite, PixelFormat32bppARGB, &bd) == Gdiplus::Ok) {
        for (int y = 0; y < h; ++y) {
            memcpy((BYTE*)bd.Scan0 + y * bd.Stride, colorBits.data() + (size_t)y * w, (size_t)w * 4);
        }
        src->UnlockBits(&bd);
    }

    auto dst = std::make_shared<Gdiplus::Bitmap>(targetSize, targetSize, PixelFormat32bppPARGB);
    Gdiplus::Graphics g(dst.get());
    g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
    g.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
    g.Clear(Gdiplus::Color(0, 0, 0, 0));
    g.DrawImage(src.get(), 0, 0, targetSize, targetSize);
    return dst;
}

std::shared_ptr<Gdiplus::Bitmap> IconCache::LoadIconBitmap(const std::wstring& fullPath, int targetSize, bool allowThumbnail) {
    IShellItemImageFactory* factory = nullptr;
    if (SUCCEEDED(SHCreateItemFromParsingName(fullPath.c_str(), nullptr, IID_PPV_ARGS(&factory))) && factory) {
        SIZE sz = { targetSize, targetSize };
        HBITMAP hBmp = nullptr;
        SIIGBF flags = (allowThumbnail && IsImageExtension(fullPath))
                           ? (SIIGBF_RESIZETOFIT | SIIGBF_BIGGERSIZEOK)
                           : (SIIGBF_ICONONLY | SIIGBF_BIGGERSIZEOK);
        HRESULT hr = factory->GetImage(sz, flags, &hBmp);
        factory->Release();
        if (SUCCEEDED(hr) && hBmp) {
            auto bmp = ConvertHBitmapToPARGB(hBmp, targetSize);
            DeleteObject(hBmp);
            if (bmp) return bmp;
        }
    }

    SHFILEINFOW sfi = {};
    DWORD_PTR res = SHGetFileInfoW(fullPath.c_str(), 0, &sfi, sizeof(sfi), SHGFI_SYSICONINDEX);
    if (res != 0) {
        IImageList* pImgList = nullptr;
        if (SUCCEEDED(SHGetImageList(SHIL_EXTRALARGE, IID_PPV_ARGS(&pImgList))) && pImgList) {
            HICON hIcon = nullptr;
            HRESULT hr = pImgList->GetIcon(sfi.iIcon, ILD_TRANSPARENT | ILD_IMAGE, &hIcon);
            pImgList->Release();
            if (SUCCEEDED(hr) && hIcon) {
                auto bmp = ConvertHIconToPARGB(hIcon, targetSize);
                DestroyIcon(hIcon);
                if (bmp) return bmp;
            }
        }
    }

    SHFILEINFOW sfi2 = {};
    if (SHGetFileInfoW(fullPath.c_str(), 0, &sfi2, sizeof(sfi2), SHGFI_ICON | SHGFI_LARGEICON) && sfi2.hIcon) {
        auto bmp = ConvertHIconToPARGB(sfi2.hIcon, targetSize);
        DestroyIcon(sfi2.hIcon);
        return bmp;
    }

    return nullptr;
}

} // namespace dg
