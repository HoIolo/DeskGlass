#pragma once

#include <windows.h>
#include <functional>
#include "config.h"

namespace dg {

class SettingsWindow {
public:
    struct Callbacks {
        std::function<void(const AppConfig& newCfg, bool rescanNeeded)> onConfigChanged;
        std::function<void(int arrangePreset)> onAutoArrange;
    };

    SettingsWindow() = default;
    ~SettingsWindow();

    void Show(HINSTANCE hInst, HICON appIcon, const AppConfig& cfg, Callbacks cb);
    void Close();
    bool IsOpen() const { return hwnd_ != nullptr && IsWindow(hwnd_); }

    static bool RegisterWindowClass(HINSTANCE hInst);

private:
    static LRESULT CALLBACK StaticWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT WndProc(UINT msg, WPARAM wp, LPARAM lp);

    void CreateControls();
    void SyncControlsFromConfig();
    void UpdateValueLabels();
    void NotifyChanged(bool rescanNeeded);
    void RefreshCategoryList();

    HWND hwnd_ = nullptr;
    HFONT font_ = nullptr;
    HFONT boldFont_ = nullptr;
    AppConfig cfg_;
    Callbacks cb_;
    bool syncing_ = false;

    // Controls
    HWND cmbBlur_ = nullptr;
    HWND sldOpacity_ = nullptr;
    HWND lblOpacityVal_ = nullptr;
    HWND sldBorder_ = nullptr;
    HWND lblBorderVal_ = nullptr;
    HWND sldCollapsed_ = nullptr;
    HWND lblCollapsedVal_ = nullptr;
    HWND sldIconSize_ = nullptr;
    HWND lblIconSizeVal_ = nullptr;
    HWND sldCols_ = nullptr;
    HWND lblColsVal_ = nullptr;
    HWND sldExpandDelay_ = nullptr;
    HWND lblExpandDelayVal_ = nullptr;

    HWND chkLightText_ = nullptr;
    HWND chkRounded_ = nullptr;
    HWND chkAlwaysOnTop_ = nullptr;
    HWND chkHideEmpty_ = nullptr;
    HWND chkHideNative_ = nullptr;
    HWND chkThumbs_ = nullptr;
    HWND chkAutoStart_ = nullptr;

    HWND lstCategories_ = nullptr;
    HWND edtCatName_ = nullptr;
    HWND edtCatExts_ = nullptr;
};

} // namespace dg
