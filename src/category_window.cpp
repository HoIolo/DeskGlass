#include "category_window.h"
#include "glass_helper.h"

#include <windowsx.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <algorithm>
#include <chrono>
#include <cmath>

namespace dg {

namespace wuc = winrt::Windows::UI::Composition;
namespace wfn = winrt::Windows::Foundation::Numerics;
namespace wui = winrt::Windows::UI;

namespace {

constexpr wchar_t kCatWndClass[] = L"DeskGlass_CategoryWindow";
constexpr int kExpandAnimMs = 240;
constexpr int kCollapseAnimMs = 195;

void AddRoundedRectPath(Gdiplus::GraphicsPath& path, float x, float y, float w, float h, float r) {
    if (r <= 0.5f) {
        path.AddRectangle(Gdiplus::RectF(x, y, w, h));
        return;
    }
    float d = std::min(r * 2.0f, std::min(w, h));
    path.AddArc(x, y, d, d, 180.0f, 90.0f);
    path.AddArc(x + w - d, y, d, d, 270.0f, 90.0f);
    path.AddArc(x + w - d, y + h - d, d, d, 0.0f, 90.0f);
    path.AddArc(x, y + h - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
}

RECT GetWorkAreaForPoint(POINT pt) {
    HMONITOR hMon = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi = { sizeof(mi) };
    if (GetMonitorInfoW(hMon, &mi)) return mi.rcWork;
    RECT rc = {};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &rc, 0);
    return rc;
}

} // namespace

// ---------- DibBuffer ----------

void CategoryWindow::DibBuffer::Ensure(HDC refDc, int nw, int nh) {
    if (dc && bmp && w == nw && h == nh) return;
    Release();
    if (nw <= 0 || nh <= 0) return;

    BITMAPINFO bi = {};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = nw;
    bi.bmiHeader.biHeight = -nh;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    dc = CreateCompatibleDC(refDc);
    bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (bmp && bits) {
        oldBmp = SelectObject(dc, bmp);
        w = nw;
        h = nh;
    } else {
        Release();
    }
}

void CategoryWindow::DibBuffer::Release() {
    if (dc) {
        if (oldBmp) SelectObject(dc, oldBmp);
        if (bmp) DeleteObject(bmp);
        DeleteDC(dc);
    }
    dc = nullptr;
    bmp = nullptr;
    oldBmp = nullptr;
    bits = nullptr;
    w = 0;
    h = 0;
}

// ---------- CategoryWindow ----------

bool CategoryWindow::RegisterWindowClass(HINSTANCE hInst) {
    WNDCLASSEXW wc = { sizeof(wc) };
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = StaticWndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = kCatWndClass;
    return RegisterClassExW(&wc) != 0;
}

CategoryWindow::CategoryWindow(const std::wstring& categoryId,
                               CompEngine* compEngine,
                               IconCache* iconCache,
                               const AppConfig* config,
                               HostCallbacks callbacks)
    : categoryId_(categoryId),
      comp_(compEngine),
      iconCache_(iconCache),
      cfg_(config),
      cb_(std::move(callbacks)) {}

CategoryWindow::~CategoryWindow() {
    Destroy();
}

bool CategoryWindow::Create(HINSTANCE hInst, int x, int y) {
    collapsedX_ = x;
    collapsedY_ = y;

    SIZE sz = CalcCollapsedSize();
    DWORD exStyle = WS_EX_NOREDIRECTIONBITMAP | WS_EX_TOOLWINDOW;
    if (cfg_->alwaysOnTop) exStyle |= WS_EX_TOPMOST;
    HWND owner = cfg_->alwaysOnTop ? nullptr : GetDesktopOwnerWindow();

    hwnd_ = CreateWindowExW(
        exStyle,
        kCatWndClass,
        categoryName_.c_str(),
        WS_POPUP | WS_CLIPCHILDREN,
        collapsedX_, collapsedY_, sz.cx, sz.cy,
        owner, nullptr, hInst, this);

    if (!hwnd_) return false;

    // CRITICAL for Win32 Windows.UI.Composition: enable live desktop backdrop sampling for HostBackdropBrush!
    BOOL useHostBackdrop = TRUE;
    constexpr DWORD kDwmwaUseHostBackdropBrush = 17;
    DwmSetWindowAttribute(hwnd_, kDwmwaUseHostBackdropBrush, &useHostBackdrop, sizeof(useHostBackdrop));

    if (!InitVisualTree()) {
        Destroy();
        return false;
    }

    // Register native OLE IDropTarget for drag-and-drop into this category
    CategoryDropTarget::Callbacks dtCb;
    dtCb.onDragOver = [this](POINTL pt, DWORD keys, const auto& paths) { return OnOleDragOver(pt, keys, paths); };
    dtCb.onDragLeave = [this]() { OnOleDragLeave(); };
    dtCb.onDrop = [this](POINTL pt, DWORD keys, const auto& paths) { return OnOleDrop(pt, keys, paths); };
    dropTarget_ = new CategoryDropTarget(std::move(dtCb));
    RegisterDragDrop(hwnd_, dropTarget_);

    RedrawCollapsedSurface();

    if (pinned_) {
        ExpandNow();
    } else {
        UpdateZOrder(false);
    }

    if (visible_) {
        ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
    }
    return true;
}

void CategoryWindow::Destroy() {
    CommitInlineRename(false);
    ReleaseVisualTree();
    collapsedDib_.Release();
    expandedDib_.Release();
    ReleaseFonts();

    if (hwnd_) {
        RevokeDragDrop(hwnd_);
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
    if (dropTarget_) {
        dropTarget_->Release();
        dropTarget_ = nullptr;
    }
}

bool CategoryWindow::InitVisualTree() {
    if (!comp_ || !comp_->IsReady() || !hwnd_) return false;

    auto c = comp_->Compositor();
    compTarget_ = comp_->CreateDesktopTarget(hwnd_);
    if (!compTarget_) return false;

    SIZE sz = CalcCollapsedSize();
    float w = (float)sz.cx;
    float h = (float)sz.cy;
    float r = (cfg_->cornerRadius > 0) ? (float)std::clamp(cfg_->cornerRadius, 6, 20) : 0.0f;

    rootVis_ = c.CreateContainerVisual();
    rootVis_.Size({ w, h });
    compTarget_.Root(rootVis_);

    cardVis_ = c.CreateContainerVisual();
    cardVis_.Size({ w, h });
    cardVis_.Offset({ 0.0f, 0.0f, 0.0f });

    clipGeo_ = c.CreateRoundedRectangleGeometry();
    clipGeo_.Size({ w, h });
    clipGeo_.CornerRadius({ r, r });
    cardVis_.Clip(c.CreateGeometricClip(clipGeo_));

    // Layer 1: Live GPU HostBackdrop frosted-glass Gaussian blur
    blurVis_ = c.CreateSpriteVisual();
    blurVis_.RelativeSizeAdjustment({ 1.0f, 1.0f });
    cardVis_.Children().InsertAtTop(blurVis_);

    // Layer 2: Configurable translucent glass tint overlay
    tintVis_ = c.CreateSpriteVisual();
    tintVis_.RelativeSizeAdjustment({ 1.0f, 1.0f });
    cardVis_.Children().InsertAtTop(tintVis_);

    // Layer 3: Collapsed 2x2 tile surface
    collapsedVis_ = c.CreateSpriteVisual();
    collapsedVis_.Size({ w, h });
    collapsedVis_.Offset({ 0.0f, 0.0f, 0.0f });
    collapsedVis_.Opacity(1.0f);
    cardVis_.Children().InsertAtTop(collapsedVis_);

    // Layer 4: Expanded icon grid surface (starts hidden until hover expand)
    expandedVis_ = c.CreateSpriteVisual();
    expandedVis_.Size({ w, h });
    expandedVis_.Offset({ 0.0f, 0.0f, 0.0f });
    expandedVis_.Opacity(0.0f);
    cardVis_.Children().InsertAtTop(expandedVis_);

    // Layer 5: Crisp GPU-vector rounded glass rim border (stays razor-sharp 1px at every animation frame!)
    borderVis_ = c.CreateShapeVisual();
    borderVis_.RelativeSizeAdjustment({ 1.0f, 1.0f });
    borderGeo_ = c.CreateRoundedRectangleGeometry();
    borderGeo_.Offset({ 0.5f, 0.5f });
    borderGeo_.Size({ std::max(1.0f, w - 1.0f), std::max(1.0f, h - 1.0f) });
    borderGeo_.CornerRadius({ r, r });
    borderShape_ = c.CreateSpriteShape(borderGeo_);
    borderShape_.StrokeThickness(1.0f);
    borderVis_.Shapes().Append(borderShape_);
    cardVis_.Children().InsertAtTop(borderVis_);

    rootVis_.Children().InsertAtTop(cardVis_);

    blurBrushInitialized_ = false;
    UpdateGlassVisualAppearance();
    return true;
}

void CategoryWindow::ReleaseVisualTree() {
    expandedSurface_ = nullptr;
    collapsedSurface_ = nullptr;
    expandedSurfW_ = expandedSurfH_ = 0;
    collapsedSurfW_ = collapsedSurfH_ = 0;
    borderShape_ = nullptr;
    borderGeo_ = nullptr;
    borderVis_ = nullptr;
    expandedVis_ = nullptr;
    collapsedVis_ = nullptr;
    tintVis_ = nullptr;
    blurVis_ = nullptr;
    clipGeo_ = nullptr;
    cardVis_ = nullptr;
    rootVis_ = nullptr;
    if (compTarget_) {
        compTarget_.Root(nullptr);
        compTarget_ = nullptr;
    }
}

void CategoryWindow::UpdateGlassVisualAppearance() {
    if (!comp_ || !comp_->IsReady() || !cardVis_) return;
    auto c = comp_->Compositor();

    float r = (cfg_->cornerRadius > 0) ? (float)std::clamp(cfg_->cornerRadius, 6, 20) : 0.0f;
    clipGeo_.CornerRadius({ r, r });
    borderGeo_.CornerRadius({ r, r });

    // Update GPU Gaussian blur brush when BlurMode changes
    if (!blurBrushInitialized_ || appliedBlurMode_ != cfg_->blurMode) {
        if (cfg_->blurMode == BlurMode::Solid) {
            blurVis_.Brush(nullptr);
            blurVis_.Opacity(0.0f);
        } else {
            float radius = (cfg_->blurMode == BlurMode::Acrylic) ? 24.0f : 11.0f;
            blurVis_.Brush(comp_->CreateHostGlassBrush(radius));
            blurVis_.Opacity(1.0f);
        }
        appliedBlurMode_ = cfg_->blurMode;
        blurBrushInitialized_ = true;
    }

    // Scale down tint slightly vs Win32 Acrylic so live HostBackdrop Gaussian blur shines cleanly through
    BYTE tintA = (BYTE)std::clamp((int)std::lround(cfg_->opacity * 0.72), 12, 235);
    tintVis_.Brush(c.CreateColorBrush(
        wui::ColorHelper::FromArgb(tintA, (BYTE)cfg_->tintR, (BYTE)cfg_->tintG, (BYTE)cfg_->tintB)));

    UpdateBorderHighlight();
}

void CategoryWindow::UpdateBorderHighlight() {
    if (!comp_ || !comp_->IsReady() || !borderShape_) return;
    auto c = comp_->Compositor();
    bool accent = isDragOverSelf_ || (!expanded_ && tileHovered_);
    BYTE bAlpha = (BYTE)std::clamp(accent ? 225 : cfg_->borderAlpha, 0, 255);

    wui::Color col = accent
        ? wui::ColorHelper::FromArgb(bAlpha, (BYTE)cfg_->accentR, (BYTE)cfg_->accentG, (BYTE)cfg_->accentB)
        : (cfg_->lightText
            ? wui::ColorHelper::FromArgb(bAlpha, 255, 255, 255)
            : wui::ColorHelper::FromArgb(bAlpha, 40, 50, 70));

    borderShape_.StrokeBrush(c.CreateColorBrush(col));
    borderShape_.StrokeThickness(accent ? 1.5f : 1.0f);
}

void CategoryWindow::EnsureFonts() {
    UINT dpi = hwnd_ ? GetDpiForWindow(hwnd_) : 96;
    if (dpi == 0) dpi = 96;
    if (hTheme_ && fontLabel_ && cachedDpi_ == dpi) return;

    ReleaseFonts();
    cachedDpi_ = dpi;

    hTheme_ = OpenThemeData(hwnd_, L"CompositedWindow::Window");
    if (!hTheme_) hTheme_ = OpenThemeData(hwnd_, L"Window");

    auto makeFont = [dpi](int px96, int weight, const wchar_t* face) {
        int h = -MulDiv(px96, (int)dpi, 96);
        return CreateFontW(h, 0, 0, 0, weight, FALSE, FALSE, FALSE,
                           DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                           CLEARTYPE_NATURAL_QUALITY, DEFAULT_PITCH | FF_DONTCARE, face);
    };

    fontTitle_  = makeFont(13, FW_SEMIBOLD, L"Microsoft YaHei UI");
    fontLabel_  = makeFont(12, FW_NORMAL,   L"Microsoft YaHei UI");
    fontBadge_  = makeFont(11, FW_BOLD,     L"Segoe UI");
    fontSymbol_ = makeFont(12, FW_NORMAL,   L"Segoe UI Symbol");
}

void CategoryWindow::ReleaseFonts() {
    if (hTheme_)     { CloseThemeData(hTheme_); hTheme_ = nullptr; }
    if (fontTitle_)  { DeleteObject(fontTitle_); fontTitle_ = nullptr; }
    if (fontLabel_)  { DeleteObject(fontLabel_); fontLabel_ = nullptr; }
    if (fontBadge_)  { DeleteObject(fontBadge_); fontBadge_ = nullptr; }
    if (fontSymbol_) { DeleteObject(fontSymbol_); fontSymbol_ = nullptr; }
    cachedDpi_ = 0;
}

void CategoryWindow::DrawGlassText(HDC memDC, HFONT font, const std::wstring& text, RECT rc,
                                   COLORREF color, UINT dtFlags, bool subtleShadow) {
    if (!hTheme_ || !font || text.empty()) return;
    HGDIOBJ oldFont = SelectObject(memDC, font);
    DTTOPTS opts = { sizeof(opts) };
    opts.dwFlags = DTT_COMPOSITED | DTT_TEXTCOLOR;

    if (subtleShadow) {
        RECT shadowRc = rc;
        OffsetRect(&shadowRc, 0, 1);
        opts.crText = RGB(0, 0, 0);
        DrawThemeTextEx(hTheme_, memDC, 0, 0, text.c_str(), (int)text.size(), dtFlags, &shadowRc, &opts);
    }

    opts.crText = color;
    DrawThemeTextEx(hTheme_, memDC, 0, 0, text.c_str(), (int)text.size(), dtFlags, &rc, &opts);
    SelectObject(memDC, oldFont);
}

void CategoryWindow::RedrawCollapsedSurface() {
    if (!comp_ || !comp_->IsReady() || !collapsedVis_ || !hwnd_) return;
    SIZE sz = CalcCollapsedSize();
    int w = sz.cx, h = sz.cy;

    EnsureFonts();
    HDC sdc = GetDC(hwnd_);
    collapsedDib_.Ensure(sdc, w, h);
    ReleaseDC(hwnd_, sdc);
    if (!collapsedDib_.dc || !collapsedDib_.bits) return;

    memset(collapsedDib_.bits, 0, (size_t)w * (size_t)h * 4);
    {
        Gdiplus::Bitmap surface(w, h, w * 4, PixelFormat32bppPARGB, static_cast<BYTE*>(collapsedDib_.bits));
        Gdiplus::Graphics g(&surface);
        g.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
        g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
        DrawCollapsedShapes(g, w, h);
    }
    DrawCollapsedText(collapsedDib_.dc, w, h);

    if (!collapsedSurface_ || collapsedSurfW_ != w || collapsedSurfH_ != h) {
        collapsedSurface_ = comp_->CreateSurface(w, h);
        collapsedSurfW_ = w;
        collapsedSurfH_ = h;
        auto brush = comp_->Compositor().CreateSurfaceBrush(collapsedSurface_);
        brush.Stretch(wuc::CompositionStretch::None);
        collapsedVis_.Brush(brush);
        collapsedVis_.Size({ (float)w, (float)h });
    }
    comp_->UploadDibToSurface(collapsedSurface_, collapsedDib_.bits, w, h);
}

void CategoryWindow::RedrawExpandedSurface() {
    if (!comp_ || !comp_->IsReady() || !expandedVis_ || !hwnd_) return;
    int w = expandedRect_.right - expandedRect_.left;
    int h = expandedRect_.bottom - expandedRect_.top;
    if (w <= 0 || h <= 0) {
        expandedRect_ = CalcExpandedRect();
        w = expandedRect_.right - expandedRect_.left;
        h = expandedRect_.bottom - expandedRect_.top;
    }

    EnsureFonts();
    HDC sdc = GetDC(hwnd_);
    expandedDib_.Ensure(sdc, w, h);
    ReleaseDC(hwnd_, sdc);
    if (!expandedDib_.dc || !expandedDib_.bits) return;

    memset(expandedDib_.bits, 0, (size_t)w * (size_t)h * 4);
    int headerH = CalcHeaderHeight();
    int topMaskRows = std::min(h, headerH + 2);
    int bottomMargin = std::min(h, 10);

    // Pass 1: Scrolled grid shapes + icons + razor-sharp ClearType labels
    {
        Gdiplus::Bitmap surface(w, h, w * 4, PixelFormat32bppPARGB, static_cast<BYTE*>(expandedDib_.bits));
        Gdiplus::Graphics g(&surface);
        g.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
        g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
        DrawExpandedGridShapes(g, w, h);
    }
    DrawExpandedGridText(expandedDib_.dc, w, h);

    // Pixel-exact mask: guarantee zero scrolled pixels ever touch header or bottom edge
    if (topMaskRows > 0) {
        memset(expandedDib_.bits, 0, (size_t)w * (size_t)topMaskRows * 4);
    }
    if (bottomMargin > 0 && h > topMaskRows + bottomMargin) {
        BYTE* botPtr = static_cast<BYTE*>(expandedDib_.bits) + (size_t)(h - bottomMargin) * (size_t)w * 4;
        memset(botPtr, 0, (size_t)w * (size_t)bottomMargin * 4);
    }

    // Pass 2: Header divider, buttons, scrollbar & ClearType header title
    {
        Gdiplus::Bitmap surface(w, h, w * 4, PixelFormat32bppPARGB, static_cast<BYTE*>(expandedDib_.bits));
        Gdiplus::Graphics g(&surface);
        g.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
        DrawExpandedHeaderShapes(g, w, h);
    }
    DrawExpandedHeaderText(expandedDib_.dc, w, h);

    if (!expandedSurface_ || expandedSurfW_ != w || expandedSurfH_ != h) {
        expandedSurface_ = comp_->CreateSurface(w, h);
        expandedSurfW_ = w;
        expandedSurfH_ = h;
        auto brush = comp_->Compositor().CreateSurfaceBrush(expandedSurface_);
        brush.Stretch(wuc::CompositionStretch::None);
        expandedVis_.Brush(brush);
        expandedVis_.Size({ (float)w, (float)h });
    }
    comp_->UploadDibToSurface(expandedSurface_, expandedDib_.bits, w, h);
}

void CategoryWindow::SetCategoryMeta(const std::wstring& name, bool pinned) {
    categoryName_ = name;
    pinned_ = pinned;
    if (hwnd_) {
        SetWindowTextW(hwnd_, name.c_str());
        RedrawCollapsedSurface();
        if (pinned_ && !expanded_) ExpandNow();
        else if (expanded_) RedrawExpandedSurface();
    }
}

void CategoryWindow::SetItems(std::vector<DesktopItem> items) {
    CommitInlineRename(false);
    items_ = std::move(items);
    selectedIndices_.clear();
    hoverIndex_ = -1;
    dropHoverIndex_ = -1;
    scrollY_ = std::clamp(scrollY_, 0, CalcMaxScroll());

    if (hwnd_) {
        RedrawCollapsedSurface();
        if (expanded_ && !collapsing_) {
            expandedRect_ = CalcExpandedRect();
            int w = expandedRect_.right - expandedRect_.left;
            int h = expandedRect_.bottom - expandedRect_.top;
            SetWindowPos(hwnd_, nullptr, expandedRect_.left, expandedRect_.top, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
            rootVis_.Size({ (float)w, (float)h });
            cardVis_.Size({ (float)w, (float)h });
            clipGeo_.Size({ (float)w, (float)h });
            borderGeo_.Size({ (float)(w - 1), (float)(h - 1) });
            RedrawExpandedSurface();
        }
    }
}

void CategoryWindow::ApplyConfig(const AppConfig& cfg) {
    cfg_ = &cfg;
    if (!hwnd_) return;

    UpdateGlassVisualAppearance();
    scrollY_ = std::clamp(scrollY_, 0, CalcMaxScroll());
    RedrawCollapsedSurface();

    if (expanded_ && !collapsing_) {
        expandedRect_ = CalcExpandedRect();
        int w = expandedRect_.right - expandedRect_.left;
        int h = expandedRect_.bottom - expandedRect_.top;
        HWND zOrder = cfg.alwaysOnTop ? HWND_TOPMOST : HWND_TOP;
        SetWindowPos(hwnd_, zOrder, expandedRect_.left, expandedRect_.top, w, h, SWP_NOACTIVATE);
        rootVis_.Size({ (float)w, (float)h });
        cardVis_.Size({ (float)w, (float)h });
        clipGeo_.Size({ (float)w, (float)h });
        borderGeo_.Size({ (float)(w - 1), (float)(h - 1) });
        RedrawExpandedSurface();
    } else if (!windowIsExpandedBounds_) {
        SIZE sz = CalcCollapsedSize();
        HWND zOrder = cfg.alwaysOnTop ? HWND_TOPMOST : HWND_BOTTOM;
        SetWindowPos(hwnd_, zOrder, collapsedX_, collapsedY_, sz.cx, sz.cy, SWP_NOACTIVATE);
        rootVis_.Size({ (float)sz.cx, (float)sz.cy });
        cardVis_.Size({ (float)sz.cx, (float)sz.cy });
        clipGeo_.Size({ (float)sz.cx, (float)sz.cy });
        borderGeo_.Size({ (float)(sz.cx - 1), (float)(sz.cy - 1) });
    }
}

void CategoryWindow::SetCollapsedPosition(int x, int y, bool updateWindow) {
    collapsedX_ = x;
    collapsedY_ = y;
    if (updateWindow && hwnd_ && !windowIsExpandedBounds_) {
        SIZE sz = CalcCollapsedSize();
        SetWindowPos(hwnd_, nullptr, collapsedX_, collapsedY_, sz.cx, sz.cy, SWP_NOZORDER | SWP_NOACTIVATE);
    }
}

void CategoryWindow::SetVisible(bool visible) {
    visible_ = visible;
    if (!hwnd_) return;
    ShowWindow(hwnd_, visible ? SW_SHOWNOACTIVATE : SW_HIDE);
    if (visible) {
        UpdateZOrder(expanded_);
    }
}

SIZE CategoryWindow::CalcCollapsedSize() const {
    int s = cfg_ ? cfg_->collapsedSize : 82;
    return { s, s + 22 };
}

RECT CategoryWindow::CalcCollapsedRect() const {
    SIZE sz = CalcCollapsedSize();
    return { collapsedX_, collapsedY_, collapsedX_ + sz.cx, collapsedY_ + sz.cy };
}

int CategoryWindow::CalcCellWidth() const {
    int icon = cfg_ ? cfg_->iconSize : 44;
    return std::max(78, icon + 38);
}

int CategoryWindow::CalcCellHeight() const {
    int icon = cfg_ ? cfg_->iconSize : 44;
    return icon + 44;
}

RECT CategoryWindow::CalcExpandedRect() const {
    int cols = cfg_ ? cfg_->gridColumns : 5;
    int maxRows = cfg_ ? cfg_->maxVisibleRows : 5;
    int count = (int)items_.size();
    int actualCols = std::max(2, std::min(cols, std::max(count, 2)));
    int totalRows = std::max(1, (count + actualCols - 1) / actualCols);
    int visibleRows = std::min(totalRows, maxRows);

    int padX = 14;
    int padBottom = 10;
    int scrollbarW = (totalRows > maxRows) ? 10 : 0;

    int w = std::max(220, padX * 2 + actualCols * CalcCellWidth() + scrollbarW);
    int h = std::max(130, CalcHeaderHeight() + 6 + visibleRows * CalcCellHeight() + padBottom);

    SIZE csz = CalcCollapsedSize();
    POINT anchorCenter = { collapsedX_ + csz.cx / 2, collapsedY_ + csz.cy / 2 };
    RECT wa = GetWorkAreaForPoint(anchorCenter);

    // Original beloved in-place expansion anchored right at the collapsed tile!
    int left = collapsedX_;
    if (anchorCenter.x > (wa.left + wa.right) / 2) {
        left = collapsedX_ + csz.cx - w;
    }
    int top = collapsedY_;
    if (anchorCenter.y > (wa.top + wa.bottom) / 2) {
        top = collapsedY_ + csz.cy - h;
    }

    if (left + w > wa.right - 8) left = wa.right - 8 - w;
    if (left < wa.left + 8) left = wa.left + 8;
    if (top + h > wa.bottom - 8) top = wa.bottom - 8 - h;
    if (top < wa.top + 8) top = wa.top + 8;

    return { left, top, left + w, top + h };
}

int CategoryWindow::CalcMaxScroll() const {
    if (!cfg_) return 0;
    int cols = std::max(2, std::min(cfg_->gridColumns, std::max((int)items_.size(), 2)));
    int totalRows = ((int)items_.size() + cols - 1) / cols;
    int visibleRows = std::min(totalRows, cfg_->maxVisibleRows);
    return std::max(0, totalRows - visibleRows) * CalcCellHeight();
}

RECT CategoryWindow::GetItemRect(int index) const {
    if (index < 0 || index >= (int)items_.size()) return { 0, 0, 0, 0 };
    int cols = std::max(2, std::min(cfg_->gridColumns, std::max((int)items_.size(), 2)));
    int col = index % cols;
    int row = index / cols;
    int cw = CalcCellWidth();
    int ch = CalcCellHeight();
    int x = 14 + col * cw;
    int y = CalcHeaderHeight() + 6 + row * ch - scrollY_;
    return { x, y, x + cw, y + ch };
}

int CategoryWindow::HitTestItem(POINT pt) const {
    if (!expanded_ || pt.y < CalcHeaderHeight()) return -1;
    for (int i = 0; i < (int)items_.size(); ++i) {
        RECT r = GetItemRect(i);
        if (PtInRect(&r, pt)) return i;
    }
    return -1;
}

RECT CategoryWindow::GetPinButtonRect() const {
    int w = expandedRect_.right - expandedRect_.left;
    return { w - 60, 6, w - 34, 28 };
}

RECT CategoryWindow::GetSettingsButtonRect() const {
    int w = expandedRect_.right - expandedRect_.left;
    return { w - 32, 6, w - 8, 28 };
}

void CategoryWindow::UpdateZOrder(bool raise) {
    if (!hwnd_) return;
    if (cfg_->alwaysOnTop) {
        SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    } else if (raise) {
        SetWindowPos(hwnd_, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    } else {
        SetWindowPos(hwnd_, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
}

// ---------- GPU DWM-Locked Native Refresh-Rate In-Place Morph ----------

void CategoryWindow::ExpandNow() {
    if (!hwnd_ || !comp_ || !comp_->IsReady() || !cardVis_) return;
    KillTimer(hwnd_, kTimerExpand);
    KillTimer(hwnd_, kTimerCollapse);
    if (expanded_ && !collapsing_) return;

    if (cb_.onBeforeExpand) cb_.onBeforeExpand(categoryId_);

    ++animGen_;
    bool reversingMidCollapse = windowIsExpandedBounds_;
    expanded_ = true;
    collapsing_ = false;
    scrollY_ = 0;

    SIZE csz = CalcCollapsedSize();
    float tw = (float)csz.cx;
    float th = (float)csz.cy;

    if (!reversingMidCollapse) {
        expandedRect_ = CalcExpandedRect();
    }
    int ew = expandedRect_.right - expandedRect_.left;
    int eh = expandedRect_.bottom - expandedRect_.top;
    float few = (float)ew;
    float feh = (float)eh;
    float relX = (float)(collapsedX_ - expandedRect_.left);
    float relY = (float)(collapsedY_ - expandedRect_.top);

    // Upload crisp expanded content to GPU surface BEFORE starting GPU animation
    RedrawExpandedSurface();

    auto c = comp_->Compositor();
    auto ease = c.CreateCubicBezierEasingFunction({ 0.16f, 0.90f }, { 0.24f, 1.0f });
    auto fadeEase = c.CreateCubicBezierEasingFunction({ 0.25f, 0.1f }, { 0.25f, 1.0f });
    auto dur = std::chrono::milliseconds(kExpandAnimMs);

    if (!reversingMidCollapse) {
        // Expand transparent WS_EX_NOREDIRECTIONBITMAP canvas ONCE to final size (0 flashes!)
        windowIsExpandedBounds_ = true;
        HWND zOrder = cfg_->alwaysOnTop ? HWND_TOPMOST : HWND_TOP;
        SetWindowPos(hwnd_, zOrder, expandedRect_.left, expandedRect_.top, ew, eh, SWP_NOACTIVATE);
        rootVis_.Size({ few, feh });
        cardVis_.Offset({ relX, relY, 0.0f });
        cardVis_.Size({ tw, th });
        clipGeo_.Size({ tw, th });
        borderGeo_.Size({ tw - 1.0f, th - 1.0f });
        collapsedVis_.Offset({ 0.0f, 0.0f, 0.0f });
        expandedVis_.CenterPoint({ few * 0.5f, feh * 0.5f, 0.0f });
    } else {
        UpdateZOrder(true);
    }

    UpdateBorderHighlight();

    // 1. GPU Card Offset: collapsed corner -> (0, 0)
    auto offAnim = c.CreateVector3KeyFrameAnimation();
    offAnim.Duration(dur);
    if (!reversingMidCollapse) offAnim.InsertKeyFrame(0.0f, { relX, relY, 0.0f });
    offAnim.InsertKeyFrame(1.0f, { 0.0f, 0.0f, 0.0f }, ease);
    cardVis_.StartAnimation(L"Offset", offAnim);

    // 2. GPU Card Size & Rounded Frosted-Glass Clip Size: tile -> expanded
    auto sizeAnim = c.CreateVector2KeyFrameAnimation();
    sizeAnim.Duration(dur);
    if (!reversingMidCollapse) sizeAnim.InsertKeyFrame(0.0f, { tw, th });
    sizeAnim.InsertKeyFrame(1.0f, { few, feh }, ease);
    cardVis_.StartAnimation(L"Size", sizeAnim);
    clipGeo_.StartAnimation(L"Size", sizeAnim);

    // 3. GPU Vector Border Size: crisp 1px rim at every frame
    auto borderAnim = c.CreateVector2KeyFrameAnimation();
    borderAnim.Duration(dur);
    if (!reversingMidCollapse) borderAnim.InsertKeyFrame(0.0f, { tw - 1.0f, th - 1.0f });
    borderAnim.InsertKeyFrame(1.0f, { few - 1.0f, feh - 1.0f }, ease);
    borderGeo_.StartAnimation(L"Size", borderAnim);

    // 4. Keep collapsed 2x2 tile pinned in-place at its desktop origin while fading out rapidly
    auto colOffAnim = c.CreateVector3KeyFrameAnimation();
    colOffAnim.Duration(dur);
    if (!reversingMidCollapse) colOffAnim.InsertKeyFrame(0.0f, { 0.0f, 0.0f, 0.0f });
    colOffAnim.InsertKeyFrame(1.0f, { relX, relY, 0.0f }, ease);
    collapsedVis_.StartAnimation(L"Offset", colOffAnim);

    auto colOpAnim = c.CreateScalarKeyFrameAnimation();
    colOpAnim.Duration(std::chrono::milliseconds(90));
    colOpAnim.InsertKeyFrame(1.0f, 0.0f, fadeEase);
    collapsedVis_.StartAnimation(L"Opacity", colOpAnim);

    // 5. Cross-fade + gentle bloom-scale expanded icons in smoothly
    auto expOpAnim = c.CreateScalarKeyFrameAnimation();
    expOpAnim.Duration(std::chrono::milliseconds(175));
    if (!reversingMidCollapse) {
        expOpAnim.InsertKeyFrame(0.0f, 0.0f);
        expOpAnim.InsertKeyFrame(0.18f, 0.0f);
    }
    expOpAnim.InsertKeyFrame(1.0f, 1.0f, fadeEase);
    expandedVis_.StartAnimation(L"Opacity", expOpAnim);

    auto scaleAnim = c.CreateVector3KeyFrameAnimation();
    scaleAnim.Duration(dur);
    if (!reversingMidCollapse) scaleAnim.InsertKeyFrame(0.0f, { 0.94f, 0.94f, 1.0f });
    scaleAnim.InsertKeyFrame(1.0f, { 1.0f, 1.0f, 1.0f }, ease);
    expandedVis_.StartAnimation(L"Scale", scaleAnim);
}

void CategoryWindow::CollapseNow() {
    if (!hwnd_ || !comp_ || !comp_->IsReady() || !cardVis_) return;
    if (pinned_ || contextMenuOpen_ || oleDraggingOut_ || renameEdit_) return;
    KillTimer(hwnd_, kTimerExpand);
    KillTimer(hwnd_, kTimerCollapse);
    if (!expanded_ && !windowIsExpandedBounds_) return;
    if (collapsing_) return;

    CommitInlineRename(false);
    selectedIndices_.clear();
    hoverIndex_ = -1;
    hoverPinBtn_ = false;
    hoverSettingsBtn_ = false;

    ++animGen_;
    UINT myGen = animGen_;
    expanded_ = false;
    collapsing_ = true;
    UpdateBorderHighlight();

    SIZE csz = CalcCollapsedSize();
    float tw = (float)csz.cx;
    float th = (float)csz.cy;
    float relX = (float)(collapsedX_ - expandedRect_.left);
    float relY = (float)(collapsedY_ - expandedRect_.top);

    auto c = comp_->Compositor();
    auto ease = c.CreateCubicBezierEasingFunction({ 0.25f, 1.0f }, { 0.5f, 1.0f });
    auto fadeEase = c.CreateCubicBezierEasingFunction({ 0.25f, 0.1f }, { 0.25f, 1.0f });
    auto dur = std::chrono::milliseconds(kCollapseAnimMs);

    // Wrap GPU reverse morph in a ScopedBatch so HWND only shrinks AFTER the visual finishes morphing!
    auto batch = c.CreateScopedBatch(wuc::CompositionBatchTypes::Animation);

    auto offAnim = c.CreateVector3KeyFrameAnimation();
    offAnim.Duration(dur);
    offAnim.InsertKeyFrame(1.0f, { relX, relY, 0.0f }, ease);
    cardVis_.StartAnimation(L"Offset", offAnim);

    auto sizeAnim = c.CreateVector2KeyFrameAnimation();
    sizeAnim.Duration(dur);
    sizeAnim.InsertKeyFrame(1.0f, { tw, th }, ease);
    cardVis_.StartAnimation(L"Size", sizeAnim);
    clipGeo_.StartAnimation(L"Size", sizeAnim);

    auto borderAnim = c.CreateVector2KeyFrameAnimation();
    borderAnim.Duration(dur);
    borderAnim.InsertKeyFrame(1.0f, { tw - 1.0f, th - 1.0f }, ease);
    borderGeo_.StartAnimation(L"Size", borderAnim);

    auto expOpAnim = c.CreateScalarKeyFrameAnimation();
    expOpAnim.Duration(std::chrono::milliseconds(110));
    expOpAnim.InsertKeyFrame(1.0f, 0.0f, fadeEase);
    expandedVis_.StartAnimation(L"Opacity", expOpAnim);

    auto scaleAnim = c.CreateVector3KeyFrameAnimation();
    scaleAnim.Duration(dur);
    scaleAnim.InsertKeyFrame(1.0f, { 0.94f, 0.94f, 1.0f }, ease);
    expandedVis_.StartAnimation(L"Scale", scaleAnim);

    auto colOffAnim = c.CreateVector3KeyFrameAnimation();
    colOffAnim.Duration(dur);
    colOffAnim.InsertKeyFrame(1.0f, { 0.0f, 0.0f, 0.0f }, ease);
    collapsedVis_.StartAnimation(L"Offset", colOffAnim);

    auto colOpAnim = c.CreateScalarKeyFrameAnimation();
    colOpAnim.Duration(dur);
    colOpAnim.InsertKeyFrame(0.35f, 0.0f);
    colOpAnim.InsertKeyFrame(1.0f, 1.0f, fadeEase);
    collapsedVis_.StartAnimation(L"Opacity", colOpAnim);

    batch.End();

    HWND targetHwnd = hwnd_;
    batch.Completed([targetHwnd, myGen](auto const&, auto const&) {
        if (IsWindow(targetHwnd)) {
            PostMessageW(targetHwnd, WM_APP_COLLAPSE_DONE, (WPARAM)myGen, 0);
        }
    });
}

void CategoryWindow::FinishCollapseToCollapsedRect() {
    if (!hwnd_ || !cardVis_) return;
    collapsing_ = false;
    windowIsExpandedBounds_ = false;
    scrollY_ = 0;

    SIZE csz = CalcCollapsedSize();
    float tw = (float)csz.cx;
    float th = (float)csz.cy;

    // Stop animations & snap visual back to local (0,0) in lockstep with HWND shrinking back to 82x104
    cardVis_.StopAnimation(L"Offset");
    cardVis_.StopAnimation(L"Size");
    clipGeo_.StopAnimation(L"Size");
    borderGeo_.StopAnimation(L"Size");
    collapsedVis_.StopAnimation(L"Offset");
    collapsedVis_.StopAnimation(L"Opacity");
    expandedVis_.StopAnimation(L"Opacity");
    expandedVis_.StopAnimation(L"Scale");

    cardVis_.Offset({ 0.0f, 0.0f, 0.0f });
    cardVis_.Size({ tw, th });
    clipGeo_.Size({ tw, th });
    borderGeo_.Size({ tw - 1.0f, th - 1.0f });
    rootVis_.Size({ tw, th });
    collapsedVis_.Offset({ 0.0f, 0.0f, 0.0f });
    collapsedVis_.Opacity(1.0f);
    expandedVis_.Opacity(0.0f);
    expandedVis_.Scale({ 1.0f, 1.0f, 1.0f });

    HWND zOrder = cfg_->alwaysOnTop ? HWND_TOPMOST : HWND_BOTTOM;
    SetWindowPos(hwnd_, zOrder, collapsedX_, collapsedY_, csz.cx, csz.cy, SWP_NOACTIVATE);

    // Free expanded surface & DIB when collapsed to keep idle RAM ultra-low!
    expandedVis_.Brush(nullptr);
    expandedSurface_ = nullptr;
    expandedSurfW_ = expandedSurfH_ = 0;
    expandedDib_.Release();
    if (comp_) comp_->TrimGpuMemory();
    TrimWorkingSet();
}

// ---------- Drawing Shapes & ClearType Text ----------

void CategoryWindow::DrawCollapsedShapes(Gdiplus::Graphics& g, int w, int h) {
    int pad = 8;
    int boxW = w - pad * 2;
    int boxH = std::max(32, h - 28 - pad);
    int boxS = std::min(boxW, boxH);
    int boxX = (w - boxS) / 2;
    int boxY = pad;

    Gdiplus::GraphicsPath innerPath;
    AddRoundedRectPath(innerPath, (float)boxX, (float)boxY, (float)boxS, (float)boxS, 10.0f);
    Gdiplus::SolidBrush innerBrush(cfg_->lightText ? Gdiplus::Color(30, 255, 255, 255)
                                                   : Gdiplus::Color(38, 0, 0, 0));
    g.FillPath(&innerBrush, &innerPath);

    int miniPad = 5;
    int gap = 4;
    int cell = (boxS - miniPad * 2 - gap) / 2;
    int cacheSz = std::max(48, cfg_->iconSize);
    int showCount = std::min(4, (int)items_.size());
    for (int i = 0; i < showCount; ++i) {
        int r = i / 2;
        int c = i % 2;
        int ix = boxX + miniPad + c * (cell + gap);
        int iy = boxY + miniPad + r * (cell + gap);
        auto bmp = iconCache_->GetIcon(items_[i].fullPath, cacheSz, cfg_->showImageThumbnails);
        if (bmp) {
            g.DrawImage(bmp.get(), ix, iy, cell, cell);
        }
    }

    if (!items_.empty()) {
        std::wstring countStr = std::to_wstring(items_.size());
        float badgeW = countStr.size() >= 2 ? 24.0f : 18.0f;
        float badgeH = 16.0f;
        float bx = (float)(w - badgeW - 5);
        float by = 5.0f;
        Gdiplus::GraphicsPath bp;
        AddRoundedRectPath(bp, bx, by, badgeW, badgeH, 8.0f);
        Gdiplus::SolidBrush badgeBg(Gdiplus::Color(225, (BYTE)cfg_->accentR, (BYTE)cfg_->accentG, (BYTE)cfg_->accentB));
        g.FillPath(&badgeBg, &bp);
    }
}

void CategoryWindow::DrawCollapsedText(HDC memDC, int w, int h) {
    int pad = 8;
    int boxW = w - pad * 2;
    int boxH = std::max(32, h - 28 - pad);
    int boxS = std::min(boxW, boxH);
    int boxX = (w - boxS) / 2;
    int boxY = pad;

    COLORREF txtCol = RGB(cfg_->textR, cfg_->textG, cfg_->textB);

    if (items_.empty()) {
        RECT rc = { boxX, boxY, boxX + boxS, boxY + boxS };
        DrawGlassText(memDC, fontTitle_, L"+", rc, txtCol,
                      DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, false);
    } else {
        std::wstring countStr = std::to_wstring(items_.size());
        int badgeW = countStr.size() >= 2 ? 24 : 18;
        int badgeH = 16;
        int bx = w - badgeW - 5;
        int by = 5;
        RECT brc = { bx, by, bx + badgeW, by + badgeH };
        DrawGlassText(memDC, fontBadge_, countStr, brc, RGB(255, 255, 255),
                      DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, false);
    }

    RECT textRc = { 4, boxY + boxS + 3, w - 4, h - 2 };
    DrawGlassText(memDC, fontLabel_, categoryName_, textRc, txtCol,
                  DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
                  cfg_->lightText);
}

void CategoryWindow::DrawExpandedGridShapes(Gdiplus::Graphics& g, int w, int h) {
    int headerH = CalcHeaderHeight();
    g.SetClip(Gdiplus::Rect(6, headerH + 2, w - 12, std::max(1, h - headerH - 12)));

    int iconSz = cfg_->iconSize;
    int cacheSz = std::max(48, iconSz);
    for (int i = 0; i < (int)items_.size(); ++i) {
        RECT cell = GetItemRect(i);
        if (cell.bottom <= headerH + 2 || cell.top >= h - 10) continue;

        bool isSelected = selectedIndices_.count(i) > 0;
        bool isHovered = (i == hoverIndex_);
        bool isDropHover = (i == dropHoverIndex_);

        if (isSelected || isHovered || isDropHover) {
            Gdiplus::GraphicsPath cp;
            AddRoundedRectPath(cp, (float)(cell.left + 2), (float)(cell.top + 2),
                               (float)(cell.right - cell.left - 4), (float)(cell.bottom - cell.top - 4), 8.0f);
            Gdiplus::Color fillCol;
            if (isDropHover) {
                fillCol = Gdiplus::Color(125, (BYTE)cfg_->accentR, (BYTE)cfg_->accentG, (BYTE)cfg_->accentB);
            } else if (isSelected) {
                fillCol = Gdiplus::Color(95, (BYTE)cfg_->accentR, (BYTE)cfg_->accentG, (BYTE)cfg_->accentB);
            } else {
                fillCol = cfg_->lightText ? Gdiplus::Color(38, 255, 255, 255) : Gdiplus::Color(28, 0, 0, 0);
            }
            Gdiplus::SolidBrush fb(fillCol);
            g.FillPath(&fb, &cp);

            if (isSelected || isDropHover) {
                Gdiplus::Pen sp(Gdiplus::Color(180, (BYTE)cfg_->accentR, (BYTE)cfg_->accentG, (BYTE)cfg_->accentB), 1.1f);
                g.DrawPath(&sp, &cp);
            }
        }

        int ix = cell.left + ((cell.right - cell.left) - iconSz) / 2;
        int iy = cell.top + 7;
        auto bmp = iconCache_->GetIcon(items_[i].fullPath, cacheSz, cfg_->showImageThumbnails);
        if (bmp) {
            g.DrawImage(bmp.get(), ix, iy, iconSz, iconSz);
        }
    }

    g.ResetClip();
}

void CategoryWindow::DrawExpandedGridText(HDC memDC, int w, int h) {
    int headerH = CalcHeaderHeight();
    COLORREF txtCol = RGB(cfg_->textR, cfg_->textG, cfg_->textB);

    if (items_.empty()) {
        RECT emptyRc = { 10, headerH + 10, w - 10, h - 10 };
        DrawGlassText(memDC, fontLabel_, L"将图标拖入此处即可归类", emptyRc, txtCol,
                      DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, cfg_->lightText);
        return;
    }

    int iconSz = cfg_->iconSize;
    for (int i = 0; i < (int)items_.size(); ++i) {
        if (i == renamingIndex_) continue;
        RECT cell = GetItemRect(i);
        if (cell.bottom <= headerH + 2 || cell.top >= h - 10) continue;

        int iy = cell.top + 7;
        RECT textRc = { cell.left + 3, iy + iconSz + 4, cell.right - 3, cell.bottom - 2 };
        if (textRc.bottom <= headerH + 2 || textRc.top >= h - 10) continue;

        DrawGlassText(memDC, fontLabel_, items_[i].displayName, textRc, txtCol,
                      DT_CENTER | DT_TOP | DT_WORDBREAK | DT_EDITCONTROL | DT_NOPREFIX,
                      cfg_->lightText);
    }
}

void CategoryWindow::DrawExpandedHeaderShapes(Gdiplus::Graphics& g, int w, int h) {
    int headerH = CalcHeaderHeight();

    Gdiplus::Pen divPen(cfg_->lightText ? Gdiplus::Color(35, 255, 255, 255) : Gdiplus::Color(35, 0, 0, 0), 1.0f);
    g.DrawLine(&divPen, 12.0f, (float)headerH, (float)(w - 12), (float)headerH);

    auto drawBtnBg = [&](RECT r, bool active, bool hovered) {
        if (!hovered && !active) return;
        Gdiplus::GraphicsPath bp;
        AddRoundedRectPath(bp, (float)r.left, (float)r.top, (float)(r.right - r.left), (float)(r.bottom - r.top), 6.0f);
        Gdiplus::SolidBrush bg(active
            ? Gdiplus::Color(150, (BYTE)cfg_->accentR, (BYTE)cfg_->accentG, (BYTE)cfg_->accentB)
            : (cfg_->lightText ? Gdiplus::Color(45, 255, 255, 255) : Gdiplus::Color(35, 0, 0, 0)));
        g.FillPath(&bg, &bp);
    };
    drawBtnBg(GetPinButtonRect(), pinned_, hoverPinBtn_);
    drawBtnBg(GetSettingsButtonRect(), false, hoverSettingsBtn_);

    int maxScroll = CalcMaxScroll();
    if (maxScroll > 0) {
        float trackTop = (float)(headerH + 8);
        float trackH = (float)(h - headerH - 18);
        float viewH = (float)(h - headerH - 16);
        float contentH = viewH + (float)maxScroll;
        float thumbH = std::max(28.0f, trackH * (viewH / contentH));
        float thumbY = trackTop + (trackH - thumbH) * ((float)scrollY_ / (float)maxScroll);

        Gdiplus::GraphicsPath sp;
        AddRoundedRectPath(sp, (float)(w - 9), thumbY, 4.5f, thumbH, 2.25f);
        Gdiplus::SolidBrush sb(cfg_->lightText ? Gdiplus::Color(115, 255, 255, 255)
                                               : Gdiplus::Color(95, 0, 0, 0));
        g.FillPath(&sb, &sp);
    }
}

void CategoryWindow::DrawExpandedHeaderText(HDC memDC, int w, int /*h*/) {
    int headerH = CalcHeaderHeight();
    COLORREF txtCol = RGB(cfg_->textR, cfg_->textG, cfg_->textB);

    std::wstring title = categoryName_ + L" (" + std::to_wstring(items_.size()) + L")";
    RECT titleRc = { 14, 2, w - 70, headerH };
    DrawGlassText(memDC, fontTitle_, title, titleRc, txtCol,
                  DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX,
                  cfg_->lightText);

    DrawGlassText(memDC, fontSymbol_, pinned_ ? L"●" : L"○", GetPinButtonRect(), txtCol,
                  DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, false);
    DrawGlassText(memDC, fontSymbol_, L"⚙", GetSettingsButtonRect(), txtCol,
                  DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX, false);
}

// ---------- Interaction ----------

void CategoryWindow::OnMouseMove(POINT pt) {
    if (!trackingMouse_) {
        TRACKMOUSEEVENT tme = { sizeof(tme), TME_LEAVE, hwnd_, 0 };
        TrackMouseEvent(&tme);
        trackingMouse_ = true;
    }

    if (draggingWindow_) {
        POINT cur = {};
        GetCursorPos(&cur);
        int dx = cur.x - dragWinStartCursor_.x;
        int dy = cur.y - dragWinStartCursor_.y;
        int newX = dragWinStartPos_.x + dx;
        int newY = dragWinStartPos_.y + dy;
        collapsedX_ = dragWinStartCollapsed_.x + dx;
        collapsedY_ = dragWinStartCollapsed_.y + dy;
        if (windowIsExpandedBounds_) {
            int ew = expandedRect_.right - expandedRect_.left;
            int eh = expandedRect_.bottom - expandedRect_.top;
            expandedRect_ = { newX, newY, newX + ew, newY + eh };
        }
        SetWindowPos(hwnd_, nullptr, newX, newY, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        return;
    }

    // Native OLE Drag & Drop for selected desktop icons
    if (pendingItemDrag_ && pendingDragIndex_ >= 0 && pendingDragIndex_ < (int)items_.size()) {
        int dragX = GetSystemMetrics(SM_CXDRAG);
        int dragY = GetSystemMetrics(SM_CYDRAG);
        if (std::abs(pt.x - pendingDragStartPt_.x) >= dragX || std::abs(pt.y - pendingDragStartPt_.y) >= dragY) {
            pendingItemDrag_ = false;
            auto paths = GetSelectedPaths();
            auto names = GetSelectedFileNames();
            if (!paths.empty()) {
                oleDraggingOut_ = true;
                StartNativeDragDrop(hwnd_, categoryId_, paths, names);
                oleDraggingOut_ = false;
                if (cb_.onRequestRefresh) cb_.onRequestRefresh();

                POINT cur = {};
                GetCursorPos(&cur);
                RECT wr = {};
                GetWindowRect(hwnd_, &wr);
                if (!PtInRect(&wr, cur) && !pinned_) {
                    SetTimer(hwnd_, kTimerCollapse, (UINT)cfg_->collapseDelayMs, nullptr);
                }
            }
            return;
        }
    }

    KillTimer(hwnd_, kTimerCollapse);

    // Smoothly reverse mid-collapse if user moves cursor back in!
    if (collapsing_) {
        ExpandNow();
        return;
    }

    if (!expanded_) {
        if (!tileHovered_) {
            tileHovered_ = true;
            UpdateBorderHighlight();
        }
        SetTimer(hwnd_, kTimerExpand, (UINT)std::max(10, cfg_->expandDelayMs), nullptr);
        return;
    }

    RECT pinRc = GetPinButtonRect();
    RECT setRc = GetSettingsButtonRect();
    bool newPin = PtInRect(&pinRc, pt) != FALSE;
    bool newSet = PtInRect(&setRc, pt) != FALSE;
    int newHover = HitTestItem(pt);

    if (newHover != hoverIndex_ || newPin != hoverPinBtn_ || newSet != hoverSettingsBtn_) {
        hoverIndex_ = newHover;
        hoverPinBtn_ = newPin;
        hoverSettingsBtn_ = newSet;
        RedrawExpandedSurface();
    }
}

void CategoryWindow::OnMouseLeave() {
    trackingMouse_ = false;
    KillTimer(hwnd_, kTimerExpand);

    if (tileHovered_) {
        tileHovered_ = false;
        UpdateBorderHighlight();
    }
    if (hoverIndex_ != -1 || hoverPinBtn_ || hoverSettingsBtn_) {
        hoverIndex_ = -1;
        hoverPinBtn_ = false;
        hoverSettingsBtn_ = false;
        if (expanded_) RedrawExpandedSurface();
    }

    if (expanded_ && !pinned_ && !contextMenuOpen_ && !oleDraggingOut_ && !draggingWindow_ && !renameEdit_) {
        SetTimer(hwnd_, kTimerCollapse, (UINT)std::max(80, cfg_->collapseDelayMs), nullptr);
    }
}

void CategoryWindow::OnLButtonDown(POINT pt, WPARAM keys) {
    CommitInlineRename(true);
    SetFocus(hwnd_);

    if (!expanded_) {
        KillTimer(hwnd_, kTimerExpand);
        draggingWindow_ = true;
        GetCursorPos(&dragWinStartCursor_);
        dragWinStartPos_ = { collapsedX_, collapsedY_ };
        dragWinStartCollapsed_ = { collapsedX_, collapsedY_ };
        SetCapture(hwnd_);
        return;
    }

    RECT pinRc = GetPinButtonRect();
    if (PtInRect(&pinRc, pt)) {
        pinned_ = !pinned_;
        if (cb_.onPinnedChanged) cb_.onPinnedChanged(categoryId_, pinned_);
        RedrawExpandedSurface();
        return;
    }
    RECT setRc = GetSettingsButtonRect();
    if (PtInRect(&setRc, pt)) {
        if (cb_.onRequestOpenSettings) cb_.onRequestOpenSettings();
        return;
    }

    if (pt.y < CalcHeaderHeight()) {
        draggingWindow_ = true;
        GetCursorPos(&dragWinStartCursor_);
        RECT wr = {};
        GetWindowRect(hwnd_, &wr);
        dragWinStartPos_ = { wr.left, wr.top };
        dragWinStartCollapsed_ = { collapsedX_, collapsedY_ };
        SetCapture(hwnd_);
        return;
    }

    int idx = HitTestItem(pt);
    if (idx >= 0) {
        bool ctrl = (keys & MK_CONTROL) != 0;
        bool shift = (keys & MK_SHIFT) != 0;

        if (ctrl) {
            if (selectedIndices_.count(idx)) selectedIndices_.erase(idx);
            else selectedIndices_.insert(idx);
            lastClickedIndex_ = idx;
        } else if (shift && lastClickedIndex_ >= 0) {
            selectedIndices_.clear();
            int lo = std::min(lastClickedIndex_, idx);
            int hi = std::max(lastClickedIndex_, idx);
            for (int i = lo; i <= hi; ++i) selectedIndices_.insert(i);
        } else {
            if (selectedIndices_.count(idx) == 0) {
                selectedIndices_.clear();
                selectedIndices_.insert(idx);
            }
            lastClickedIndex_ = idx;
        }

        pendingItemDrag_ = true;
        pendingDragIndex_ = idx;
        pendingDragStartPt_ = pt;
        RedrawExpandedSurface();
    } else if (!selectedIndices_.empty()) {
        selectedIndices_.clear();
        RedrawExpandedSurface();
    }
}

void CategoryWindow::OnLButtonUp() {
    pendingItemDrag_ = false;
    pendingDragIndex_ = -1;
    if (draggingWindow_) {
        draggingWindow_ = false;
        ReleaseCapture();
        if (cb_.onPositionChanged) {
            cb_.onPositionChanged(categoryId_, collapsedX_, collapsedY_);
        }
    }
}

void CategoryWindow::OnLButtonDblClk(POINT pt) {
    if (!expanded_) {
        ExpandNow();
        return;
    }
    int idx = HitTestItem(pt);
    if (idx >= 0 && idx < (int)items_.size()) {
        OpenDesktopItem(hwnd_, items_[idx].fullPath);
        if (!pinned_) CollapseNow();
    }
}

void CategoryWindow::OnRButtonUp(POINT pt) {
    CommitInlineRename(true);
    POINT screenPt = pt;
    ClientToScreen(hwnd_, &screenPt);

    if (!expanded_) {
        ShowCategoryContextMenu(screenPt);
        return;
    }

    int idx = HitTestItem(pt);
    if (idx >= 0 && idx < (int)items_.size()) {
        if (selectedIndices_.count(idx) == 0) {
            selectedIndices_.clear();
            selectedIndices_.insert(idx);
            lastClickedIndex_ = idx;
            RedrawExpandedSurface();
        }

        auto paths = GetSelectedPaths();
        auto fileNames = GetSelectedFileNames();
        if (paths.empty()) return;

        ContextMenuCallbacks cmCb;
        cmCb.onMoveToCategory = [this, fileNames](const std::wstring& targetCatId) {
            if (cb_.onMoveItemsToCategory) cb_.onMoveItemsToCategory(fileNames, targetCatId);
        };
        cmCb.onRequestInlineRename = [this, idx]() { BeginInlineRename(idx); };
        cmCb.onRefreshNeeded = [this]() { if (cb_.onRequestRefresh) cb_.onRequestRefresh(); };

        contextMenuOpen_ = true;
        KillTimer(hwnd_, kTimerCollapse);
        ShowNativeContextMenu(hwnd_, screenPt, paths, cb_.getAllCategories(), categoryId_, cmCb);
        contextMenuOpen_ = false;

        POINT cur = {};
        GetCursorPos(&cur);
        RECT wr = {};
        GetWindowRect(hwnd_, &wr);
        if (!PtInRect(&wr, cur) && !pinned_ && !renameEdit_) {
            SetTimer(hwnd_, kTimerCollapse, (UINT)cfg_->collapseDelayMs, nullptr);
        }
    } else {
        ShowCategoryContextMenu(screenPt);
    }
}

void CategoryWindow::ShowCategoryContextMenu(POINT screenPt) {
    HMENU hMenu = CreatePopupMenu();
    constexpr UINT kCmdPin = 1;
    constexpr UINT kCmdRefresh = 2;
    constexpr UINT kCmdPaste = 3;
    constexpr UINT kCmdSettings = 4;
    constexpr UINT kCmdToggleNative = 5;
    constexpr UINT kCmdExit = 6;

    AppendMenuW(hMenu, MF_STRING | (pinned_ ? MF_CHECKED : 0), kCmdPin, L"固定展开此分类");
    AppendMenuW(hMenu, MF_STRING, kCmdRefresh, L"刷新桌面图标");
    if (IsClipboardFormatAvailable(CF_HDROP)) {
        AppendMenuW(hMenu, MF_STRING, kCmdPaste, L"粘贴文件到此分类 (Ctrl+V)");
    }
    AppendMenuW(hMenu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(hMenu, MF_STRING, kCmdSettings, L"外观与分类设置...");
    AppendMenuW(hMenu, MF_STRING | (cfg_->hideNativeDesktopIcons ? MF_CHECKED : 0), kCmdToggleNative, L"隐藏原生桌面图标");
    AppendMenuW(hMenu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(hMenu, MF_STRING, kCmdExit, L"退出 DeskGlass");

    contextMenuOpen_ = true;
    KillTimer(hwnd_, kTimerCollapse);
    SetForegroundWindow(hwnd_);
    UINT cmd = TrackPopupMenuEx(hMenu, TPM_RETURNCMD | TPM_RIGHTBUTTON, screenPt.x, screenPt.y, hwnd_, nullptr);
    DestroyMenu(hMenu);
    contextMenuOpen_ = false;

    switch (cmd) {
        case kCmdPin:
            pinned_ = !pinned_;
            if (cb_.onPinnedChanged) cb_.onPinnedChanged(categoryId_, pinned_);
            if (pinned_) ExpandNow();
            else if (expanded_) RedrawExpandedSurface();
            break;
        case kCmdRefresh:
            if (cb_.onRequestRefresh) cb_.onRequestRefresh();
            break;
        case kCmdPaste: {
            std::vector<std::wstring> pasted;
            if (PasteFromClipboardToDesktop(hwnd_, cb_.getUserDesktopPath(), pasted) && !pasted.empty()) {
                if (cb_.onMoveItemsToCategory) cb_.onMoveItemsToCategory(pasted, categoryId_);
            }
            break;
        }
        case kCmdSettings:
            if (cb_.onRequestOpenSettings) cb_.onRequestOpenSettings();
            break;
        case kCmdToggleNative:
            if (cb_.onRequestToggleNativeIcons) cb_.onRequestToggleNativeIcons();
            break;
        case kCmdExit:
            if (cb_.onRequestExit) cb_.onRequestExit();
            break;
        default:
            break;
    }
}

void CategoryWindow::OnMouseWheel(int delta) {
    if (!expanded_) return;
    int maxScroll = CalcMaxScroll();
    if (maxScroll <= 0) return;
    int step = -(delta / WHEEL_DELTA) * 44;
    int next = std::clamp(scrollY_ + step, 0, maxScroll);
    if (next != scrollY_) {
        scrollY_ = next;
        RedrawExpandedSurface();
    }
}

void CategoryWindow::OnKeyDown(WPARAM vk) {
    if (!expanded_) return;
    bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;

    if (vk == VK_RETURN && !selectedIndices_.empty()) {
        for (int idx : selectedIndices_) {
            if (idx >= 0 && idx < (int)items_.size()) OpenDesktopItem(hwnd_, items_[idx].fullPath);
        }
        if (!pinned_) CollapseNow();
    } else if (vk == VK_F2 && selectedIndices_.size() == 1) {
        BeginInlineRename(*selectedIndices_.begin());
    } else if (vk == VK_DELETE && !selectedIndices_.empty()) {
        if (DeleteItemsToRecycleBin(hwnd_, GetSelectedPaths(), shift)) {
            if (cb_.onRequestRefresh) cb_.onRequestRefresh();
        }
    } else if (ctrl && vk == 'C' && !selectedIndices_.empty()) {
        CopyPathsToClipboard(hwnd_, GetSelectedPaths(), false);
    } else if (ctrl && vk == 'X' && !selectedIndices_.empty()) {
        CopyPathsToClipboard(hwnd_, GetSelectedPaths(), true);
    } else if (ctrl && vk == 'V') {
        std::vector<std::wstring> pasted;
        if (PasteFromClipboardToDesktop(hwnd_, cb_.getUserDesktopPath(), pasted) && !pasted.empty()) {
            if (cb_.onMoveItemsToCategory) cb_.onMoveItemsToCategory(pasted, categoryId_);
        }
    } else if (ctrl && vk == 'A') {
        selectedIndices_.clear();
        for (int i = 0; i < (int)items_.size(); ++i) selectedIndices_.insert(i);
        RedrawExpandedSurface();
    } else if (vk == VK_F5) {
        if (cb_.onRequestRefresh) cb_.onRequestRefresh();
    } else if (vk == VK_ESCAPE) {
        if (!pinned_) CollapseNow();
    }
}

void CategoryWindow::BeginInlineRename(int itemIndex) {
    CommitInlineRename(false);
    if (itemIndex < 0 || itemIndex >= (int)items_.size() || !expanded_) return;

    renamingIndex_ = itemIndex;
    RECT cell = GetItemRect(itemIndex);
    int iconSz = cfg_->iconSize;
    POINT topLeft = { cell.left + 2, cell.top + 7 + iconSz + 2 };
    ClientToScreen(hwnd_, &topLeft);

    // Owned WS_POPUP EDIT renders cleanly on top of WS_EX_NOREDIRECTIONBITMAP GPU windows
    renameEdit_ = CreateWindowExW(
        WS_EX_TOOLWINDOW | WS_EX_TOPMOST,
        L"EDIT", items_[itemIndex].displayName.c_str(),
        WS_POPUP | WS_VISIBLE | WS_BORDER | ES_CENTER | ES_AUTOHSCROLL,
        topLeft.x, topLeft.y, cell.right - cell.left - 4, 24,
        hwnd_, nullptr, GetModuleHandleW(nullptr), nullptr);

    HFONT hFont = CreateFontW(-12, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                              DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                              CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");
    SendMessageW(renameEdit_, WM_SETFONT, (WPARAM)hFont, TRUE);
    SetWindowSubclass(renameEdit_, RenameEditProc, 1, reinterpret_cast<DWORD_PTR>(this));

    const auto& disp = items_[itemIndex].displayName;
    size_t dot = items_[itemIndex].isDirectory ? std::wstring::npos : disp.find_last_of(L'.');
    SendMessageW(renameEdit_, EM_SETSEL, 0, (dot != std::wstring::npos && dot > 0) ? (LPARAM)dot : -1);
    SetFocus(renameEdit_);
    RedrawExpandedSurface();
}

void CategoryWindow::CommitInlineRename(bool save) {
    if (!renameEdit_) return;
    HWND edit = renameEdit_;
    int idx = renamingIndex_;
    renameEdit_ = nullptr;
    renamingIndex_ = -1;

    std::wstring newDisp;
    if (save && idx >= 0 && idx < (int)items_.size()) {
        int len = GetWindowTextLengthW(edit);
        if (len > 0) {
            newDisp.resize(len);
            GetWindowTextW(edit, newDisp.data(), len + 1);
        }
    }

    HFONT hFont = reinterpret_cast<HFONT>(SendMessageW(edit, WM_GETFONT, 0, 0));
    RemoveWindowSubclass(edit, RenameEditProc, 1);
    DestroyWindow(edit);
    if (hFont) DeleteObject(hFont);

    if (save && !newDisp.empty() && idx >= 0 && idx < (int)items_.size()) {
        const auto& item = items_[idx];
        std::wstring finalFileName = newDisp;
        if (!item.isDirectory && (item.extension == L".lnk" || item.extension == L".url")) {
            if (!ToLowerW(finalFileName).ends_with(item.extension)) finalFileName += item.extension;
        }
        if (RenameDesktopItem(hwnd_, item.fullPath, finalFileName)) {
            if (cb_.onMoveItemsToCategory) cb_.onMoveItemsToCategory({ finalFileName }, categoryId_);
            else if (cb_.onRequestRefresh) cb_.onRequestRefresh();
        }
    }
    if (expanded_) RedrawExpandedSurface();
}

LRESULT CALLBACK CategoryWindow::RenameEditProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp,
                                                UINT_PTR /*uIdSubclass*/, DWORD_PTR dwRefData) {
    auto* self = reinterpret_cast<CategoryWindow*>(dwRefData);
    if (msg == WM_KEYDOWN) {
        if (wp == VK_RETURN) { self->CommitInlineRename(true); return 0; }
        if (wp == VK_ESCAPE) { self->CommitInlineRename(false); return 0; }
    } else if (msg == WM_KILLFOCUS) {
        self->CommitInlineRename(true);
        return 0;
    }
    return DefSubclassProc(hwnd, msg, wp, lp);
}

// ---------- OLE Drag & Drop ----------

DWORD CategoryWindow::OnOleDragOver(POINTL screenPt, DWORD keyState, const std::vector<std::wstring>& /*paths*/) {
    POINT pt = { screenPt.x, screenPt.y };
    ScreenToClient(hwnd_, &pt);

    if (!isDragOverSelf_) {
        isDragOverSelf_ = true;
        UpdateBorderHighlight();
    }
    KillTimer(hwnd_, kTimerCollapse);

    if (!expanded_) {
        SetTimer(hwnd_, kTimerDragExpand, 220, nullptr);
    }

    int newDropItem = -1;
    if (expanded_) {
        int idx = HitTestItem(pt);
        if (idx >= 0 && idx < (int)items_.size()) {
            const auto& item = items_[idx];
            if (item.isDirectory || item.extension == L".exe" || item.extension == L".lnk" ||
                item.extension == L".bat" || item.extension == L".cmd") {
                newDropItem = idx;
            }
        }
    }

    if (newDropItem != dropHoverIndex_) {
        dropHoverIndex_ = newDropItem;
        if (expanded_) RedrawExpandedSurface();
    }

    const auto& internal = GetInternalDragState();
    if (internal.active && internal.sourceCategoryId == categoryId_ && dropHoverIndex_ < 0) {
        return DROPEFFECT_NONE;
    }
    return (keyState & MK_CONTROL) ? DROPEFFECT_COPY : DROPEFFECT_MOVE;
}

void CategoryWindow::OnOleDragLeave() {
    KillTimer(hwnd_, kTimerDragExpand);
    isDragOverSelf_ = false;
    UpdateBorderHighlight();
    if (dropHoverIndex_ != -1) {
        dropHoverIndex_ = -1;
        if (expanded_) RedrawExpandedSurface();
    }
    if (expanded_ && !pinned_) {
        SetTimer(hwnd_, kTimerCollapse, (UINT)cfg_->collapseDelayMs, nullptr);
    }
}

DWORD CategoryWindow::OnOleDrop(POINTL /*screenPt*/, DWORD keyState, const std::vector<std::wstring>& paths) {
    KillTimer(hwnd_, kTimerDragExpand);
    int targetIdx = dropHoverIndex_;
    isDragOverSelf_ = false;
    dropHoverIndex_ = -1;
    UpdateBorderHighlight();
    if (expanded_) RedrawExpandedSurface();

    bool copyMode = (keyState & MK_CONTROL) != 0;

    if (expanded_ && targetIdx >= 0 && targetIdx < (int)items_.size()) {
        if (DropFilesOntoTargetItem(hwnd_, paths, items_[targetIdx].fullPath, copyMode)) {
            if (cb_.onRequestRefresh) cb_.onRequestRefresh();
            return copyMode ? DROPEFFECT_COPY : DROPEFFECT_MOVE;
        }
    }

    const auto& internal = GetInternalDragState();
    if (internal.active) {
        if (internal.sourceCategoryId != categoryId_ && cb_.onMoveItemsToCategory) {
            cb_.onMoveItemsToCategory(internal.fileNames, categoryId_);
            return DROPEFFECT_MOVE;
        }
        return DROPEFFECT_NONE;
    }

    std::vector<std::wstring> newNames;
    if (CopyOrMoveExternalFilesToDesktop(hwnd_, paths, cb_.getUserDesktopPath(), !copyMode, newNames) && !newNames.empty()) {
        if (cb_.onMoveItemsToCategory) cb_.onMoveItemsToCategory(newNames, categoryId_);
        else if (cb_.onRequestRefresh) cb_.onRequestRefresh();
        return copyMode ? DROPEFFECT_COPY : DROPEFFECT_MOVE;
    }
    return DROPEFFECT_NONE;
}

std::vector<std::wstring> CategoryWindow::GetSelectedPaths() const {
    std::vector<std::wstring> out;
    for (int idx : selectedIndices_) {
        if (idx >= 0 && idx < (int)items_.size()) out.push_back(items_[idx].fullPath);
    }
    return out;
}

std::vector<std::wstring> CategoryWindow::GetSelectedFileNames() const {
    std::vector<std::wstring> out;
    for (int idx : selectedIndices_) {
        if (idx >= 0 && idx < (int)items_.size()) out.push_back(items_[idx].fileName);
    }
    return out;
}

// ---------- Window Procedure ----------

LRESULT CALLBACK CategoryWindow::StaticWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    CategoryWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        self = reinterpret_cast<CategoryWindow*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<CategoryWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    return self ? self->WndProc(msg, wp, lp) : DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT CategoryWindow::WndProc(UINT msg, WPARAM wp, LPARAM lp) {
    LRESULT cmRes = 0;
    if (HandleActiveContextMenuMsg(hwnd_, msg, wp, lp, cmRes)) {
        return cmRes;
    }

    switch (msg) {
        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT:
            ValidateRect(hwnd_, nullptr);
            return 0;

        case WM_WINDOWPOSCHANGING: {
            auto* wpos = reinterpret_cast<WINDOWPOS*>(lp);
            if (cfg_ && !cfg_->alwaysOnTop && !expanded_ && !windowIsExpandedBounds_ && !(wpos->flags & SWP_NOZORDER)) {
                wpos->hwndInsertAfter = HWND_BOTTOM;
            }
            return 0;
        }

        case WM_MOUSEMOVE:
            OnMouseMove({ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) });
            return 0;

        case WM_MOUSELEAVE:
            OnMouseLeave();
            return 0;

        case WM_LBUTTONDOWN:
            OnLButtonDown({ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) }, wp);
            return 0;

        case WM_LBUTTONUP:
            OnLButtonUp();
            return 0;

        case WM_LBUTTONDBLCLK:
            OnLButtonDblClk({ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) });
            return 0;

        case WM_RBUTTONUP:
            OnRButtonUp({ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) });
            return 0;

        case WM_MOUSEWHEEL:
            OnMouseWheel(GET_WHEEL_DELTA_WPARAM(wp));
            return 0;

        case WM_KEYDOWN:
            OnKeyDown(wp);
            return 0;

        case WM_CAPTURECHANGED:
            if (draggingWindow_) {
                draggingWindow_ = false;
                if (cb_.onPositionChanged) cb_.onPositionChanged(categoryId_, collapsedX_, collapsedY_);
            }
            return 0;

        case WM_APP_COLLAPSE_DONE:
            if ((UINT)wp == animGen_ && !expanded_) {
                FinishCollapseToCollapsedRect();
            }
            return 0;

        case WM_TIMER:
            if (wp == kTimerExpand) {
                KillTimer(hwnd_, kTimerExpand);
                POINT cur = {};
                GetCursorPos(&cur);
                RECT wr = {};
                GetWindowRect(hwnd_, &wr);
                if (PtInRect(&wr, cur)) ExpandNow();
            } else if (wp == kTimerCollapse) {
                KillTimer(hwnd_, kTimerCollapse);
                POINT cur = {};
                GetCursorPos(&cur);
                RECT wr = {};
                GetWindowRect(hwnd_, &wr);
                if (!PtInRect(&wr, cur)) CollapseNow();
            } else if (wp == kTimerDragExpand) {
                KillTimer(hwnd_, kTimerDragExpand);
                if (isDragOverSelf_ && !expanded_) ExpandNow();
            }
            return 0;

        default:
            return DefWindowProcW(hwnd_, msg, wp, lp);
    }
}

} // namespace dg
