#pragma once

#include <windows.h>
#include <shellapi.h>
#include <functional>
#include "config.h"

namespace dg {

constexpr UINT WM_APP_TRAY = WM_APP + 1;

class TrayManager {
public:
    struct Callbacks {
        std::function<void()> onToggleWidgetsVisible;
        std::function<void()> onToggleNativeIcons;
        std::function<void()> onRefresh;
        std::function<void(int preset)> onAutoArrange;
        std::function<void()> onOpenSettings;
        std::function<void()> onToggleAutoStart;
        std::function<void()> onExit;
        std::function<bool()> isWidgetsVisible;
        std::function<const AppConfig&()> getConfig;
    };

    TrayManager() = default;
    ~TrayManager();

    bool Init(HWND ownerHwnd, Callbacks callbacks);
    void Destroy();
    void RestoreIcon(); // Handles Explorer restart (TaskbarCreated)

    void HandleTrayMessage(LPARAM lp);
    HICON GetAppIcon() const { return hIcon_; }

private:
    HICON CreateGlassTrayIcon();
    void ShowContextMenu();

    HWND hwnd_ = nullptr;
    HICON hIcon_ = nullptr;
    bool added_ = false;
    Callbacks cb_;
    NOTIFYICONDATAW nid_ = {};
};

} // namespace dg
