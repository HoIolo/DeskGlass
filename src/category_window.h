#pragma once

#include <windows.h>
#include <uxtheme.h>
#include <objidl.h>
#include <gdiplus.h>
#include <string>
#include <vector>
#include <unordered_set>
#include <functional>
#include "config.h"
#include "comp_engine.h"
#include "desktop_scanner.h"
#include "icon_cache.h"
#include "shell_ops.h"

namespace dg {

class CategoryWindow {
public:
    struct HostCallbacks {
        std::function<void(const std::wstring& catId)> onBeforeExpand;
        std::function<void(const std::wstring& catId, int x, int y)> onPositionChanged;
        std::function<void(const std::wstring& catId, bool pinned)> onPinnedChanged;
        std::function<void(const std::vector<std::wstring>& fileNames, const std::wstring& targetCatId)> onMoveItemsToCategory;
        std::function<void()> onRequestRefresh;
        std::function<void()> onRequestOpenSettings;
        std::function<void()> onRequestToggleNativeIcons;
        std::function<void()> onRequestExit;
        std::function<std::wstring()> getUserDesktopPath;
        std::function<const std::vector<CategoryConfig>&()> getAllCategories;
    };

    CategoryWindow(const std::wstring& categoryId,
                   CompEngine* compEngine,
                   IconCache* iconCache,
                   const AppConfig* config,
                   HostCallbacks callbacks);
    ~CategoryWindow();

    bool Create(HINSTANCE hInst, int x, int y);
    void Destroy();

    HWND GetHwnd() const { return hwnd_; }
    const std::wstring& GetCategoryId() const { return categoryId_; }

    void SetCategoryMeta(const std::wstring& name, bool pinned);
    void SetItems(std::vector<DesktopItem> items);
    void ApplyConfig(const AppConfig& cfg);
    void SetCollapsedPosition(int x, int y, bool updateWindow);
    POINT GetCollapsedPosition() const { return { collapsedX_, collapsedY_ }; }

    void SetVisible(bool visible);
    bool IsExpanded() const { return expanded_; }
    bool IsPinned() const { return pinned_; }
    void ExpandNow();
    void CollapseNow();

    static bool RegisterWindowClass(HINSTANCE hInst);

private:
    static LRESULT CALLBACK StaticWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT WndProc(UINT msg, WPARAM wp, LPARAM lp);

    // Geometry
    SIZE CalcCollapsedSize() const;
    RECT CalcCollapsedRect() const;
    RECT CalcExpandedRect() const;
    int CalcCellWidth() const;
    int CalcCellHeight() const;
    int CalcHeaderHeight() const { return 34; }
    int CalcMaxScroll() const;
    int HitTestItem(POINT clientPt) const;
    RECT GetItemRect(int index) const;
    RECT GetPinButtonRect() const;
    RECT GetSettingsButtonRect() const;

    // GPU Visual Tree setup & DWM hardware refresh-rate morph animations
    bool InitVisualTree();
    void ReleaseVisualTree();
    void UpdateGlassVisualAppearance();
    void UpdateBorderHighlight();
    void RedrawCollapsedSurface();
    void RedrawExpandedSurface();
    void FinishCollapseToCollapsedRect();
    void UpdateZOrder(bool raise);

    // CPU 32bpp DIB drawing helpers (uploaded to GPU CompositionDrawingSurface in <0.4ms)
    void EnsureFonts();
    void ReleaseFonts();
    void DrawCollapsedShapes(Gdiplus::Graphics& g, int w, int h);
    void DrawCollapsedText(HDC memDC, int w, int h);
    void DrawExpandedGridShapes(Gdiplus::Graphics& g, int w, int h);
    void DrawExpandedGridText(HDC memDC, int w, int h);
    void DrawExpandedHeaderShapes(Gdiplus::Graphics& g, int w, int h);
    void DrawExpandedHeaderText(HDC memDC, int w, int h);
    void DrawGlassText(HDC memDC, HFONT font, const std::wstring& text, RECT rc,
                       COLORREF color, UINT dtFlags, bool subtleShadow);

    // Interaction
    void OnMouseMove(POINT pt);
    void OnMouseLeave();
    void OnLButtonDown(POINT pt, WPARAM keys);
    void OnLButtonUp();
    void OnLButtonDblClk(POINT pt);
    void OnRButtonUp(POINT pt);
    void OnMouseWheel(int delta);
    void OnKeyDown(WPARAM vk);

    void ShowCategoryContextMenu(POINT screenPt);
    void BeginInlineRename(int itemIndex);
    void CommitInlineRename(bool save);
    static LRESULT CALLBACK RenameEditProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp,
                                           UINT_PTR uIdSubclass, DWORD_PTR dwRefData);

    // Native OLE Drag & Drop Target handlers
    DWORD OnOleDragOver(POINTL screenPt, DWORD keyState, const std::vector<std::wstring>& paths);
    void OnOleDragLeave();
    DWORD OnOleDrop(POINTL screenPt, DWORD keyState, const std::vector<std::wstring>& paths);

    std::vector<std::wstring> GetSelectedPaths() const;
    std::vector<std::wstring> GetSelectedFileNames() const;

    struct DibBuffer {
        HDC dc = nullptr;
        HBITMAP bmp = nullptr;
        HGDIOBJ oldBmp = nullptr;
        void* bits = nullptr;
        int w = 0;
        int h = 0;
        void Ensure(HDC refDc, int nw, int nh);
        void Release();
    };

    std::wstring categoryId_;
    std::wstring categoryName_;
    bool pinned_ = false;
    bool visible_ = true;

    CompEngine* comp_ = nullptr;
    IconCache* iconCache_ = nullptr;
    const AppConfig* cfg_ = nullptr;
    HostCallbacks cb_;

    HWND hwnd_ = nullptr;
    CategoryDropTarget* dropTarget_ = nullptr;

    std::vector<DesktopItem> items_;
    std::unordered_set<int> selectedIndices_;
    int lastClickedIndex_ = -1;
    int hoverIndex_ = -1;
    int dropHoverIndex_ = -1;
    bool tileHovered_ = false;
    bool hoverPinBtn_ = false;
    bool hoverSettingsBtn_ = false;
    bool isDragOverSelf_ = false;

    // Collapsed anchor position & active expanded rect
    int collapsedX_ = 100;
    int collapsedY_ = 100;
    RECT expandedRect_ = {};

    // In-place GPU morph state
    bool expanded_ = false;
    bool windowIsExpandedBounds_ = false;
    bool collapsing_ = false;
    UINT animGen_ = 0;

    // Scroll
    int scrollY_ = 0;

    // Mouse tracking & dragging
    bool trackingMouse_ = false;
    bool contextMenuOpen_ = false;
    bool oleDraggingOut_ = false;

    bool draggingWindow_ = false;
    POINT dragWinStartCursor_ = {};
    POINT dragWinStartPos_ = {};
    POINT dragWinStartCollapsed_ = {};

    bool pendingItemDrag_ = false;
    int pendingDragIndex_ = -1;
    POINT pendingDragStartPt_ = {};

    // Owned popup inline rename edit (works seamlessly over WS_EX_NOREDIRECTIONBITMAP!)
    HWND renameEdit_ = nullptr;
    int renamingIndex_ = -1;

    // Cached UxTheme & ClearType fonts
    HTHEME hTheme_ = nullptr;
    HFONT fontTitle_ = nullptr;
    HFONT fontLabel_ = nullptr;
    HFONT fontBadge_ = nullptr;
    HFONT fontSymbol_ = nullptr;
    UINT cachedDpi_ = 0;

    DibBuffer collapsedDib_;
    DibBuffer expandedDib_;

    // Windows.UI.Composition GPU Visual Tree (runs inside dwm.exe at monitor native refresh rate!)
    winrt::Windows::UI::Composition::Desktop::DesktopWindowTarget compTarget_{ nullptr };
    winrt::Windows::UI::Composition::ContainerVisual rootVis_{ nullptr };
    winrt::Windows::UI::Composition::ContainerVisual cardVis_{ nullptr };
    winrt::Windows::UI::Composition::CompositionRoundedRectangleGeometry clipGeo_{ nullptr };
    winrt::Windows::UI::Composition::SpriteVisual blurVis_{ nullptr };
    winrt::Windows::UI::Composition::SpriteVisual tintVis_{ nullptr };
    winrt::Windows::UI::Composition::SpriteVisual collapsedVis_{ nullptr };
    winrt::Windows::UI::Composition::SpriteVisual expandedVis_{ nullptr };
    winrt::Windows::UI::Composition::ShapeVisual borderVis_{ nullptr };
    winrt::Windows::UI::Composition::CompositionRoundedRectangleGeometry borderGeo_{ nullptr };
    winrt::Windows::UI::Composition::CompositionSpriteShape borderShape_{ nullptr };
    winrt::Windows::UI::Composition::CompositionDrawingSurface collapsedSurface_{ nullptr };
    winrt::Windows::UI::Composition::CompositionDrawingSurface expandedSurface_{ nullptr };
    int collapsedSurfW_ = 0, collapsedSurfH_ = 0;
    int expandedSurfW_ = 0, expandedSurfH_ = 0;
    BlurMode appliedBlurMode_ = BlurMode::Solid;
    bool blurBrushInitialized_ = false;

    static constexpr UINT_PTR kTimerExpand = 1;
    static constexpr UINT_PTR kTimerCollapse = 2;
    static constexpr UINT_PTR kTimerDragExpand = 3;
    static constexpr UINT WM_APP_COLLAPSE_DONE = WM_APP + 42;
};

} // namespace dg
