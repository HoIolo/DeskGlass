#pragma once

#include <windows.h>
#include <string>
#include <vector>
#include <atomic>
#include <thread>
#include "config.h"

namespace dg {

constexpr UINT WM_APP_DESKTOP_CHANGED = WM_APP + 10;

struct DesktopItem {
    std::wstring fullPath;      // Absolute path on disk
    std::wstring fileName;      // File name with extension (used as key)
    std::wstring displayName;   // Clean display name (strips .lnk / .url like native Desktop)
    std::wstring extension;     // Lowercase extension including dot, e.g. ".lnk"
    std::wstring categoryId;    // Assigned category ID
    bool isDirectory = false;
    bool isPublicDesktop = false;
};

class DesktopScanner {
public:
    DesktopScanner();
    ~DesktopScanner();

    std::wstring GetUserDesktopPath() const { return userDesktop_; }
    std::wstring GetPublicDesktopPath() const { return publicDesktop_; }

    // Scans both User Desktop and Public Desktop and classifies all items according to cfg
    std::vector<DesktopItem> Scan(const AppConfig& cfg) const;

    // Classifies a single file/folder
    std::wstring ClassifyItem(const DesktopItem& item, const AppConfig& cfg) const;

    // Starts low-overhead ReadDirectoryChangesW background watcher
    void StartWatching(HWND notifyHwnd);
    void StopWatching();

private:
    void ScanDirectory(const std::wstring& dir, bool isPublic, const AppConfig& cfg,
                       std::vector<DesktopItem>& out) const;
    void WatchThreadProc(HWND notifyHwnd);

    std::wstring userDesktop_;
    std::wstring publicDesktop_;

    std::atomic<bool> watching_{ false };
    HANDLE stopEvent_ = nullptr;
    std::thread watchThread_;
};

} // namespace dg
