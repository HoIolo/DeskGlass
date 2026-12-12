#include "glass_helper.h"

#include <dwmapi.h>
#include <psapi.h>
#include <algorithm>

namespace dg {

namespace {

enum ACCENT_STATE {
    ACCENT_DISABLED = 0,
    ACCENT_ENABLE_GRADIENT = 1,
    ACCENT_ENABLE_TRANSPARENTGRADIENT = 2,
    ACCENT_ENABLE_BLURBEHIND = 3,
    ACCENT_ENABLE_ACRYLICBLURBEHIND = 4,
    ACCENT_INVALID_STATE = 5
};

struct ACCENT_POLICY {
    ACCENT_STATE AccentState;
    DWORD AccentFlags;
    DWORD GradientColor; // 0xAABBGGRR
    DWORD AnimationId;
};

struct WINDOWCOMPOSITIONATTRIBDATA {
    DWORD Attrib;
    PVOID pvData;
    SIZE_T cbData;
};

using FnSetWindowCompositionAttribute = BOOL(WINAPI*)(HWND, WINDOWCOMPOSITIONATTRIBDATA*);

FnSetWindowCompositionAttribute GetSetWCA() {
    static FnSetWindowCompositionAttribute fn = []() {
        HMODULE hUser = GetModuleHandleW(L"user32.dll");
        return hUser ? reinterpret_cast<FnSetWindowCompositionAttribute>(
                           GetProcAddress(hUser, "SetWindowCompositionAttribute"))
                     : nullptr;
    }();
    return fn;
}

} // namespace

void ApplyGlassEffect(HWND hwnd, const AppConfig& cfg) {
    if (!hwnd) return;

    // Extend DWM frame across the entire client area so alpha channel composites onto Acrylic
    MARGINS margins = { -1, -1, -1, -1 };
    DwmExtendFrameIntoClientArea(hwnd, &margins);

    // Windows 11 native rounded corners
    constexpr DWORD kDwmwaWindowCornerPreference = 33;
    DWORD cornerPref = (cfg.cornerRadius > 0) ? 2 /* DWMWCP_ROUND */ : 1 /* DWMWCP_DONOTROUND */;
    DwmSetWindowAttribute(hwnd, kDwmwaWindowCornerPreference, &cornerPref, sizeof(cornerPref));

    // Disable DWM border outline so we draw our own clean subtle glass border
    constexpr DWORD kDwmwaBorderColor = 34;
    DWORD borderNone = 0xFFFFFFFE; // DWMWA_COLOR_NONE
    DwmSetWindowAttribute(hwnd, kDwmwaBorderColor, &borderNone, sizeof(borderNone));

    UpdateGlassOpacityOnly(hwnd, cfg, cfg.opacity);
}

void UpdateGlassOpacityOnly(HWND hwnd, const AppConfig& cfg, int opacityOverride) {
    if (!hwnd) return;
    auto setWCA = GetSetWCA();
    if (!setWCA) return;

    DWORD alpha = (DWORD)std::clamp(opacityOverride, 1, 250);
    DWORD abgr = ((alpha & 0xFF) << 24) |
                 (((DWORD)cfg.tintB & 0xFF) << 16) |
                 (((DWORD)cfg.tintG & 0xFF) << 8) |
                 ((DWORD)cfg.tintR & 0xFF);

    ACCENT_POLICY policy = {};
    switch (cfg.blurMode) {
        case BlurMode::Acrylic:
            policy.AccentState = ACCENT_ENABLE_ACRYLICBLURBEHIND;
            policy.AccentFlags = 2;
            policy.GradientColor = abgr;
            break;
        case BlurMode::Blur:
            policy.AccentState = ACCENT_ENABLE_BLURBEHIND;
            policy.AccentFlags = 2;
            policy.GradientColor = abgr;
            break;
        case BlurMode::Solid:
            policy.AccentState = ACCENT_ENABLE_TRANSPARENTGRADIENT;
            policy.AccentFlags = 2;
            policy.GradientColor = abgr;
            break;
    }

    WINDOWCOMPOSITIONATTRIBDATA data = {};
    data.Attrib = 19; // WCA_ACCENT_POLICY
    data.pvData = &policy;
    data.cbData = sizeof(policy);
    setWCA(hwnd, &data);
}

void ApplyImmersiveDarkMode(HWND hwnd, bool dark) {
    if (!hwnd) return;
    BOOL val = dark ? TRUE : FALSE;
    constexpr DWORD kDwmwaUseImmersiveDarkMode = 20;
    DwmSetWindowAttribute(hwnd, kDwmwaUseImmersiveDarkMode, &val, sizeof(val));
}

HWND FindDesktopListView() {
    HWND hProgman = FindWindowW(L"Progman", nullptr);
    HWND hDefView = hProgman ? FindWindowExW(hProgman, nullptr, L"SHELLDLL_DefView", nullptr) : nullptr;

    if (!hDefView) {
        struct SearchCtx { HWND defView = nullptr; } ctx;
        EnumWindows([](HWND hwnd, LPARAM lp) -> BOOL {
            auto* c = reinterpret_cast<SearchCtx*>(lp);
            HWND child = FindWindowExW(hwnd, nullptr, L"SHELLDLL_DefView", nullptr);
            if (child) {
                c->defView = child;
                return FALSE;
            }
            return TRUE;
        }, reinterpret_cast<LPARAM>(&ctx));
        hDefView = ctx.defView;
    }

    if (!hDefView) return nullptr;
    return FindWindowExW(hDefView, nullptr, L"SysListView32", L"FolderView");
}

bool AreNativeDesktopIconsVisible() {
    HWND hList = FindDesktopListView();
    if (!hList) return true;
    return IsWindowVisible(hList) != FALSE;
}

bool SetNativeDesktopIconsVisible(bool visible) {
    HWND hList = FindDesktopListView();
    if (!hList) return false;
    ShowWindow(hList, visible ? SW_SHOW : SW_HIDE);
    return true;
}

HWND GetDesktopOwnerWindow() {
    HWND hProgman = FindWindowW(L"Progman", nullptr);
    if (hProgman) return hProgman;
    HWND hList = FindDesktopListView();
    if (hList) {
        HWND hDefView = GetParent(hList);
        if (hDefView) return GetParent(hDefView);
    }
    return nullptr;
}

void TrimWorkingSet() {
    EmptyWorkingSet(GetCurrentProcess());
    SetProcessWorkingSetSize(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1);
}

} // namespace dg
