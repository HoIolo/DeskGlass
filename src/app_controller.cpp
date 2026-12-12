#include "app_controller.h"
#include "glass_helper.h"

#include <algorithm>

namespace dg {

namespace {
constexpr wchar_t kHostWndClass[] = L"DeskGlass_HostWindow";
constexpr UINT_PTR kTimerIdleTrim = 9001;
}

AppController::~AppController() {
    Shutdown();
}

bool AppController::Init(HINSTANCE hInst) {
    hInst_ = hInst;
    wmTaskbarCreated_ = RegisterWindowMessageW(L"TaskbarCreated");

    WNDCLASSEXW wc = { sizeof(wc) };
    wc.lpfnWndProc = HostWndProc;
    wc.hInstance = hInst_;
    wc.lpszClassName = kHostWndClass;
    RegisterClassExW(&wc);

    CategoryWindow::RegisterWindowClass(hInst_);
    SettingsWindow::RegisterWindowClass(hInst_);

    hostHwnd_ = CreateWindowExW(0, kHostWndClass, L"DeskGlassHost", WS_OVERLAPPED,
                                0, 0, 0, 0, nullptr, nullptr, hInst_, this);
    if (!hostHwnd_) return false;

    if (!compEngine_.Init()) return false;

    LoadConfig(cfg_);

    // Apply saved native desktop icon hide setting (safely restored on exit)
    if (cfg_.hideNativeDesktopIcons) {
        if (AreNativeDesktopIconsVisible()) {
            SetNativeDesktopIconsVisible(false);
            hidNativeIconsByUs_ = true;
        }
    }

    // Initialize system tray icon in bottom-right notification area
    TrayManager::Callbacks tcb;
    tcb.onToggleWidgetsVisible = [this]() { ToggleWidgetsVisible(); };
    tcb.onToggleNativeIcons = [this]() { ToggleNativeDesktopIcons(); };
    tcb.onRefresh = [this]() { RefreshDesktop(); };
    tcb.onAutoArrange = [this](int preset) {
        cfg_.arrangePreset = preset;
        ComputeDefaultPositions(preset, true);
        SaveConfig(cfg_);
        RebuildOrUpdateWindows(false);
    };
    tcb.onOpenSettings = [this]() { OpenSettings(); };
    tcb.onToggleAutoStart = [this]() {
        cfg_.autoStart = !cfg_.autoStart;
        SetAutoStartEnabled(cfg_.autoStart);
        SaveConfig(cfg_);
    };
    tcb.onExit = [this]() { PostQuitMessage(0); };
    tcb.isWidgetsVisible = [this]() { return widgetsVisible_; };
    tcb.getConfig = [this]() -> const AppConfig& { return cfg_; };
    tray_.Init(hostHwnd_, std::move(tcb));

    RefreshDesktop();
    scanner_.StartWatching(hostHwnd_);

    // Trim working set right after initial paint settles so memory footprint stays minimal
    SetTimer(hostHwnd_, kTimerIdleTrim, 1800, nullptr);
    return true;
}

int AppController::RunMessageLoop() {
    MSG msg = {};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return (int)msg.wParam;
}

void AppController::Shutdown() {
    scanner_.StopWatching();
    iconCache_.CancelPreload();
    settings_.Close();

    for (auto& [id, win] : windows_) {
        if (win) win->Destroy();
    }
    windows_.clear();

    compEngine_.Shutdown();
    tray_.Destroy();

    // Always restore native desktop icons if DeskGlass hid them
    if (hidNativeIconsByUs_) {
        SetNativeDesktopIconsVisible(true);
        hidNativeIconsByUs_ = false;
    }

    if (hostHwnd_) {
        DestroyWindow(hostHwnd_);
        hostHwnd_ = nullptr;
    }
}

void AppController::RefreshDesktop() {
    allItems_ = scanner_.Scan(cfg_);
    ComputeDefaultPositions(cfg_.arrangePreset, false);
    RebuildOrUpdateWindows(false);

    // Pre-warm all desktop icons on a short-lived background thread so expanding 40+ apps is instant
    std::vector<std::wstring> paths;
    paths.reserve(allItems_.size());
    for (const auto& it : allItems_) paths.push_back(it.fullPath);
    iconCache_.PreloadAsync(std::move(paths), std::max(48, cfg_.iconSize), cfg_.showImageThumbnails);

    SetTimer(hostHwnd_, kTimerIdleTrim, 2200, nullptr);
}

void AppController::ComputeDefaultPositions(int arrangePreset, bool overrideCustom) {
    RECT wa = {};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);

    int tileW = cfg_.collapsedSize;
    int tileH = cfg_.collapsedSize + 22;
    int gap = 14;
    int margin = 18;

    // Count active categories to compute clean anchor coordinates
    std::vector<size_t> activeIndices;
    for (size_t i = 0; i < cfg_.categories.size(); ++i) {
        const auto& cat = cfg_.categories[i];
        bool hasItems = std::any_of(allItems_.begin(), allItems_.end(),
                                    [&](const DesktopItem& it) { return it.categoryId == cat.id; });
        if (!cfg_.hideEmptyCategories || hasItems || cat.pinned) {
            activeIndices.push_back(i);
        }
    }

    int slot = 0;
    for (size_t idx : activeIndices) {
        auto& cat = cfg_.categories[idx];
        if (!overrideCustom && cat.hasCustomPos) {
            // Ensure saved position stays visible inside current work area
            cat.posX = std::clamp(cat.posX, (int)wa.left + 4, std::max((int)wa.left + 4, (int)wa.right - tileW - 4));
            cat.posY = std::clamp(cat.posY, (int)wa.top + 4, std::max((int)wa.top + 4, (int)wa.bottom - tileH - 4));
            ++slot;
            continue;
        }

        int x = wa.right - margin - tileW;
        int y = wa.top + margin;

        if (arrangePreset == 0) {
            // Right-edge neat vertical column (wraps leftward if many categories)
            int maxPerCol = std::max(1, (int)((wa.bottom - wa.top - margin * 2 + gap) / (tileH + gap)));
            int col = slot / maxPerCol;
            int row = slot % maxPerCol;
            x = wa.right - margin - tileW - col * (tileW + gap);
            y = wa.bottom - margin - tileH - row * (tileH + gap);
        } else if (arrangePreset == 1) {
            // Bottom-Right horizontal row right above the taskbar tray
            int maxPerRow = std::max(1, (int)((wa.right - wa.left - margin * 2 + gap) / (tileW + gap)));
            int row = slot / maxPerRow;
            int col = slot % maxPerRow;
            x = wa.right - margin - tileW - col * (tileW + gap);
            y = wa.bottom - margin - tileH - row * (tileH + gap);
        } else {
            // Left-edge vertical column
            int maxPerCol = std::max(1, (int)((wa.bottom - wa.top - margin * 2 + gap) / (tileH + gap)));
            int col = slot / maxPerCol;
            int row = slot % maxPerCol;
            x = wa.left + margin + col * (tileW + gap);
            y = wa.top + margin + row * (tileH + gap);
        }

        cat.posX = std::clamp(x, (int)wa.left + 4, std::max((int)wa.left + 4, (int)wa.right - tileW - 4));
        cat.posY = std::clamp(y, (int)wa.top + 4, std::max((int)wa.top + 4, (int)wa.bottom - tileH - 4));
        if (overrideCustom) cat.hasCustomPos = false;
        ++slot;
    }
}

void AppController::RebuildOrUpdateWindows(bool forceRecreate) {
    if (forceRecreate) {
        for (auto& [id, w] : windows_) {
            if (w) w->Destroy();
        }
        windows_.clear();
    }

    // Group desktop items by category ID
    std::unordered_map<std::wstring, std::vector<DesktopItem>> grouped;
    for (const auto& item : allItems_) {
        grouped[item.categoryId].push_back(item);
    }

    std::unordered_map<std::wstring, bool> keepIds;
    for (const auto& cat : cfg_.categories) {
        auto& vec = grouped[cat.id];
        bool shouldShow = !cfg_.hideEmptyCategories || !vec.empty() || cat.pinned;
        if (!shouldShow) continue;
        keepIds[cat.id] = true;

        auto it = windows_.find(cat.id);
        if (it == windows_.end()) {
            CategoryWindow::HostCallbacks hcb;
            hcb.onBeforeExpand = [this](const std::wstring& openingCatId) {
                for (auto& [otherId, otherWin] : windows_) {
                    if (otherId != openingCatId && otherWin && otherWin->IsExpanded() && !otherWin->IsPinned()) {
                        otherWin->CollapseNow();
                    }
                }
            };
            hcb.onPositionChanged = [this](const std::wstring& cid, int x, int y) {
                for (auto& c : cfg_.categories) {
                    if (c.id == cid) {
                        c.posX = x;
                        c.posY = y;
                        c.hasCustomPos = true;
                        break;
                    }
                }
                SaveConfig(cfg_);
            };
            hcb.onPinnedChanged = [this](const std::wstring& cid, bool pinned) {
                for (auto& c : cfg_.categories) {
                    if (c.id == cid) { c.pinned = pinned; break; }
                }
                SaveConfig(cfg_);
            };
            hcb.onMoveItemsToCategory = [this](const std::vector<std::wstring>& names, const std::wstring& targetId) {
                MoveItemsToCategory(names, targetId);
            };
            hcb.onRequestRefresh = [this]() { RefreshDesktop(); };
            hcb.onRequestOpenSettings = [this]() { OpenSettings(); };
            hcb.onRequestToggleNativeIcons = [this]() { ToggleNativeDesktopIcons(); };
            hcb.onRequestExit = [this]() { PostQuitMessage(0); };
            hcb.getUserDesktopPath = [this]() { return scanner_.GetUserDesktopPath(); };
            hcb.getAllCategories = [this]() -> const std::vector<CategoryConfig>& { return cfg_.categories; };

            auto win = std::make_unique<CategoryWindow>(cat.id, &compEngine_, &iconCache_, &cfg_, std::move(hcb));
            win->SetCategoryMeta(cat.name, cat.pinned);
            win->SetItems(vec);
            win->SetVisible(widgetsVisible_);
            win->Create(hInst_, cat.posX, cat.posY);
            windows_[cat.id] = std::move(win);
        } else {
            auto& win = it->second;
            win->SetCategoryMeta(cat.name, cat.pinned);
            win->SetItems(vec);
            win->SetCollapsedPosition(cat.posX, cat.posY, true);
            win->ApplyConfig(cfg_);
            win->SetVisible(widgetsVisible_);
        }
    }

    // Remove windows for categories that were deleted or became hidden
    for (auto it = windows_.begin(); it != windows_.end();) {
        if (keepIds.find(it->first) == keepIds.end()) {
            it->second->Destroy();
            it = windows_.erase(it);
        } else {
            ++it;
        }
    }
}

void AppController::ApplyConfigLive(const AppConfig& newCfg, bool rescanNeeded) {
    bool zModeChanged = (cfg_.alwaysOnTop != newCfg.alwaysOnTop);
    bool nativeHideChanged = (cfg_.hideNativeDesktopIcons != newCfg.hideNativeDesktopIcons);
    bool thumbChanged = (cfg_.showImageThumbnails != newCfg.showImageThumbnails ||
                         cfg_.iconSize != newCfg.iconSize);

    cfg_ = newCfg;
    SaveConfig(cfg_);

    if (thumbChanged) {
        iconCache_.Clear();
    }

    if (nativeHideChanged) {
        if (cfg_.hideNativeDesktopIcons) {
            if (AreNativeDesktopIconsVisible()) {
                SetNativeDesktopIconsVisible(false);
                hidNativeIconsByUs_ = true;
            }
        } else {
            SetNativeDesktopIconsVisible(true);
            hidNativeIconsByUs_ = false;
        }
    }

    if (rescanNeeded) {
        allItems_ = scanner_.Scan(cfg_);
        ComputeDefaultPositions(cfg_.arrangePreset, false);
    }

    RebuildOrUpdateWindows(zModeChanged);
}

void AppController::ToggleWidgetsVisible() {
    widgetsVisible_ = !widgetsVisible_;
    for (auto& [id, win] : windows_) {
        if (win) win->SetVisible(widgetsVisible_);
    }
}

void AppController::ToggleNativeDesktopIcons() {
    cfg_.hideNativeDesktopIcons = !cfg_.hideNativeDesktopIcons;
    if (cfg_.hideNativeDesktopIcons) {
        if (AreNativeDesktopIconsVisible()) {
            SetNativeDesktopIconsVisible(false);
            hidNativeIconsByUs_ = true;
        }
    } else {
        SetNativeDesktopIconsVisible(true);
        hidNativeIconsByUs_ = false;
    }
    SaveConfig(cfg_);
}

void AppController::OpenSettings() {
    SettingsWindow::Callbacks scb;
    scb.onConfigChanged = [this](const AppConfig& updated, bool rescan) {
        ApplyConfigLive(updated, rescan);
    };
    scb.onAutoArrange = [this](int preset) {
        cfg_.arrangePreset = preset;
        ComputeDefaultPositions(preset, true);
        SaveConfig(cfg_);
        RebuildOrUpdateWindows(false);
    };
    settings_.Show(hInst_, tray_.GetAppIcon(), cfg_, std::move(scb));
}

void AppController::MoveItemsToCategory(const std::vector<std::wstring>& fileNames, const std::wstring& targetCatId) {
    for (const auto& fn : fileNames) {
        cfg_.manualOverrides[ToLowerW(fn)] = targetCatId;
    }
    SaveConfig(cfg_);
    RefreshDesktop();
}

LRESULT CALLBACK AppController::HostWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    AppController* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        self = reinterpret_cast<AppController*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hostHwnd_ = hwnd;
    } else {
        self = reinterpret_cast<AppController*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    return self ? self->HandleHostMsg(msg, wp, lp) : DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT AppController::HandleHostMsg(UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == wmTaskbarCreated_ && wmTaskbarCreated_ != 0) {
        tray_.RestoreIcon();
        return 0;
    }

    switch (msg) {
        case WM_APP_TRAY:
            tray_.HandleTrayMessage(lp);
            return 0;

        case WM_APP_DESKTOP_CHANGED:
            RefreshDesktop();
            SetTimer(hostHwnd_, kTimerIdleTrim, 1500, nullptr);
            return 0;

        case WM_TIMER:
            if (wp == kTimerIdleTrim) {
                KillTimer(hostHwnd_, kTimerIdleTrim);
                compEngine_.TrimGpuMemory();
                TrimWorkingSet();
            }
            return 0;

        case WM_DISPLAYCHANGE:
            ComputeDefaultPositions(cfg_.arrangePreset, false);
            RebuildOrUpdateWindows(false);
            return 0;

        case WM_QUERYENDSESSION:
            SaveConfig(cfg_);
            if (hidNativeIconsByUs_) {
                SetNativeDesktopIconsVisible(true);
                hidNativeIconsByUs_ = false;
            }
            return TRUE;

        default:
            return DefWindowProcW(hostHwnd_, msg, wp, lp);
    }
}

} // namespace dg
