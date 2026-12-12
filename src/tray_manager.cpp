#include "tray_manager.h"

#include <objidl.h>
#include <gdiplus.h>

namespace dg {

namespace {

void AddRoundRect(Gdiplus::GraphicsPath& p, float x, float y, float w, float h, float r) {
    float d = r * 2.0f;
    p.AddArc(x, y, d, d, 180.0f, 90.0f);
    p.AddArc(x + w - d, y, d, d, 270.0f, 90.0f);
    p.AddArc(x + w - d, y + h - d, d, d, 0.0f, 90.0f);
    p.AddArc(x, y + h - d, d, d, 90.0f, 90.0f);
    p.CloseFigure();
}

} // namespace

TrayManager::~TrayManager() {
    Destroy();
}

HICON TrayManager::CreateGlassTrayIcon() {
    const int sz = 32;
    Gdiplus::Bitmap bmp(sz, sz, PixelFormat32bppARGB);
    {
        Gdiplus::Graphics g(&bmp);
        g.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
        g.Clear(Gdiplus::Color(0, 0, 0, 0));

        // Sleek frosted blue-glass rounded square with 2x2 mini icon tiles inside
        Gdiplus::GraphicsPath bg;
        AddRoundRect(bg, 1.5f, 1.5f, 29.0f, 29.0f, 7.0f);
        Gdiplus::LinearGradientBrush bgBrush(
            Gdiplus::PointF(0, 0), Gdiplus::PointF(32, 32),
            Gdiplus::Color(240, 56, 189, 248),
            Gdiplus::Color(240, 59, 130, 246));
        g.FillPath(&bgBrush, &bg);

        Gdiplus::Pen rim(Gdiplus::Color(210, 255, 255, 255), 1.3f);
        g.DrawPath(&rim, &bg);

        Gdiplus::SolidBrush tileBr(Gdiplus::Color(235, 255, 255, 255));
        float coords[4][2] = { {6.5f, 6.5f}, {17.5f, 6.5f}, {6.5f, 17.5f}, {17.5f, 17.5f} };
        for (auto& c : coords) {
            Gdiplus::GraphicsPath tp;
            AddRoundRect(tp, c[0], c[1], 8.0f, 8.0f, 2.2f);
            g.FillPath(&tileBr, &tp);
        }
    }

    HICON hIcon = nullptr;
    bmp.GetHICON(&hIcon);
    return hIcon;
}

bool TrayManager::Init(HWND ownerHwnd, Callbacks callbacks) {
    hwnd_ = ownerHwnd;
    cb_ = std::move(callbacks);
    hIcon_ = CreateGlassTrayIcon();

    nid_ = {};
    nid_.cbSize = sizeof(nid_);
    nid_.hWnd = hwnd_;
    nid_.uID = 1001;
    nid_.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    nid_.uCallbackMessage = WM_APP_TRAY;
    nid_.hIcon = hIcon_;
    wcscpy_s(nid_.szTip, L"DeskGlass 桌面毛玻璃图标收纳\n左键: 显示/隐藏  |  右键: 菜单");

    added_ = Shell_NotifyIconW(NIM_ADD, &nid_) != FALSE;
    return added_;
}

void TrayManager::RestoreIcon() {
    if (!hwnd_ || !hIcon_) return;
    added_ = Shell_NotifyIconW(NIM_ADD, &nid_) != FALSE;
}

void TrayManager::Destroy() {
    if (added_) {
        Shell_NotifyIconW(NIM_DELETE, &nid_);
        added_ = false;
    }
    if (hIcon_) {
        DestroyIcon(hIcon_);
        hIcon_ = nullptr;
    }
}

void TrayManager::HandleTrayMessage(LPARAM lp) {
    UINT msg = LOWORD(lp);
    if (msg == WM_LBUTTONUP) {
        if (cb_.onToggleWidgetsVisible) cb_.onToggleWidgetsVisible();
    } else if (msg == WM_LBUTTONDBLCLK) {
        if (cb_.onOpenSettings) cb_.onOpenSettings();
    } else if (msg == WM_RBUTTONUP || msg == WM_CONTEXTMENU) {
        ShowContextMenu();
    }
}

void TrayManager::ShowContextMenu() {
    const AppConfig& cfg = cb_.getConfig();
    bool vis = cb_.isWidgetsVisible ? cb_.isWidgetsVisible() : true;

    HMENU hMenu = CreatePopupMenu();
    HMENU hArrange = CreatePopupMenu();

    constexpr UINT kToggleVis = 101;
    constexpr UINT kToggleNative = 102;
    constexpr UINT kRefresh = 103;
    constexpr UINT kArrRight = 104;
    constexpr UINT kArrBottomRight = 105;
    constexpr UINT kArrLeft = 106;
    constexpr UINT kSettings = 107;
    constexpr UINT kAutoStart = 108;
    constexpr UINT kExit = 109;

    AppendMenuW(hMenu, MF_STRING | (vis ? MF_CHECKED : 0), kToggleVis, L"显示桌面收纳图标");
    AppendMenuW(hMenu, MF_STRING | (cfg.hideNativeDesktopIcons ? MF_CHECKED : 0), kToggleNative, L"隐藏原生桌面图标");
    AppendMenuW(hMenu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(hMenu, MF_STRING, kRefresh, L"立即刷新桌面");

    AppendMenuW(hArrange, MF_STRING, kArrRight, L"右侧竖排停靠");
    AppendMenuW(hArrange, MF_STRING, kArrBottomRight, L"右下角横排停靠");
    AppendMenuW(hArrange, MF_STRING, kArrLeft, L"左侧竖排停靠");
    AppendMenuW(hMenu, MF_POPUP, reinterpret_cast<UINT_PTR>(hArrange), L"自动排列分类位置");

    AppendMenuW(hMenu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(hMenu, MF_STRING, kSettings, L"外观与分类设置...");
    AppendMenuW(hMenu, MF_STRING | (cfg.autoStart ? MF_CHECKED : 0), kAutoStart, L"开机自启动");
    AppendMenuW(hMenu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(hMenu, MF_STRING, kExit, L"退出 DeskGlass");

    POINT pt = {};
    GetCursorPos(&pt);
    SetForegroundWindow(hwnd_);
    UINT cmd = TrackPopupMenuEx(hMenu, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, hwnd_, nullptr);
    PostMessageW(hwnd_, WM_NULL, 0, 0);
    DestroyMenu(hMenu);

    switch (cmd) {
        case kToggleVis:      if (cb_.onToggleWidgetsVisible) cb_.onToggleWidgetsVisible(); break;
        case kToggleNative:   if (cb_.onToggleNativeIcons) cb_.onToggleNativeIcons(); break;
        case kRefresh:        if (cb_.onRefresh) cb_.onRefresh(); break;
        case kArrRight:       if (cb_.onAutoArrange) cb_.onAutoArrange(0); break;
        case kArrBottomRight: if (cb_.onAutoArrange) cb_.onAutoArrange(1); break;
        case kArrLeft:        if (cb_.onAutoArrange) cb_.onAutoArrange(2); break;
        case kSettings:       if (cb_.onOpenSettings) cb_.onOpenSettings(); break;
        case kAutoStart:      if (cb_.onToggleAutoStart) cb_.onToggleAutoStart(); break;
        case kExit:           if (cb_.onExit) cb_.onExit(); break;
        default: break;
    }
}

} // namespace dg
