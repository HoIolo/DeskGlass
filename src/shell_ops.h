#pragma once

#include <windows.h>
#include <shlobj.h>
#include <oleidl.h>
#include <string>
#include <vector>
#include <functional>
#include "config.h"

namespace dg {

struct ContextMenuCallbacks {
    std::function<void(const std::wstring& targetCategoryId)> onMoveToCategory;
    std::function<void()> onRequestInlineRename;
    std::function<void()> onRefreshNeeded;
};

// Opens a desktop item (file, shortcut, folder, executable) natively via ShellExecuteExW
bool OpenDesktopItem(HWND hwnd, const std::wstring& fullPath);

// Shows the exact Windows Explorer native right-click context menu for 1 or more desktop items,
// plus a sleek "移动到分类" submenu at the bottom.
// Active IContextMenu2/3 messages are routed automatically via HandleContextMenuMessage().
void ShowNativeContextMenu(HWND hwnd,
                           POINT screenPt,
                           const std::vector<std::wstring>& fullPaths,
                           const std::vector<CategoryConfig>& categories,
                           const std::wstring& currentCategoryId,
                           const ContextMenuCallbacks& callbacks);

// Must be called from the owner window's WndProc for WM_INITMENUPOPUP, WM_DRAWITEM, WM_MEASUREITEM, WM_MENUCHAR
bool HandleActiveContextMenuMsg(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, LRESULT& outResult);

// Native file operations
bool DeleteItemsToRecycleBin(HWND hwnd, const std::vector<std::wstring>& fullPaths, bool permanent);
bool RenameDesktopItem(HWND hwnd, const std::wstring& fullPath, const std::wstring& newFileName);
bool CopyPathsToClipboard(HWND hwnd, const std::vector<std::wstring>& fullPaths, bool cut);
bool PasteFromClipboardToDesktop(HWND hwnd, const std::wstring& desktopDir, std::vector<std::wstring>& outPastedNames);
bool CopyOrMoveExternalFilesToDesktop(HWND hwnd, const std::vector<std::wstring>& sourcePaths,
                                      const std::wstring& desktopDir, bool moveFiles,
                                      std::vector<std::wstring>& outFileNames);
bool DropFilesOntoTargetItem(HWND hwnd, const std::vector<std::wstring>& draggedPaths,
                             const std::wstring& targetItemPath, bool copyMode);

// Tracks active internal drag-and-drop initiated from a DeskGlass category
struct InternalDragState {
    bool active = false;
    std::wstring sourceCategoryId;
    std::vector<std::wstring> fullPaths;
    std::vector<std::wstring> fileNames;
};

const InternalDragState& GetInternalDragState();

// Initiates a true Windows OLE DoDragDrop using the native Shell IDataObject
DWORD StartNativeDragDrop(HWND hwnd,
                          const std::wstring& sourceCategoryId,
                          const std::vector<std::wstring>& fullPaths,
                          const std::vector<std::wstring>& fileNames);

// Extracts CF_HDROP paths from an IDataObject
std::vector<std::wstring> ExtractPathsFromDataObject(IDataObject* pDataObj);

// Reusable OLE IDropTarget wrapper for category windows
class CategoryDropTarget : public IDropTarget {
public:
    struct Callbacks {
        std::function<DWORD(POINTL pt, DWORD keyState, const std::vector<std::wstring>& paths)> onDragOver;
        std::function<void()> onDragLeave;
        std::function<DWORD(POINTL pt, DWORD keyState, const std::vector<std::wstring>& paths)> onDrop;
    };

    explicit CategoryDropTarget(Callbacks cb);
    ~CategoryDropTarget() = default;

    // IUnknown
    IFACEMETHODIMP QueryInterface(REFIID riid, void** ppv) override;
    IFACEMETHODIMP_(ULONG) AddRef() override;
    IFACEMETHODIMP_(ULONG) Release() override;

    // IDropTarget
    IFACEMETHODIMP DragEnter(IDataObject* pDataObj, DWORD grfKeyState, POINTL pt, DWORD* pdwEffect) override;
    IFACEMETHODIMP DragOver(DWORD grfKeyState, POINTL pt, DWORD* pdwEffect) override;
    IFACEMETHODIMP DragLeave() override;
    IFACEMETHODIMP Drop(IDataObject* pDataObj, DWORD grfKeyState, POINTL pt, DWORD* pdwEffect) override;

private:
    LONG refCount_ = 1;
    Callbacks cb_;
    std::vector<std::wstring> cachedPaths_;
};

} // namespace dg
