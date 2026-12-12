#pragma once

#include <windows.h>
#include <memory>
#include <unordered_map>
#include <vector>
#include "config.h"
#include "comp_engine.h"
#include "icon_cache.h"
#include "desktop_scanner.h"
#include "category_window.h"
#include "tray_manager.h"
#include "settings_window.h"

namespace dg {

class AppController {
public:
    AppController() = default;
    ~AppController();

    bool Init(HINSTANCE hInst);
    int RunMessageLoop();
    void Shutdown();

private:
    static LRESULT CALLBACK HostWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT HandleHostMsg(UINT msg, WPARAM wp, LPARAM lp);

    void RefreshDesktop();
    void RebuildOrUpdateWindows(bool forceRecreate = false);
    void ComputeDefaultPositions(int arrangePreset, bool overrideCustom);
    void ApplyConfigLive(const AppConfig& newCfg, bool rescanNeeded);
    void ToggleWidgetsVisible();
    void ToggleNativeDesktopIcons();
    void OpenSettings();
    void MoveItemsToCategory(const std::vector<std::wstring>& fileNames, const std::wstring& targetCatId);

    HINSTANCE hInst_ = nullptr;
    HWND hostHwnd_ = nullptr;
    UINT wmTaskbarCreated_ = 0;

    AppConfig cfg_;
    CompEngine compEngine_;
    IconCache iconCache_;
    DesktopScanner scanner_;
    TrayManager tray_;
    SettingsWindow settings_;

    bool widgetsVisible_ = true;
    bool hidNativeIconsByUs_ = false;

    std::vector<DesktopItem> allItems_;
    std::unordered_map<std::wstring, std::unique_ptr<CategoryWindow>> windows_;
};

} // namespace dg
