#pragma once

#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>
#include <string>
#include <vector>
#include <memory>
#include <mutex>
#include <atomic>
#include <thread>
#include <unordered_map>

namespace dg {

// Thread-safe, ultra-lightweight icon & thumbnail cache converting native Shell icons
// to 32bpp premultiplied ARGB Gdiplus::Bitmap for instant, zero-stutter rendering.
class IconCache {
public:
    IconCache() = default;
    ~IconCache();

    // Returns a thread-safe cached bitmap (always cached at consistent cacheSize to avoid thrashing)
    std::shared_ptr<Gdiplus::Bitmap> GetIcon(const std::wstring& fullPath, int cacheSize, bool allowThumbnail);

    // Pre-warms all desktop icons on a short-lived background COM thread so first hover expand is instant
    void PreloadAsync(std::vector<std::wstring> fullPaths, int cacheSize, bool allowThumbnail);
    void CancelPreload();

    void Clear();
    void Remove(const std::wstring& fullPath);

private:
    struct Entry {
        std::shared_ptr<Gdiplus::Bitmap> bmp;
        int size = 0;
        bool isThumb = false;
    };

    std::shared_ptr<Gdiplus::Bitmap> LoadIconBitmap(const std::wstring& fullPath, int targetSize, bool allowThumbnail);
    std::shared_ptr<Gdiplus::Bitmap> ConvertHIconToPARGB(HICON hIcon, int targetSize);
    std::shared_ptr<Gdiplus::Bitmap> ConvertHBitmapToPARGB(HBITMAP hBmp, int targetSize);

    std::mutex mtx_;
    std::unordered_map<std::wstring, Entry> cache_;

    std::atomic<bool> cancelPreload_{ false };
    std::thread preloadThread_;
};

} // namespace dg
