#pragma once

#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>
#include <string>
#include <vector>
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
    enum class WidgetType {
        Tab,
        ThemePreset,
        BlurSegment,
        ColorPicker,
        Slider,
        Toggle,
        ActionBtn,
        CatDeleteBtn
    };

    struct Widget {
        WidgetType type;
        int id = 0;
        RECT rc = {};
        int minVal = 0;
        int maxVal = 100;
        int value = 0;
        bool checked = false;
        std::wstring label;
        std::wstring sublabel;
        COLORREF swatchColor = 0;
    };

    static LRESULT CALLBACK StaticWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT WndProc(UINT msg, WPARAM wp, LPARAM lp);

    void InitResources();
    void ReleaseResources();
    void CreateInputControls();
    void UpdateInputVisibility();
    void RebuildLayout();
    void NotifyChanged(bool rescanNeeded);

    void Paint(HDC hdc);
    void DrawSidebar(Gdiplus::Graphics& g, HDC dc, int h);
    void DrawCard(Gdiplus::Graphics& g, float x, float y, float w, float h);
    void DrawContent(Gdiplus::Graphics& g, HDC dc, int w, int h);
    void DrawTextCT(HDC dc, HFONT f, const std::wstring& txt, RECT rc, COLORREF col, UINT flags);

    void OnMouseMove(POINT pt);
    void OnLButtonDown(POINT pt);
    void OnLButtonUp();
    void OnMouseWheel(int delta);
    void ApplySliderFromX(const Widget& w, int mouseX);
    int HitTestWidget(POINT pt) const;

    HWND hwnd_ = nullptr;
    AppConfig cfg_;
    Callbacks cb_;

    int activeTab_ = 0; // 0 = 外观样式, 1 = 布局交互, 2 = 分类管理
    int hoverWidgetIdx_ = -1;
    int draggingSliderIdx_ = -1;
    int catScrollY_ = 0;
    bool trackingMouse_ = false;

    std::vector<Widget> widgets_;

    // Modern dark-styled inputs (shown only on Tab 2: 分类管理)
    HWND edtCatName_ = nullptr;
    HWND edtCatExts_ = nullptr;
    HBRUSH darkInputBrush_ = nullptr;

    // Fonts
    HFONT fLogo_ = nullptr;
    HFONT fSection_ = nullptr;
    HFONT fBody_ = nullptr;
    HFONT fSub_ = nullptr;
    HFONT fSmall_ = nullptr;
    HFONT fBold_ = nullptr;

    // Double-buffer DIB
    HDC dibDC_ = nullptr;
    HBITMAP dibBmp_ = nullptr;
    HGDIOBJ dibOld_ = nullptr;
    void* dibBits_ = nullptr;
    int dibW_ = 0;
    int dibH_ = 0;
};

} // namespace dg
