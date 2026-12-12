#include "settings_window.h"
#include "glass_helper.h"

#include <windowsx.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <commdlg.h>
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace dg {

namespace {

constexpr wchar_t kSettingsClass[] = L"DeskGlass_SettingsWindow";
constexpr int kWinW = 636;
constexpr int kWinH = 568;
constexpr int kSidebarW = 158;

// Palette — Modern Windows 11 Fluent Dark
constexpr COLORREF kColBg        = RGB(20, 23, 31);
constexpr COLORREF kColSidebar   = RGB(16, 19, 26);
constexpr COLORREF kColCard      = RGB(28, 32, 43);
constexpr COLORREF kColInputBg   = RGB(22, 26, 36);
constexpr COLORREF kColText      = RGB(241, 245, 249);
constexpr COLORREF kColTextMuted = RGB(148, 163, 184);
constexpr COLORREF kColAccent    = RGB(59, 130, 246);

enum WidgetId {
    WID_TAB_STYLE = 10,
    WID_TAB_LAYOUT = 11,
    WID_TAB_CATS = 12,

    WID_PRESET_0 = 100,
    WID_PRESET_1 = 101,
    WID_PRESET_2 = 102,
    WID_PRESET_3 = 103,
    WID_PRESET_4 = 104,

    WID_BLUR_0 = 110,
    WID_BLUR_1 = 111,
    WID_BLUR_2 = 112,
    WID_PICK_COLOR = 120,

    WID_SLD_OPACITY = 130,
    WID_SLD_BORDER = 131,
    WID_TOG_LIGHTTEXT = 140,
    WID_TOG_ROUNDED = 141,
    WID_TOG_THUMBS = 142,

    WID_SLD_COLLAPSED = 200,
    WID_SLD_ICONSIZE = 201,
    WID_SLD_COLS = 202,
    WID_SLD_DELAY = 203,
    WID_TOG_HIDENATIVE = 210,
    WID_TOG_ONTOP = 211,
    WID_TOG_HIDEEMPTY = 212,
    WID_TOG_AUTOSTART = 213,
    WID_ARR_RIGHT = 220,
    WID_ARR_BR = 221,
    WID_ARR_LEFT = 222,

    WID_BTN_ADD_CAT = 300,
    WID_CAT_DEL_BASE = 400
};

void AddRR(Gdiplus::GraphicsPath& p, float x, float y, float w, float h, float r) {
    if (r <= 0.5f) {
        p.AddRectangle(Gdiplus::RectF(x, y, w, h));
        return;
    }
    float d = std::min(r * 2.0f, std::min(w, h));
    p.AddArc(x, y, d, d, 180.0f, 90.0f);
    p.AddArc(x + w - d, y, d, d, 270.0f, 90.0f);
    p.AddArc(x + w - d, y + h - d, d, d, 0.0f, 90.0f);
    p.AddArc(x, y + h - d, d, d, 90.0f, 90.0f);
    p.CloseFigure();
}

Gdiplus::Color GpCol(BYTE a, COLORREF c) {
    return Gdiplus::Color(a, GetRValue(c), GetGValue(c), GetBValue(c));
}

} // namespace

SettingsWindow::~SettingsWindow() {
    Close();
}

bool SettingsWindow::RegisterWindowClass(HINSTANCE hInst) {
    WNDCLASSEXW wc = { sizeof(wc) };
    wc.lpfnWndProc = StaticWndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = kSettingsClass;
    return RegisterClassExW(&wc) != 0;
}

void SettingsWindow::Show(HINSTANCE hInst, HICON appIcon, const AppConfig& cfg, Callbacks cb) {
    cfg_ = cfg;
    cb_ = std::move(cb);

    if (IsOpen()) {
        RebuildLayout();
        InvalidateRect(hwnd_, nullptr, FALSE);
        ShowWindow(hwnd_, SW_RESTORE);
        SetForegroundWindow(hwnd_);
        return;
    }

    RECT wr = { 0, 0, kWinW, kWinH };
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    AdjustWindowRectEx(&wr, style, FALSE, 0);
    int fullW = wr.right - wr.left;
    int fullH = wr.bottom - wr.top;
    int sx = (GetSystemMetrics(SM_CXSCREEN) - fullW) / 2;
    int sy = (GetSystemMetrics(SM_CYSCREEN) - fullH) / 2;

    hwnd_ = CreateWindowExW(
        0, kSettingsClass, L"DeskGlass 设置",
        style | WS_CLIPCHILDREN,
        sx, sy, fullW, fullH,
        nullptr, nullptr, hInst, this);

    if (!hwnd_) return;

    // Seamless Windows 11 Dark Titlebar matching sidebar/canvas tone
    ApplyImmersiveDarkMode(hwnd_, true);
    constexpr DWORD kDwmwaCaptionColor = 35;
    COLORREF capCol = kColSidebar;
    DwmSetWindowAttribute(hwnd_, kDwmwaCaptionColor, &capCol, sizeof(capCol));
    constexpr DWORD kDwmwaCornerPref = 33;
    DWORD roundPref = 2;
    DwmSetWindowAttribute(hwnd_, kDwmwaCornerPref, &roundPref, sizeof(roundPref));

    if (appIcon) {
        SendMessageW(hwnd_, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(appIcon));
        SendMessageW(hwnd_, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(appIcon));
    }

    ShowWindow(hwnd_, SW_SHOW);
    UpdateWindow(hwnd_);
    SetForegroundWindow(hwnd_);
}

void SettingsWindow::Close() {
    if (hwnd_ && IsWindow(hwnd_)) {
        DestroyWindow(hwnd_);
    }
    hwnd_ = nullptr;
    ReleaseResources();
}

void SettingsWindow::InitResources() {
    auto mk = [](int px, int weight, const wchar_t* face = L"Microsoft YaHei UI") {
        return CreateFontW(-px, 0, 0, 0, weight, FALSE, FALSE, FALSE,
                           DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                           CLEARTYPE_NATURAL_QUALITY, DEFAULT_PITCH | FF_DONTCARE, face);
    };
    fLogo_    = mk(16, FW_BOLD);
    fSection_ = mk(14, FW_SEMIBOLD);
    fBold_    = mk(13, FW_SEMIBOLD);
    fBody_    = mk(13, FW_NORMAL);
    fSub_     = mk(12, FW_NORMAL);
    fSmall_   = mk(11, FW_NORMAL);
    darkInputBrush_ = CreateSolidBrush(kColInputBg);
}

void SettingsWindow::ReleaseResources() {
    if (dibDC_) {
        if (dibOld_) SelectObject(dibDC_, dibOld_);
        if (dibBmp_) DeleteObject(dibBmp_);
        DeleteDC(dibDC_);
        dibDC_ = nullptr; dibBmp_ = nullptr; dibOld_ = nullptr; dibBits_ = nullptr;
        dibW_ = dibH_ = 0;
    }
    auto del = [](auto& obj) { if (obj) { DeleteObject(obj); obj = nullptr; } };
    del(fLogo_); del(fSection_); del(fBold_); del(fBody_); del(fSub_); del(fSmall_);
    del(darkInputBrush_);
    edtCatName_ = nullptr;
    edtCatExts_ = nullptr;
}

void SettingsWindow::CreateInputControls() {
    HINSTANCE hi = GetModuleHandleW(nullptr);
    int cx = kSidebarW + 24;

    edtCatName_ = CreateWindowExW(
        0, L"EDIT", L"", WS_CHILD | ES_AUTOHSCROLL,
        cx + 18, 470, 128, 22, hwnd_, nullptr, hi, nullptr);
    edtCatExts_ = CreateWindowExW(
        0, L"EDIT", L"", WS_CHILD | ES_AUTOHSCROLL,
        cx + 168, 470, 156, 22, hwnd_, nullptr, hi, nullptr);

    SendMessageW(edtCatName_, WM_SETFONT, reinterpret_cast<WPARAM>(fBody_), TRUE);
    SendMessageW(edtCatExts_, WM_SETFONT, reinterpret_cast<WPARAM>(fBody_), TRUE);
    SendMessageW(edtCatName_, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"如：AI 工具"));
    SendMessageW(edtCatExts_, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"如：.psd;.ai"));
}

void SettingsWindow::UpdateInputVisibility() {
    int show = (activeTab_ == 2) ? SW_SHOW : SW_HIDE;
    if (edtCatName_) ShowWindow(edtCatName_, show);
    if (edtCatExts_) ShowWindow(edtCatExts_, show);
}

void SettingsWindow::RebuildLayout() {
    widgets_.clear();

    // Sidebar navigation tabs
    widgets_.push_back({ WidgetType::Tab, WID_TAB_STYLE,  { 12, 74, kSidebarW - 12, 112 }, 0, 0, 0, activeTab_ == 0, L"毛玻璃样式", L"" });
    widgets_.push_back({ WidgetType::Tab, WID_TAB_LAYOUT, { 12, 120, kSidebarW - 12, 158 }, 0, 0, 0, activeTab_ == 1, L"布局与交互", L"" });
    widgets_.push_back({ WidgetType::Tab, WID_TAB_CATS,   { 12, 166, kSidebarW - 12, 204 }, 0, 0, 0, activeTab_ == 2, L"图标分类管理", L"" });

    int cx = kSidebarW + 24;
    int cw = kWinW - cx - 22;

    if (activeTab_ == 0) {
        // Preset theme pills (5 across)
        struct PresetInfo { int id; const wchar_t* name; COLORREF col; };
        PresetInfo presets[5] = {
            { WID_PRESET_0, L"极夜黑", RGB(22, 26, 36) },
            { WID_PRESET_1, L"冰雪白", RGB(236, 242, 250) },
            { WID_PRESET_2, L"晴空蓝", RGB(20, 62, 102) },
            { WID_PRESET_3, L"极光紫", RGB(62, 34, 96) },
            { WID_PRESET_4, L"极简透", RGB(70, 82, 100) }
        };
        int gap = 8;
        int pw = (cw - 28 - gap * 4) / 5;
        for (int i = 0; i < 5; ++i) {
            int px = cx + 14 + i * (pw + gap);
            widgets_.push_back({ WidgetType::ThemePreset, presets[i].id, { px, 92, px + pw, 140 }, 0, 0, i, false, presets[i].name, L"", presets[i].col });
        }

        // Segmented Blur Mode selector
        const wchar_t* blurNames[3] = { L"亚克力强模糊", L"柔和模糊", L"半透明纯色" };
        int segW = (cw - 28 - 118) / 3;
        for (int i = 0; i < 3; ++i) {
            int sx = cx + 14 + i * segW;
            widgets_.push_back({ WidgetType::BlurSegment, WID_BLUR_0 + i, { sx, 184, sx + segW - 2, 214 }, 0, 0, i, (int)cfg_.blurMode == i, blurNames[i] });
        }
        // Custom Color Picker Pill
        widgets_.push_back({ WidgetType::ColorPicker, WID_PICK_COLOR, { cx + cw - 122, 184, cx + cw - 14, 214 }, 0, 0, 0, false, L"自定义底色", L"", RGB(cfg_.tintR, cfg_.tintG, cfg_.tintB) });

        // Sliders
        widgets_.push_back({ WidgetType::Slider, WID_SLD_OPACITY, { cx + 14, 240, cx + cw - 14, 280 }, 25, 240, cfg_.opacity, false, L"玻璃底色浓度", L"" });
        widgets_.push_back({ WidgetType::Slider, WID_SLD_BORDER,  { cx + 14, 294, cx + cw - 14, 334 }, 0, 220, cfg_.borderAlpha, false, L"边缘高光亮度", L"" });

        // Toggles in bottom card
        widgets_.push_back({ WidgetType::Toggle, WID_TOG_LIGHTTEXT, { cx + 14, 384, cx + cw - 14, 424 }, 0, 0, 0, cfg_.lightText, L"使用浅色文字", L"深色玻璃推荐开启，冰雪白主题自动切换深色字" });
        widgets_.push_back({ WidgetType::Toggle, WID_TOG_ROUNDED,   { cx + 14, 434, cx + cw - 14, 474 }, 0, 0, 0, cfg_.cornerRadius > 0, L"启用圆角毛玻璃", L"使用平滑大圆角卡片裁剪" });
        widgets_.push_back({ WidgetType::Toggle, WID_TOG_THUMBS,    { cx + 14, 484, cx + cw - 14, 524 }, 0, 0, 0, cfg_.showImageThumbnails, L"图片文件显示缩略图", L"PNG / JPG / WEBP 等图片直接预览原图" });
    } else if (activeTab_ == 1) {
        // Layout sliders card
        widgets_.push_back({ WidgetType::Slider, WID_SLD_COLLAPSED, { cx + 14, 68,  cx + cw - 14, 106 }, 60, 112, cfg_.collapsedSize, false, L"收纳单图标尺寸" });
        widgets_.push_back({ WidgetType::Slider, WID_SLD_ICONSIZE,  { cx + 14, 114, cx + cw - 14, 152 }, 32, 64,  cfg_.iconSize,      false, L"展开图标大小" });
        widgets_.push_back({ WidgetType::Slider, WID_SLD_COLS,      { cx + 14, 160, cx + cw - 14, 198 }, 3,  8,   cfg_.gridColumns,   false, L"每行显示列数" });
        widgets_.push_back({ WidgetType::Slider, WID_SLD_DELAY,     { cx + 14, 206, cx + cw - 14, 244 }, 20, 450, cfg_.expandDelayMs, false, L"悬停展开延迟" });

        // Quick dock buttons
        int bw = (cw - 28 - 16) / 3;
        widgets_.push_back({ WidgetType::ActionBtn, WID_ARR_RIGHT, { cx + 14,               280, cx + 14 + bw,             312 }, 0, 0, 0, cfg_.arrangePreset == 0, L"右侧竖排停靠" });
        widgets_.push_back({ WidgetType::ActionBtn, WID_ARR_BR,    { cx + 14 + bw + 8,      280, cx + 14 + bw * 2 + 8,     312 }, 0, 0, 1, cfg_.arrangePreset == 1, L"右下角横排" });
        widgets_.push_back({ WidgetType::ActionBtn, WID_ARR_LEFT,  { cx + 14 + bw * 2 + 16, 280, cx + cw - 14,             312 }, 0, 0, 2, cfg_.arrangePreset == 2, L"左侧竖排停靠" });

        // Behavior toggles card
        widgets_.push_back({ WidgetType::Toggle, WID_TOG_HIDENATIVE, { cx + 14, 344, cx + cw - 14, 384 }, 0, 0, 0, cfg_.hideNativeDesktopIcons, L"隐藏原生桌面图标", L"退出 DeskGlass 时会自动恢复，安全无损" });
        widgets_.push_back({ WidgetType::Toggle, WID_TOG_ONTOP,      { cx + 14, 392, cx + cw - 14, 432 }, 0, 0, 0, cfg_.alwaysOnTop,            L"始终置顶悬浮", L"关闭时默认贴合桌面底层，不遮挡工作窗口" });
        widgets_.push_back({ WidgetType::Toggle, WID_TOG_HIDEEMPTY,  { cx + 14, 440, cx + cw - 14, 480 }, 0, 0, 0, cfg_.hideEmptyCategories,    L"自动隐藏空分类", L"桌面暂无对应文件时自动隐藏该分类图标" });
        widgets_.push_back({ WidgetType::Toggle, WID_TOG_AUTOSTART,  { cx + 14, 488, cx + cw - 14, 528 }, 0, 0, 0, cfg_.autoStart,              L"开机自动启动", L"随 Windows 登录自动后台启动至右下角托盘" });
    } else if (activeTab_ == 2) {
        // Scrollable category rows delete buttons (for custom categories)
        int listTop = 66;
        int listBottom = 406;
        int rowH = 44;
        int maxScroll = std::max(0, (int)cfg_.categories.size() * rowH - (listBottom - listTop));
        catScrollY_ = std::clamp(catScrollY_, 0, maxScroll);

        for (size_t i = 0; i < cfg_.categories.size(); ++i) {
            if (cfg_.categories[i].builtin) continue;
            int ry = listTop + (int)i * rowH - catScrollY_;
            if (ry + rowH < listTop || ry > listBottom) continue;
            widgets_.push_back({ WidgetType::CatDeleteBtn, WID_CAT_DEL_BASE + (int)i,
                                 { cx + cw - 66, ry + 9, cx + cw - 14, ry + 35 }, 0, 0, (int)i, false, L"删除" });
        }

        // Add Category primary button
        widgets_.push_back({ WidgetType::ActionBtn, WID_BTN_ADD_CAT, { cx + cw - 86, 463, cx + cw - 12, 497 }, 0, 0, 0, true, L"+ 添加" });
    }

    UpdateInputVisibility();
}

void SettingsWindow::NotifyChanged(bool rescanNeeded) {
    RebuildLayout();
    InvalidateRect(hwnd_, nullptr, FALSE);
    if (cb_.onConfigChanged) {
        cb_.onConfigChanged(cfg_, rescanNeeded);
    }
}

void SettingsWindow::DrawTextCT(HDC dc, HFONT f, const std::wstring& txt, RECT rc, COLORREF col, UINT flags) {
    HGDIOBJ oldF = SelectObject(dc, f);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, col);
    DrawTextW(dc, txt.c_str(), (int)txt.size(), &rc, flags | DT_NOPREFIX);
    SelectObject(dc, oldF);
}

void SettingsWindow::DrawCard(Gdiplus::Graphics& g, float x, float y, float w, float h) {
    Gdiplus::GraphicsPath p;
    AddRR(p, x, y, w, h, 10.0f);
    Gdiplus::SolidBrush fill(GpCol(255, kColCard));
    g.FillPath(&fill, &p);
    Gdiplus::Pen rim(Gdiplus::Color(255, 42, 48, 64), 1.0f);
    g.DrawPath(&rim, &p);
}

void SettingsWindow::DrawSidebar(Gdiplus::Graphics& g, HDC dc, int h) {
    // Sidebar background
    Gdiplus::SolidBrush sb(GpCol(255, kColSidebar));
    g.FillRectangle(&sb, 0, 0, kSidebarW, h);
    Gdiplus::Pen sep(Gdiplus::Color(255, 34, 40, 54), 1.0f);
    g.DrawLine(&sep, (float)kSidebarW, 0.0f, (float)kSidebarW, (float)h);

    // Mini frosted glass brand mark
    Gdiplus::GraphicsPath lp;
    AddRR(lp, 18.0f, 18.0f, 30.0f, 30.0f, 8.0f);
    Gdiplus::LinearGradientBrush lg(Gdiplus::PointF(18, 18), Gdiplus::PointF(48, 48),
                                    Gdiplus::Color(255, 56, 189, 248), Gdiplus::Color(255, 59, 130, 246));
    g.FillPath(&lg, &lp);
    Gdiplus::SolidBrush dotBr(Gdiplus::Color(235, 255, 255, 255));
    float tiles[4][2] = { {24, 24}, {35, 24}, {24, 35}, {35, 35} };
    for (auto& t : tiles) {
        Gdiplus::GraphicsPath tp;
        AddRR(tp, t[0], t[1], 7.0f, 7.0f, 2.0f);
        g.FillPath(&dotBr, &tp);
    }

    // Tab pills
    for (int i = 0; i < (int)widgets_.size(); ++i) {
        const auto& w = widgets_[i];
        if (w.type != WidgetType::Tab) continue;
        bool hov = (i == hoverWidgetIdx_);
        if (w.checked || hov) {
            Gdiplus::GraphicsPath tp;
            AddRR(tp, (float)w.rc.left, (float)w.rc.top, (float)(w.rc.right - w.rc.left), (float)(w.rc.bottom - w.rc.top), 8.0f);
            Gdiplus::SolidBrush tb(w.checked ? Gdiplus::Color(42, 59, 130, 246) : Gdiplus::Color(255, 26, 30, 42));
            g.FillPath(&tb, &tp);
        }
        if (w.checked) {
            Gdiplus::GraphicsPath ind;
            AddRR(ind, (float)w.rc.left + 2.0f, (float)w.rc.top + 9.0f, 3.5f, 20.0f, 2.0f);
            Gdiplus::SolidBrush ib(GpCol(255, kColAccent));
            g.FillPath(&ib, &ind);
        }
    }

    // Live sync status pill at bottom of sidebar
    Gdiplus::GraphicsPath stp;
    AddRR(stp, 14.0f, (float)(h - 52), (float)(kSidebarW - 28), 34.0f, 8.0f);
    Gdiplus::SolidBrush stb(Gdiplus::Color(255, 22, 34, 32));
    g.FillPath(&stb, &stp);
    Gdiplus::SolidBrush dotG(Gdiplus::Color(255, 52, 211, 153));
    g.FillEllipse(&dotG, 26.0f, (float)(h - 39), 8.0f, 8.0f);

    // Text pass on sidebar (ClearType!)
    DrawTextCT(dc, fLogo_, L"DeskGlass", { 56, 16, kSidebarW - 8, 36 }, kColText, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    DrawTextCT(dc, fSmall_, L"GPU 实时毛玻璃", { 56, 35, kSidebarW - 8, 52 }, kColTextMuted, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    for (const auto& w : widgets_) {
        if (w.type != WidgetType::Tab) continue;
        RECT tr = { w.rc.left + 16, w.rc.top, w.rc.right - 8, w.rc.bottom };
        DrawTextCT(dc, w.checked ? fBold_ : fBody_, w.label, tr, w.checked ? RGB(147, 197, 253) : kColText,
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    }

    DrawTextCT(dc, fSmall_, L"所有修改实时生效", { 40, h - 52, kSidebarW - 14, h - 18 }, RGB(110, 231, 183),
               DT_LEFT | DT_VCENTER | DT_SINGLELINE);
}

void SettingsWindow::DrawContent(Gdiplus::Graphics& g, HDC dc, int /*w*/, int /*h*/) {
    int cx = kSidebarW + 24;
    int cw = kWinW - cx - 22;

    // Section cards background
    if (activeTab_ == 0) {
        DrawCard(g, (float)cx, 54.0f, (float)cw, 102.0f);  // Theme presets
        DrawCard(g, (float)cx, 168.0f, (float)cw, 192.0f); // Material & sliders
        DrawCard(g, (float)cx, 372.0f, (float)cw, 166.0f); // Toggles
    } else if (activeTab_ == 1) {
        DrawCard(g, (float)cx, 54.0f, (float)cw, 206.0f);  // Sliders
        DrawCard(g, (float)cx, 270.0f, (float)cw, 54.0f);  // Dock buttons
        DrawCard(g, (float)cx, 334.0f, (float)cw, 204.0f); // Behavior toggles
    } else if (activeTab_ == 2) {
        DrawCard(g, (float)cx, 54.0f, (float)cw, 366.0f);  // Category list
        DrawCard(g, (float)cx, 432.0f, (float)cw, 84.0f);  // Add new category
        // Dark border frames around input controls
        Gdiplus::GraphicsPath ip1, ip2;
        AddRR(ip1, (float)(cx + 12), 463.0f, 140.0f, 34.0f, 7.0f);
        AddRR(ip2, (float)(cx + 162), 463.0f, 168.0f, 34.0f, 7.0f);
        Gdiplus::SolidBrush ib(GpCol(255, kColInputBg));
        Gdiplus::Pen ipen(Gdiplus::Color(255, 56, 66, 88), 1.0f);
        g.FillPath(&ib, &ip1); g.DrawPath(&ipen, &ip1);
        g.FillPath(&ib, &ip2); g.DrawPath(&ipen, &ip2);

        // Category rows inside clipped card
        int listTop = 66, listBottom = 406, rowH = 44;
        g.SetClip(Gdiplus::Rect(cx + 2, listTop, cw - 4, listBottom - listTop));
        for (size_t i = 0; i < cfg_.categories.size(); ++i) {
            int ry = listTop + (int)i * rowH - catScrollY_;
            if (ry + rowH < listTop || ry > listBottom) continue;
            if (i > 0) {
                Gdiplus::Pen lp(Gdiplus::Color(255, 38, 44, 58), 1.0f);
                g.DrawLine(&lp, (float)(cx + 14), (float)ry, (float)(cx + cw - 14), (float)ry);
            }
            Gdiplus::SolidBrush dot(cfg_.categories[i].builtin ? Gdiplus::Color(255, 96, 165, 250) : Gdiplus::Color(255, 52, 211, 153));
            g.FillEllipse(&dot, (float)(cx + 16), (float)(ry + 18), 8.0f, 8.0f);
        }
        g.ResetClip();
    }

    // Draw all interactive custom widgets (shapes first!)
    for (int i = 0; i < (int)widgets_.size(); ++i) {
        const auto& wd = widgets_[i];
        if (wd.type == WidgetType::Tab) continue;
        bool hov = (i == hoverWidgetIdx_);
        float x = (float)wd.rc.left, y = (float)wd.rc.top;
        float ww = (float)(wd.rc.right - wd.rc.left), hh = (float)(wd.rc.bottom - wd.rc.top);

        if (wd.type == WidgetType::ThemePreset) {
            Gdiplus::GraphicsPath p;
            AddRR(p, x, y, ww, hh, 8.0f);
            Gdiplus::SolidBrush bg(hov ? Gdiplus::Color(255, 42, 48, 66) : Gdiplus::Color(255, 34, 39, 53));
            g.FillPath(&bg, &p);
            Gdiplus::Pen rim(hov ? GpCol(255, kColAccent) : Gdiplus::Color(255, 52, 60, 80), 1.0f);
            g.DrawPath(&rim, &p);
            // Circular color swatch
            float swSz = 18.0f;
            float sx = x + (ww - swSz) * 0.5f;
            float sy = y + 7.0f;
            Gdiplus::SolidBrush swb(GpCol(255, wd.swatchColor));
            g.FillEllipse(&swb, sx, sy, swSz, swSz);
            Gdiplus::Pen swr(Gdiplus::Color(180, 255, 255, 255), 1.2f);
            g.DrawEllipse(&swr, sx, sy, swSz, swSz);
        } else if (wd.type == WidgetType::BlurSegment) {
            Gdiplus::GraphicsPath p;
            AddRR(p, x, y, ww, hh, 7.0f);
            Gdiplus::SolidBrush bg(wd.checked ? GpCol(255, kColAccent) : (hov ? Gdiplus::Color(255, 42, 48, 65) : Gdiplus::Color(255, 22, 26, 36)));
            g.FillPath(&bg, &p);
        } else if (wd.type == WidgetType::ColorPicker) {
            Gdiplus::GraphicsPath p;
            AddRR(p, x, y, ww, hh, 7.0f);
            Gdiplus::SolidBrush bg(hov ? Gdiplus::Color(255, 45, 52, 70) : Gdiplus::Color(255, 35, 41, 56));
            g.FillPath(&bg, &p);
            Gdiplus::Pen rim(Gdiplus::Color(255, 62, 72, 96), 1.0f);
            g.DrawPath(&rim, &p);
            Gdiplus::SolidBrush sw(GpCol(255, wd.swatchColor));
            g.FillEllipse(&sw, x + 9.0f, y + 7.0f, 16.0f, 16.0f);
            Gdiplus::Pen swr(Gdiplus::Color(200, 255, 255, 255), 1.1f);
            g.DrawEllipse(&swr, x + 9.0f, y + 7.0f, 16.0f, 16.0f);
        } else if (wd.type == WidgetType::Slider) {
            float trackL = x + 108.0f;
            float trackR = x + ww - 54.0f;
            float trackY = y + hh * 0.5f;
            float trackW = std::max(20.0f, trackR - trackL);
            float t = (wd.maxVal > wd.minVal) ? std::clamp((float)(wd.value - wd.minVal) / (float)(wd.maxVal - wd.minVal), 0.0f, 1.0f) : 0.0f;

            // Track background
            Gdiplus::GraphicsPath trBg;
            AddRR(trBg, trackL, trackY - 2.5f, trackW, 5.0f, 2.5f);
            Gdiplus::SolidBrush tbb(Gdiplus::Color(255, 46, 54, 72));
            g.FillPath(&tbb, &trBg);

            // Active filled bar
            float fillW = std::max(5.0f, trackW * t);
            Gdiplus::GraphicsPath trFill;
            AddRR(trFill, trackL, trackY - 2.5f, fillW, 5.0f, 2.5f);
            Gdiplus::SolidBrush tfb(GpCol(255, kColAccent));
            g.FillPath(&tfb, &trFill);

            // Smooth Fluent thumb
            float thumbX = trackL + trackW * t;
            float thumbR = (hov || i == draggingSliderIdx_) ? 8.0f : 6.8f;
            Gdiplus::SolidBrush outerTh(Gdiplus::Color(255, 255, 255, 255));
            g.FillEllipse(&outerTh, thumbX - thumbR, trackY - thumbR, thumbR * 2.0f, thumbR * 2.0f);
            Gdiplus::SolidBrush innerTh(GpCol(255, kColAccent));
            g.FillEllipse(&innerTh, thumbX - 3.6f, trackY - 3.6f, 7.2f, 7.2f);
        } else if (wd.type == WidgetType::Toggle) {
            float swW = 40.0f, swH = 22.0f;
            float sx = x + ww - swW;
            float sy = y + (hh - swH) * 0.5f;
            Gdiplus::GraphicsPath cap;
            AddRR(cap, sx, sy, swW, swH, swH * 0.5f);
            Gdiplus::SolidBrush cb(wd.checked ? GpCol(255, kColAccent) : (hov ? Gdiplus::Color(255, 62, 70, 92) : Gdiplus::Color(255, 48, 56, 74)));
            g.FillPath(&cb, &cap);

            float kr = 7.5f;
            float kx = wd.checked ? (sx + swW - 11.0f) : (sx + 11.0f);
            float ky = sy + swH * 0.5f;
            Gdiplus::SolidBrush kb(Gdiplus::Color(255, 255, 255, 255));
            g.FillEllipse(&kb, kx - kr, ky - kr, kr * 2.0f, kr * 2.0f);
        } else if (wd.type == WidgetType::ActionBtn) {
            Gdiplus::GraphicsPath p;
            AddRR(p, x, y, ww, hh, 7.0f);
            bool primary = (wd.id == WID_BTN_ADD_CAT || wd.checked);
            Gdiplus::SolidBrush bg(primary
                ? (hov ? Gdiplus::Color(255, 79, 146, 252) : GpCol(255, kColAccent))
                : (hov ? Gdiplus::Color(255, 45, 52, 70) : Gdiplus::Color(255, 35, 41, 56)));
            g.FillPath(&bg, &p);
        } else if (wd.type == WidgetType::CatDeleteBtn) {
            Gdiplus::GraphicsPath p;
            AddRR(p, x, y, ww, hh, 6.0f);
            Gdiplus::SolidBrush bg(hov ? Gdiplus::Color(255, 220, 38, 38) : Gdiplus::Color(60, 239, 68, 68));
            g.FillPath(&bg, &p);
        }
    }

    // ---------- ClearType Text Pass ----------
    const wchar_t* pageTitles[3] = { L"透明毛玻璃样式", L"布局与交互行为", L"桌面图标分类管理" };
    DrawTextCT(dc, fLogo_, pageTitles[activeTab_], { cx, 16, cx + cw, 44 }, kColText, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    if (activeTab_ == 0) {
        DrawTextCT(dc, fSub_, L"快捷主题预设（点击即刻切换）", { cx + 14, 62, cx + cw - 14, 84 }, kColTextMuted, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    } else if (activeTab_ == 2) {
        DrawTextCT(dc, fSmall_, L"新分类名称", { cx + 14, 441, cx + 150, 458 }, kColTextMuted, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        DrawTextCT(dc, fSmall_, L"匹配文件后缀（分号分隔）", { cx + 164, 441, cx + 335, 458 }, kColTextMuted, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

        int saved = SaveDC(dc);
        IntersectClipRect(dc, cx + 2, 66, cx + cw - 2, 406);
        int listTop = 66, rowH = 44;
        for (size_t i = 0; i < cfg_.categories.size(); ++i) {
            int ry = listTop + (int)i * rowH - catScrollY_;
            if (ry + rowH < 66 || ry > 406) continue;
            const auto& cat = cfg_.categories[i];
            DrawTextCT(dc, fBold_, cat.name, { cx + 32, ry + 5, cx + 150, ry + 24 }, kColText, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            std::wstring ruleTxt = cat.matchFolders ? L"匹配桌面文件夹" : (cat.extensions == L"*" ? L"兜底收纳其余文件" : cat.extensions);
            DrawTextCT(dc, fSmall_, ruleTxt, { cx + 32, ry + 23, cx + cw - 74, ry + 40 }, kColTextMuted, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            if (cat.builtin) {
                DrawTextCT(dc, fSmall_, L"内置", { cx + cw - 58, ry + 10, cx + cw - 16, ry + 34 }, RGB(100, 116, 139), DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            }
        }
        RestoreDC(dc, saved);
    }

    for (const auto& wd : widgets_) {
        if (wd.type == WidgetType::Tab) continue;
        if (wd.type == WidgetType::ThemePreset) {
            RECT tr = { wd.rc.left, wd.rc.top + 26, wd.rc.right, wd.rc.bottom - 2 };
            DrawTextCT(dc, fSmall_, wd.label, tr, kColText, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        } else if (wd.type == WidgetType::BlurSegment) {
            DrawTextCT(dc, wd.checked ? fBold_ : fSub_, wd.label, wd.rc, wd.checked ? RGB(255, 255, 255) : kColTextMuted, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        } else if (wd.type == WidgetType::ColorPicker) {
            RECT tr = { wd.rc.left + 30, wd.rc.top, wd.rc.right - 6, wd.rc.bottom };
            DrawTextCT(dc, fSub_, wd.label, tr, kColText, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        } else if (wd.type == WidgetType::Slider) {
            RECT lr = { wd.rc.left, wd.rc.top, wd.rc.left + 104, wd.rc.bottom };
            DrawTextCT(dc, fBody_, wd.label, lr, kColText, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            std::wstring valStr;
            if (wd.id == WID_SLD_OPACITY || wd.id == WID_SLD_BORDER) valStr = std::to_wstring((int)std::lround(wd.value * 100.0 / 255.0)) + L"%";
            else if (wd.id == WID_SLD_COLS) valStr = std::to_wstring(wd.value) + L" 列";
            else if (wd.id == WID_SLD_DELAY) valStr = std::to_wstring(wd.value) + L"ms";
            else valStr = std::to_wstring(wd.value) + L"px";
            RECT vr = { wd.rc.right - 50, wd.rc.top, wd.rc.right, wd.rc.bottom };
            DrawTextCT(dc, fBold_, valStr, vr, RGB(147, 197, 253), DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        } else if (wd.type == WidgetType::Toggle) {
            RECT lr = { wd.rc.left, wd.rc.top + 2, wd.rc.right - 52, wd.rc.top + 22 };
            RECT sr = { wd.rc.left, wd.rc.top + 22, wd.rc.right - 52, wd.rc.bottom };
            DrawTextCT(dc, fBody_, wd.label, lr, kColText, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            DrawTextCT(dc, fSmall_, wd.sublabel, sr, kColTextMuted, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        } else if (wd.type == WidgetType::ActionBtn) {
            DrawTextCT(dc, fSub_, wd.label, wd.rc, RGB(255, 255, 255), DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        } else if (wd.type == WidgetType::CatDeleteBtn) {
            DrawTextCT(dc, fSmall_, wd.label, wd.rc, RGB(254, 202, 202), DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
    }
}

void SettingsWindow::Paint(HDC hdc) {
    RECT rc = {};
    GetClientRect(hwnd_, &rc);
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0) return;

    if (!dibDC_ || dibW_ != w || dibH_ != h) {
        if (dibDC_) {
            if (dibOld_) SelectObject(dibDC_, dibOld_);
            if (dibBmp_) DeleteObject(dibBmp_);
            DeleteDC(dibDC_);
        }
        BITMAPINFO bi = {};
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = w;
        bi.bmiHeader.biHeight = -h;
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        dibDC_ = CreateCompatibleDC(hdc);
        dibBmp_ = CreateDIBSection(dibDC_, &bi, DIB_RGB_COLORS, &dibBits_, nullptr, 0);
        dibOld_ = SelectObject(dibDC_, dibBmp_);
        dibW_ = w; dibH_ = h;
    }

    {
        Gdiplus::Graphics g(dibDC_);
        g.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
        g.Clear(GpCol(255, kColBg));
        DrawSidebar(g, dibDC_, h);
        DrawContent(g, dibDC_, w, h);
    }

    BitBlt(hdc, 0, 0, w, h, dibDC_, 0, 0, SRCCOPY);
}

int SettingsWindow::HitTestWidget(POINT pt) const {
    for (int i = 0; i < (int)widgets_.size(); ++i) {
        if (PtInRect(&widgets_[i].rc, pt)) return i;
    }
    return -1;
}

void SettingsWindow::ApplySliderFromX(const Widget& wd, int mouseX) {
    int trackL = wd.rc.left + 108;
    int trackR = wd.rc.right - 54;
    if (trackR <= trackL) return;
    double t = std::clamp((double)(mouseX - trackL) / (double)(trackR - trackL), 0.0, 1.0);
    int newVal = (int)std::lround(wd.minVal + t * (wd.maxVal - wd.minVal));

    bool changed = false;
    switch (wd.id) {
        case WID_SLD_OPACITY:   if (cfg_.opacity != newVal) { cfg_.opacity = newVal; changed = true; } break;
        case WID_SLD_BORDER:    if (cfg_.borderAlpha != newVal) { cfg_.borderAlpha = newVal; changed = true; } break;
        case WID_SLD_COLLAPSED: if (cfg_.collapsedSize != newVal) { cfg_.collapsedSize = newVal; changed = true; } break;
        case WID_SLD_ICONSIZE:  if (cfg_.iconSize != newVal) { cfg_.iconSize = newVal; changed = true; } break;
        case WID_SLD_COLS:      if (cfg_.gridColumns != newVal) { cfg_.gridColumns = newVal; changed = true; } break;
        case WID_SLD_DELAY:     if (cfg_.expandDelayMs != newVal) { cfg_.expandDelayMs = newVal; changed = true; } break;
        default: break;
    }
    if (changed) NotifyChanged(false);
}

void SettingsWindow::OnMouseMove(POINT pt) {
    if (!trackingMouse_) {
        TRACKMOUSEEVENT tme = { sizeof(tme), TME_LEAVE, hwnd_, 0 };
        TrackMouseEvent(&tme);
        trackingMouse_ = true;
    }
    if (draggingSliderIdx_ >= 0 && draggingSliderIdx_ < (int)widgets_.size()) {
        ApplySliderFromX(widgets_[draggingSliderIdx_], pt.x);
        return;
    }
    int hit = HitTestWidget(pt);
    if (hit != hoverWidgetIdx_) {
        hoverWidgetIdx_ = hit;
        SetCursor(LoadCursorW(nullptr, hit >= 0 ? IDC_HAND : IDC_ARROW));
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void SettingsWindow::OnLButtonDown(POINT pt) {
    int hit = HitTestWidget(pt);
    if (hit < 0) return;
    const Widget wd = widgets_[hit];

    if (wd.type == WidgetType::Tab) {
        activeTab_ = wd.id - WID_TAB_STYLE;
        hoverWidgetIdx_ = -1;
        RebuildLayout();
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }
    if (wd.type == WidgetType::ThemePreset) {
        cfg_.ApplyThemePreset(wd.value);
        NotifyChanged(false);
        return;
    }
    if (wd.type == WidgetType::BlurSegment) {
        cfg_.blurMode = (BlurMode)wd.value;
        NotifyChanged(false);
        return;
    }
    if (wd.type == WidgetType::ColorPicker) {
        static COLORREF customCols[16] = {};
        CHOOSECOLORW cc = { sizeof(cc) };
        cc.hwndOwner = hwnd_;
        cc.lpCustColors = customCols;
        cc.rgbResult = RGB(cfg_.tintR, cfg_.tintG, cfg_.tintB);
        cc.Flags = CC_FULLOPEN | CC_RGBINIT;
        if (ChooseColorW(&cc)) {
            cfg_.tintR = GetRValue(cc.rgbResult);
            cfg_.tintG = GetGValue(cc.rgbResult);
            cfg_.tintB = GetBValue(cc.rgbResult);
            double lum = 0.299 * cfg_.tintR + 0.587 * cfg_.tintG + 0.114 * cfg_.tintB;
            cfg_.lightText = (lum < 145.0);
            cfg_.textR = cfg_.lightText ? 245 : 22;
            cfg_.textG = cfg_.lightText ? 248 : 26;
            cfg_.textB = cfg_.lightText ? 255 : 38;
            NotifyChanged(false);
        }
        return;
    }
    if (wd.type == WidgetType::Slider) {
        draggingSliderIdx_ = hit;
        SetCapture(hwnd_);
        ApplySliderFromX(wd, pt.x);
        return;
    }
    if (wd.type == WidgetType::Toggle) {
        switch (wd.id) {
            case WID_TOG_LIGHTTEXT:
                cfg_.lightText = !cfg_.lightText;
                cfg_.textR = cfg_.lightText ? 245 : 22;
                cfg_.textG = cfg_.lightText ? 248 : 26;
                cfg_.textB = cfg_.lightText ? 255 : 38;
                NotifyChanged(false);
                break;
            case WID_TOG_ROUNDED:
                cfg_.cornerRadius = (cfg_.cornerRadius > 0) ? 0 : 16;
                NotifyChanged(false);
                break;
            case WID_TOG_THUMBS:
                cfg_.showImageThumbnails = !cfg_.showImageThumbnails;
                NotifyChanged(true);
                break;
            case WID_TOG_HIDENATIVE:
                cfg_.hideNativeDesktopIcons = !cfg_.hideNativeDesktopIcons;
                NotifyChanged(false);
                break;
            case WID_TOG_ONTOP:
                cfg_.alwaysOnTop = !cfg_.alwaysOnTop;
                NotifyChanged(false);
                break;
            case WID_TOG_HIDEEMPTY:
                cfg_.hideEmptyCategories = !cfg_.hideEmptyCategories;
                NotifyChanged(true);
                break;
            case WID_TOG_AUTOSTART:
                cfg_.autoStart = !cfg_.autoStart;
                SetAutoStartEnabled(cfg_.autoStart);
                NotifyChanged(false);
                break;
            default: break;
        }
        return;
    }
    if (wd.type == WidgetType::ActionBtn) {
        if (wd.id == WID_ARR_RIGHT || wd.id == WID_ARR_BR || wd.id == WID_ARR_LEFT) {
            cfg_.arrangePreset = wd.value;
            if (cb_.onAutoArrange) cb_.onAutoArrange(wd.value);
            RebuildLayout();
            InvalidateRect(hwnd_, nullptr, FALSE);
        } else if (wd.id == WID_BTN_ADD_CAT) {
            wchar_t nameBuf[64] = {}, extBuf[256] = {};
            GetWindowTextW(edtCatName_, nameBuf, 64);
            GetWindowTextW(edtCatExts_, extBuf, 256);
            std::wstring cname = nameBuf;
            if (cname.empty()) {
                MessageBoxW(hwnd_, L"请输入新分类名称。", L"DeskGlass", MB_ICONINFORMATION);
                return;
            }
            CategoryConfig nc;
            nc.id = L"custom_" + std::to_wstring(GetTickCount64());
            nc.name = cname;
            nc.extensions = extBuf;
            nc.builtin = false;
            auto it = std::find_if(cfg_.categories.begin(), cfg_.categories.end(),
                                   [](const CategoryConfig& c) { return c.extensions == L"*"; });
            cfg_.categories.insert(it, std::move(nc));
            SetWindowTextW(edtCatName_, L"");
            SetWindowTextW(edtCatExts_, L"");
            NotifyChanged(true);
        }
        return;
    }
    if (wd.type == WidgetType::CatDeleteBtn) {
        int idx = wd.value;
        if (idx >= 0 && idx < (int)cfg_.categories.size() && !cfg_.categories[idx].builtin) {
            std::wstring delId = cfg_.categories[idx].id;
            cfg_.categories.erase(cfg_.categories.begin() + idx);
            for (auto it = cfg_.manualOverrides.begin(); it != cfg_.manualOverrides.end();) {
                if (it->second == delId) it = cfg_.manualOverrides.erase(it);
                else ++it;
            }
            NotifyChanged(true);
        }
    }
}

void SettingsWindow::OnLButtonUp() {
    if (draggingSliderIdx_ >= 0) {
        draggingSliderIdx_ = -1;
        ReleaseCapture();
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void SettingsWindow::OnMouseWheel(int delta) {
    if (activeTab_ != 2) return;
    int maxScroll = std::max(0, (int)cfg_.categories.size() * 44 - (406 - 66));
    if (maxScroll <= 0) return;
    catScrollY_ = std::clamp(catScrollY_ - (delta / WHEEL_DELTA) * 44, 0, maxScroll);
    RebuildLayout();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

LRESULT CALLBACK SettingsWindow::StaticWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    SettingsWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        self = reinterpret_cast<SettingsWindow*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<SettingsWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    return self ? self->WndProc(msg, wp, lp) : DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT SettingsWindow::WndProc(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_CREATE:
            InitResources();
            CreateInputControls();
            RebuildLayout();
            return 0;

        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT: {
            PAINTSTRUCT ps = {};
            HDC hdc = BeginPaint(hwnd_, &ps);
            Paint(hdc);
            EndPaint(hwnd_, &ps);
            return 0;
        }

        case WM_CTLCOLOREDIT: {
            HDC hdc = reinterpret_cast<HDC>(wp);
            SetTextColor(hdc, kColText);
            SetBkColor(hdc, kColInputBg);
            return reinterpret_cast<LRESULT>(darkInputBrush_);
        }

        case WM_MOUSEMOVE:
            OnMouseMove({ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) });
            return 0;

        case WM_MOUSELEAVE:
            trackingMouse_ = false;
            if (hoverWidgetIdx_ != -1) {
                hoverWidgetIdx_ = -1;
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;

        case WM_LBUTTONDOWN:
            OnLButtonDown({ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) });
            return 0;

        case WM_LBUTTONUP:
            OnLButtonUp();
            return 0;

        case WM_MOUSEWHEEL:
            OnMouseWheel(GET_WHEEL_DELTA_WPARAM(wp));
            return 0;

        case WM_CAPTURECHANGED:
            draggingSliderIdx_ = -1;
            return 0;

        case WM_DESTROY:
            hwnd_ = nullptr;
            ReleaseResources();
            return 0;

        default:
            return DefWindowProcW(hwnd_, msg, wp, lp);
    }
}

} // namespace dg
