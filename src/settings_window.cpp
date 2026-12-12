#include "settings_window.h"
#include "glass_helper.h"

#include <commctrl.h>
#include <commdlg.h>
#include <algorithm>
#include <sstream>

namespace dg {

namespace {

constexpr wchar_t kSettingsClass[] = L"DeskGlass_SettingsWindow";

enum ControlId {
    ID_PRESET_DARK = 1001,
    ID_PRESET_LIGHT,
    ID_PRESET_OCEAN,
    ID_PRESET_PURPLE,
    ID_PRESET_CLEAR,
    ID_BTN_PICK_COLOR,
    ID_CMB_BLUR,
    ID_SLD_OPACITY,
    ID_SLD_BORDER,
    ID_SLD_COLLAPSED,
    ID_SLD_ICONSIZE,
    ID_SLD_COLS,
    ID_SLD_DELAY,
    ID_CHK_LIGHTTEXT,
    ID_CHK_ROUNDED,
    ID_CHK_ONTOP,
    ID_CHK_HIDEEMPTY,
    ID_CHK_HIDENATIVE,
    ID_CHK_THUMBS,
    ID_CHK_AUTOSTART,
    ID_BTN_ARR_RIGHT,
    ID_BTN_ARR_BR,
    ID_BTN_ARR_LEFT,
    ID_LST_CATS,
    ID_EDT_CAT_NAME,
    ID_EDT_CAT_EXTS,
    ID_BTN_ADD_CAT,
    ID_BTN_DEL_CAT,
    ID_BTN_RESET_POS,
    ID_BTN_CLOSE
};

} // namespace

SettingsWindow::~SettingsWindow() {
    Close();
}

bool SettingsWindow::RegisterWindowClass(HINSTANCE hInst) {
    WNDCLASSEXW wc = { sizeof(wc) };
    wc.lpfnWndProc = StaticWndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    wc.lpszClassName = kSettingsClass;
    return RegisterClassExW(&wc) != 0;
}

void SettingsWindow::Show(HINSTANCE hInst, HICON appIcon, const AppConfig& cfg, Callbacks cb) {
    cfg_ = cfg;
    cb_ = std::move(cb);

    if (IsOpen()) {
        SyncControlsFromConfig();
        ShowWindow(hwnd_, SW_RESTORE);
        SetForegroundWindow(hwnd_);
        return;
    }

    int w = 540;
    int h = 665;
    int sx = (GetSystemMetrics(SM_CXSCREEN) - w) / 2;
    int sy = (GetSystemMetrics(SM_CYSCREEN) - h) / 2;

    hwnd_ = CreateWindowExW(
        0,
        kSettingsClass,
        L"DeskGlass - 外观与分类设置",
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
        sx, sy, w, h,
        nullptr, nullptr, hInst, this);

    if (!hwnd_) return;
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
    if (font_) { DeleteObject(font_); font_ = nullptr; }
    if (boldFont_) { DeleteObject(boldFont_); boldFont_ = nullptr; }
}

void SettingsWindow::CreateControls() {
    HINSTANCE hi = GetModuleHandleW(nullptr);
    font_ = CreateFontW(-13, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                        CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");
    boldFont_ = CreateFontW(-13, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                            CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");

    auto make = [&](const wchar_t* cls, const wchar_t* text, DWORD style, int x, int y, int w, int h, int id = 0, bool bold = false) -> HWND {
        HWND c = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style, x, y, w, h,
                                 hwnd_, reinterpret_cast<HMENU>((INT_PTR)id), hi, nullptr);
        SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(bold ? boldFont_ : font_), TRUE);
        return c;
    };

    int y = 12;
    // --- Section 1: Frosted Glass Appearance ---
    make(L"BUTTON", L"透明毛玻璃样式（实时生效）", BS_GROUPBOX, 14, y, 496, 224, 0, true);
    y += 24;

    make(L"STATIC", L"快捷主题:", 0, 28, y + 4, 70, 20);
    make(L"BUTTON", L"极夜黑", BS_PUSHBUTTON, 100, y, 66, 26, ID_PRESET_DARK);
    make(L"BUTTON", L"冰雪白", BS_PUSHBUTTON, 172, y, 66, 26, ID_PRESET_LIGHT);
    make(L"BUTTON", L"晴空蓝", BS_PUSHBUTTON, 244, y, 66, 26, ID_PRESET_OCEAN);
    make(L"BUTTON", L"极光紫", BS_PUSHBUTTON, 316, y, 66, 26, ID_PRESET_PURPLE);
    make(L"BUTTON", L"极简透", BS_PUSHBUTTON, 388, y, 66, 26, ID_PRESET_CLEAR);
    y += 34;

    make(L"STATIC", L"玻璃材质:", 0, 28, y + 4, 70, 20);
    cmbBlur_ = make(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL, 100, y, 165, 120, ID_CMB_BLUR);
    SendMessageW(cmbBlur_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"亚克力毛玻璃 (Acrylic)"));
    SendMessageW(cmbBlur_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"经典高斯模糊 (Blur)"));
    SendMessageW(cmbBlur_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"半透明纯色 (Solid)"));

    make(L"BUTTON", L"自定义底色...", BS_PUSHBUTTON, 278, y - 1, 102, 26, ID_BTN_PICK_COLOR);
    chkLightText_ = make(L"BUTTON", L"浅色文字", BS_AUTOCHECKBOX, 392, y + 2, 105, 22, ID_CHK_LIGHTTEXT);
    y += 34;

    make(L"STATIC", L"玻璃浓度:", 0, 28, y + 3, 70, 20);
    sldOpacity_ = make(TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_NOTICKS, 100, y, 335, 24, ID_SLD_OPACITY);
    SendMessageW(sldOpacity_, TBM_SETRANGE, TRUE, MAKELPARAM(25, 240));
    lblOpacityVal_ = make(L"STATIC", L"60%", SS_RIGHT, 440, y + 3, 55, 20);
    y += 30;

    make(L"STATIC", L"边框高光:", 0, 28, y + 3, 70, 20);
    sldBorder_ = make(TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_NOTICKS, 100, y, 335, 24, ID_SLD_BORDER);
    SendMessageW(sldBorder_, TBM_SETRANGE, TRUE, MAKELPARAM(0, 220));
    lblBorderVal_ = make(L"STATIC", L"26%", SS_RIGHT, 440, y + 3, 55, 20);
    y += 30;

    chkRounded_ = make(L"BUTTON", L"启用 Win11 圆角玻璃", BS_AUTOCHECKBOX, 28, y, 175, 22, ID_CHK_ROUNDED);
    chkThumbs_ = make(L"BUTTON", L"图片文件显示缩略图", BS_AUTOCHECKBOX, 215, y, 175, 22, ID_CHK_THUMBS);
    y += 30;

    make(L"STATIC", L"快速停靠:", 0, 28, y + 4, 70, 20);
    make(L"BUTTON", L"右侧竖排", BS_PUSHBUTTON, 100, y, 86, 25, ID_BTN_ARR_RIGHT);
    make(L"BUTTON", L"右下角横排", BS_PUSHBUTTON, 194, y, 92, 25, ID_BTN_ARR_BR);
    make(L"BUTTON", L"左侧竖排", BS_PUSHBUTTON, 294, y, 86, 25, ID_BTN_ARR_LEFT);
    y += 46;

    // --- Section 2: Layout & Interaction ---
    make(L"BUTTON", L"布局与交互行为", BS_GROUPBOX, 14, y, 496, 186, 0, true);
    y += 24;

    make(L"STATIC", L"收纳图标:", 0, 28, y + 3, 70, 20);
    sldCollapsed_ = make(TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_NOTICKS, 100, y, 130, 24, ID_SLD_COLLAPSED);
    SendMessageW(sldCollapsed_, TBM_SETRANGE, TRUE, MAKELPARAM(60, 112));
    lblCollapsedVal_ = make(L"STATIC", L"82px", 0, 234, y + 3, 44, 20);

    make(L"STATIC", L"展开图标:", 0, 280, y + 3, 66, 20);
    sldIconSize_ = make(TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_NOTICKS, 346, y, 108, 24, ID_SLD_ICONSIZE);
    SendMessageW(sldIconSize_, TBM_SETRANGE, TRUE, MAKELPARAM(32, 64));
    lblIconSizeVal_ = make(L"STATIC", L"44px", SS_RIGHT, 456, y + 3, 42, 20);
    y += 32;

    make(L"STATIC", L"每行列数:", 0, 28, y + 3, 70, 20);
    sldCols_ = make(TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_NOTICKS, 100, y, 130, 24, ID_SLD_COLS);
    SendMessageW(sldCols_, TBM_SETRANGE, TRUE, MAKELPARAM(3, 8));
    lblColsVal_ = make(L"STATIC", L"5列", 0, 234, y + 3, 44, 20);

    make(L"STATIC", L"展开延迟:", 0, 280, y + 3, 66, 20);
    sldExpandDelay_ = make(TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_NOTICKS, 346, y, 108, 24, ID_SLD_DELAY);
    SendMessageW(sldExpandDelay_, TBM_SETRANGE, TRUE, MAKELPARAM(20, 450));
    lblExpandDelayVal_ = make(L"STATIC", L"100ms", SS_RIGHT, 454, y + 3, 44, 20);
    y += 34;

    chkHideNative_ = make(L"BUTTON", L"隐藏原生桌面图标（退出时自动恢复）", BS_AUTOCHECKBOX, 28, y, 270, 22, ID_CHK_HIDENATIVE);
    chkAlwaysOnTop_ = make(L"BUTTON", L"始终置顶显示", BS_AUTOCHECKBOX, 315, y, 160, 22, ID_CHK_ONTOP);
    y += 28;

    chkHideEmpty_ = make(L"BUTTON", L"自动隐藏空分类", BS_AUTOCHECKBOX, 28, y, 180, 22, ID_CHK_HIDEEMPTY);
    chkAutoStart_ = make(L"BUTTON", L"开机自动启动", BS_AUTOCHECKBOX, 315, y, 160, 22, ID_CHK_AUTOSTART);
    y += 34;

    make(L"STATIC", L"提示：拖动收纳图标可自由摆放；悬停展开后支持右键/拖拽/双击/F2/Del", 0, 28, y, 470, 20);
    y += 38;

    // --- Section 3: Custom Categories ---
    make(L"BUTTON", L"桌面图标分类管理", BS_GROUPBOX, 14, y, 496, 168, 0, true);
    y += 22;

    lstCategories_ = make(L"LISTBOX", L"", LBS_NOTIFY | WS_BORDER | WS_VSCROLL, 28, y, 280, 102, ID_LST_CATS);
    make(L"STATIC", L"新分类名称:", 0, 320, y, 90, 18);
    edtCatName_ = make(L"EDIT", L"", WS_BORDER | ES_AUTOHSCROLL, 320, y + 20, 176, 24, ID_EDT_CAT_NAME);
    make(L"STATIC", L"匹配后缀 (如 .psd;.ai):", 0, 320, y + 50, 160, 18);
    edtCatExts_ = make(L"EDIT", L"", WS_BORDER | ES_AUTOHSCROLL, 320, y + 70, 176, 24, ID_EDT_CAT_EXTS);
    y += 108;

    make(L"BUTTON", L"删除选中自定义分类", BS_PUSHBUTTON, 28, y, 155, 26, ID_BTN_DEL_CAT);
    make(L"BUTTON", L"添加新分类", BS_PUSHBUTTON, 320, y, 176, 26, ID_BTN_ADD_CAT);
    y += 42;

    make(L"BUTTON", L"关闭", BS_DEFPUSHBUTTON, 418, y, 92, 28, ID_BTN_CLOSE);
}

void SettingsWindow::SyncControlsFromConfig() {
    syncing_ = true;
    SendMessageW(cmbBlur_, CB_SETCURSEL, (WPARAM)cfg_.blurMode, 0);
    SendMessageW(sldOpacity_, TBM_SETPOS, TRUE, cfg_.opacity);
    SendMessageW(sldBorder_, TBM_SETPOS, TRUE, cfg_.borderAlpha);
    SendMessageW(sldCollapsed_, TBM_SETPOS, TRUE, cfg_.collapsedSize);
    SendMessageW(sldIconSize_, TBM_SETPOS, TRUE, cfg_.iconSize);
    SendMessageW(sldCols_, TBM_SETPOS, TRUE, cfg_.gridColumns);
    SendMessageW(sldExpandDelay_, TBM_SETPOS, TRUE, cfg_.expandDelayMs);

    SendMessageW(chkLightText_, BM_SETCHECK, cfg_.lightText ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(chkRounded_, BM_SETCHECK, cfg_.cornerRadius > 0 ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(chkAlwaysOnTop_, BM_SETCHECK, cfg_.alwaysOnTop ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(chkHideEmpty_, BM_SETCHECK, cfg_.hideEmptyCategories ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(chkHideNative_, BM_SETCHECK, cfg_.hideNativeDesktopIcons ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(chkThumbs_, BM_SETCHECK, cfg_.showImageThumbnails ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(chkAutoStart_, BM_SETCHECK, cfg_.autoStart ? BST_CHECKED : BST_UNCHECKED, 0);

    UpdateValueLabels();
    RefreshCategoryList();
    syncing_ = false;
}

void SettingsWindow::UpdateValueLabels() {
    int opPct = (int)std::lround(cfg_.opacity * 100.0 / 255.0);
    SetWindowTextW(lblOpacityVal_, (std::to_wstring(opPct) + L"%").c_str());

    int bdPct = (int)std::lround(cfg_.borderAlpha * 100.0 / 255.0);
    SetWindowTextW(lblBorderVal_, (std::to_wstring(bdPct) + L"%").c_str());

    SetWindowTextW(lblCollapsedVal_, (std::to_wstring(cfg_.collapsedSize) + L"px").c_str());
    SetWindowTextW(lblIconSizeVal_, (std::to_wstring(cfg_.iconSize) + L"px").c_str());
    SetWindowTextW(lblColsVal_, (std::to_wstring(cfg_.gridColumns) + L"列").c_str());
    SetWindowTextW(lblExpandDelayVal_, (std::to_wstring(cfg_.expandDelayMs) + L"ms").c_str());
}

void SettingsWindow::RefreshCategoryList() {
    SendMessageW(lstCategories_, LB_RESETCONTENT, 0, 0);
    for (const auto& c : cfg_.categories) {
        std::wstring line = c.name;
        if (c.matchFolders) line += L"  [文件夹]";
        else if (!c.extensions.empty()) line += L"  [" + c.extensions + L"]";
        if (!c.builtin) line += L"  (自定义)";
        SendMessageW(lstCategories_, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(line.c_str()));
    }
}

void SettingsWindow::NotifyChanged(bool rescanNeeded) {
    if (syncing_) return;
    UpdateValueLabels();
    if (cb_.onConfigChanged) {
        cb_.onConfigChanged(cfg_, rescanNeeded);
    }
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
            CreateControls();
            SyncControlsFromConfig();
            return 0;

        case WM_HSCROLL: {
            if (syncing_) return 0;
            HWND src = reinterpret_cast<HWND>(lp);
            if (src == sldOpacity_) {
                cfg_.opacity = (int)SendMessageW(sldOpacity_, TBM_GETPOS, 0, 0);
                NotifyChanged(false);
            } else if (src == sldBorder_) {
                cfg_.borderAlpha = (int)SendMessageW(sldBorder_, TBM_GETPOS, 0, 0);
                NotifyChanged(false);
            } else if (src == sldCollapsed_) {
                cfg_.collapsedSize = (int)SendMessageW(sldCollapsed_, TBM_GETPOS, 0, 0);
                NotifyChanged(false);
            } else if (src == sldIconSize_) {
                cfg_.iconSize = (int)SendMessageW(sldIconSize_, TBM_GETPOS, 0, 0);
                NotifyChanged(false);
            } else if (src == sldCols_) {
                cfg_.gridColumns = (int)SendMessageW(sldCols_, TBM_GETPOS, 0, 0);
                NotifyChanged(false);
            } else if (src == sldExpandDelay_) {
                cfg_.expandDelayMs = (int)SendMessageW(sldExpandDelay_, TBM_GETPOS, 0, 0);
                NotifyChanged(false);
            }
            return 0;
        }

        case WM_COMMAND: {
            if (syncing_) return 0;
            int id = LOWORD(wp);
            int code = HIWORD(wp);

            if (id >= ID_PRESET_DARK && id <= ID_PRESET_CLEAR) {
                cfg_.ApplyThemePreset(id - ID_PRESET_DARK);
                SyncControlsFromConfig();
                NotifyChanged(false);
                return 0;
            }
            if (id == ID_CMB_BLUR && code == CBN_SELCHANGE) {
                cfg_.blurMode = (BlurMode)SendMessageW(cmbBlur_, CB_GETCURSEL, 0, 0);
                NotifyChanged(false);
                return 0;
            }
            if (id == ID_BTN_PICK_COLOR) {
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
                    // Auto-pick readable text color based on perceived luminance
                    double lum = 0.299 * cfg_.tintR + 0.587 * cfg_.tintG + 0.114 * cfg_.tintB;
                    cfg_.lightText = (lum < 145.0);
                    cfg_.textR = cfg_.lightText ? 245 : 22;
                    cfg_.textG = cfg_.lightText ? 248 : 26;
                    cfg_.textB = cfg_.lightText ? 255 : 38;
                    SyncControlsFromConfig();
                    NotifyChanged(false);
                }
                return 0;
            }
            if (id == ID_CHK_LIGHTTEXT) {
                cfg_.lightText = (SendMessageW(chkLightText_, BM_GETCHECK, 0, 0) == BST_CHECKED);
                cfg_.textR = cfg_.lightText ? 245 : 22;
                cfg_.textG = cfg_.lightText ? 248 : 26;
                cfg_.textB = cfg_.lightText ? 255 : 38;
                NotifyChanged(false);
                return 0;
            }
            if (id == ID_CHK_ROUNDED) {
                bool on = (SendMessageW(chkRounded_, BM_GETCHECK, 0, 0) == BST_CHECKED);
                cfg_.cornerRadius = on ? 16 : 0;
                NotifyChanged(false);
                return 0;
            }
            if (id == ID_CHK_ONTOP) {
                cfg_.alwaysOnTop = (SendMessageW(chkAlwaysOnTop_, BM_GETCHECK, 0, 0) == BST_CHECKED);
                NotifyChanged(false);
                return 0;
            }
            if (id == ID_CHK_HIDEEMPTY) {
                cfg_.hideEmptyCategories = (SendMessageW(chkHideEmpty_, BM_GETCHECK, 0, 0) == BST_CHECKED);
                NotifyChanged(true);
                return 0;
            }
            if (id == ID_CHK_HIDENATIVE) {
                cfg_.hideNativeDesktopIcons = (SendMessageW(chkHideNative_, BM_GETCHECK, 0, 0) == BST_CHECKED);
                NotifyChanged(false);
                return 0;
            }
            if (id == ID_CHK_THUMBS) {
                cfg_.showImageThumbnails = (SendMessageW(chkThumbs_, BM_GETCHECK, 0, 0) == BST_CHECKED);
                NotifyChanged(true);
                return 0;
            }
            if (id == ID_CHK_AUTOSTART) {
                cfg_.autoStart = (SendMessageW(chkAutoStart_, BM_GETCHECK, 0, 0) == BST_CHECKED);
                SetAutoStartEnabled(cfg_.autoStart);
                NotifyChanged(false);
                return 0;
            }
            if (id == ID_BTN_ARR_RIGHT) { if (cb_.onAutoArrange) cb_.onAutoArrange(0); return 0; }
            if (id == ID_BTN_ARR_BR)    { if (cb_.onAutoArrange) cb_.onAutoArrange(1); return 0; }
            if (id == ID_BTN_ARR_LEFT)  { if (cb_.onAutoArrange) cb_.onAutoArrange(2); return 0; }

            if (id == ID_BTN_ADD_CAT) {
                wchar_t nameBuf[64] = {};
                wchar_t extBuf[256] = {};
                GetWindowTextW(edtCatName_, nameBuf, 64);
                GetWindowTextW(edtCatExts_, extBuf, 256);
                std::wstring cname = nameBuf;
                if (cname.empty()) {
                    MessageBoxW(hwnd_, L"请输入新分类的名称。", L"DeskGlass", MB_ICONINFORMATION);
                    return 0;
                }
                CategoryConfig nc;
                nc.id = L"custom_" + std::to_wstring(GetTickCount64());
                nc.name = cname;
                nc.extensions = extBuf;
                nc.builtin = false;
                // Insert before fallback "other" category
                auto it = std::find_if(cfg_.categories.begin(), cfg_.categories.end(),
                                       [](const CategoryConfig& c) { return c.extensions == L"*"; });
                cfg_.categories.insert(it, std::move(nc));
                SetWindowTextW(edtCatName_, L"");
                SetWindowTextW(edtCatExts_, L"");
                RefreshCategoryList();
                NotifyChanged(true);
                return 0;
            }
            if (id == ID_BTN_DEL_CAT) {
                int sel = (int)SendMessageW(lstCategories_, LB_GETCURSEL, 0, 0);
                if (sel >= 0 && sel < (int)cfg_.categories.size()) {
                    if (cfg_.categories[sel].builtin) {
                        MessageBoxW(hwnd_, L"内置基础分类不可删除，您可以自由添加或删除自定义分类。", L"DeskGlass", MB_ICONINFORMATION);
                        return 0;
                    }
                    std::wstring delId = cfg_.categories[sel].id;
                    cfg_.categories.erase(cfg_.categories.begin() + sel);
                    for (auto it = cfg_.manualOverrides.begin(); it != cfg_.manualOverrides.end();) {
                        if (it->second == delId) it = cfg_.manualOverrides.erase(it);
                        else ++it;
                    }
                    RefreshCategoryList();
                    NotifyChanged(true);
                }
                return 0;
            }
            if (id == ID_BTN_CLOSE) {
                DestroyWindow(hwnd_);
                return 0;
            }
            break;
        }

        case WM_DESTROY:
            hwnd_ = nullptr;
            if (font_) { DeleteObject(font_); font_ = nullptr; }
            if (boldFont_) { DeleteObject(boldFont_); boldFont_ = nullptr; }
            return 0;

        default:
            return DefWindowProcW(hwnd_, msg, wp, lp);
    }
    return 0;
}

} // namespace dg
