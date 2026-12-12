#include "shell_ops.h"

#include <shellapi.h>
#include <shlwapi.h>
#include <shobjidl.h>
#include <strsafe.h>
#include <algorithm>
#include <unordered_map>

namespace dg {

namespace {

IContextMenu2* g_activeCM2 = nullptr;
IContextMenu3* g_activeCM3 = nullptr;
InternalDragState g_internalDrag;

std::wstring GetParentDir(const std::wstring& path) {
    size_t pos = path.find_last_of(L"\\/");
    return (pos == std::wstring::npos) ? L"" : path.substr(0, pos);
}

std::wstring GetFileNamePart(const std::wstring& path) {
    size_t pos = path.find_last_of(L"\\/");
    return (pos == std::wstring::npos) ? path : path.substr(pos + 1);
}

// Helper to get parent IShellFolder and child relative PIDLs for files inside the same folder
bool GetShellFolderAndChildPidls(const std::vector<std::wstring>& paths,
                                 IShellFolder** outParentFolder,
                                 std::vector<PITEMID_CHILD>& outChildPidls,
                                 std::vector<PIDLIST_ABSOLUTE>& outAbsToFree) {
    *outParentFolder = nullptr;
    outChildPidls.clear();
    outAbsToFree.clear();
    if (paths.empty()) return false;

    std::wstring primaryDir = ToLowerW(GetParentDir(paths[0]));
    IShellFolder* parent = nullptr;

    for (const auto& p : paths) {
        if (ToLowerW(GetParentDir(p)) != primaryDir) continue;
        PIDLIST_ABSOLUTE absPidl = nullptr;
        if (FAILED(SHParseDisplayName(p.c_str(), nullptr, &absPidl, 0, nullptr)) || !absPidl) {
            continue;
        }
        PCUITEMID_CHILD childPidl = nullptr;
        IShellFolder* folder = nullptr;
        if (SUCCEEDED(SHBindToParent(absPidl, IID_PPV_ARGS(&folder), &childPidl)) && folder && childPidl) {
            if (!parent) {
                parent = folder;
            } else {
                folder->Release();
            }
            outChildPidls.push_back(ILCloneChild(childPidl));
            outAbsToFree.push_back(absPidl);
        } else {
            if (folder) folder->Release();
            ILFree(absPidl);
        }
    }

    if (!parent || outChildPidls.empty()) {
        if (parent) parent->Release();
        for (auto* c : outChildPidls) ILFree(c);
        for (auto* a : outAbsToFree) ILFree(a);
        outChildPidls.clear();
        outAbsToFree.clear();
        return false;
    }

    *outParentFolder = parent;
    return true;
}

void FreePidls(std::vector<PITEMID_CHILD>& childPidls, std::vector<PIDLIST_ABSOLUTE>& absPidls) {
    for (auto* c : childPidls) ILFree(c);
    for (auto* a : absPidls) ILFree(a);
    childPidls.clear();
    absPidls.clear();
}

std::wstring BuildDoubleNullList(const std::vector<std::wstring>& paths) {
    std::wstring buf;
    for (const auto& p : paths) {
        buf += p;
        buf.push_back(L'\0');
    }
    buf.push_back(L'\0');
    return buf;
}

class SimpleDropSource : public IDropSource {
public:
    IFACEMETHODIMP QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == IID_IUnknown || riid == IID_IDropSource) {
            *ppv = static_cast<IDropSource*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    IFACEMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&ref_); }
    IFACEMETHODIMP_(ULONG) Release() override {
        ULONG r = InterlockedDecrement(&ref_);
        if (r == 0) delete this;
        return r;
    }
    IFACEMETHODIMP QueryContinueDrag(BOOL fEscapePressed, DWORD grfKeyState) override {
        if (fEscapePressed) return DRAGDROP_S_CANCEL;
        if (!(grfKeyState & (MK_LBUTTON | MK_RBUTTON))) return DRAGDROP_S_DROP;
        return S_OK;
    }
    IFACEMETHODIMP GiveFeedback(DWORD /*dwEffect*/) override {
        return DRAGDROP_S_USEDEFAULTCURSORS;
    }
private:
    LONG ref_ = 1;
};

} // namespace

bool OpenDesktopItem(HWND hwnd, const std::wstring& fullPath) {
    if (fullPath.empty()) return false;
    std::wstring dir = GetParentDir(fullPath);

    SHELLEXECUTEINFOW sei = {};
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_INVOKEIDLIST | SEE_MASK_FLAG_DDEWAIT;
    sei.hwnd = hwnd;
    sei.lpVerb = nullptr; // default action (Open)
    sei.lpFile = fullPath.c_str();
    sei.lpDirectory = dir.empty() ? nullptr : dir.c_str();
    sei.nShow = SW_SHOWNORMAL;
    return ShellExecuteExW(&sei) != FALSE;
}

bool HandleActiveContextMenuMsg(HWND /*hwnd*/, UINT msg, WPARAM wp, LPARAM lp, LRESULT& outResult) {
    if (g_activeCM3) {
        if (msg == WM_MENUCHAR || msg == WM_INITMENUPOPUP || msg == WM_DRAWITEM || msg == WM_MEASUREITEM) {
            if (SUCCEEDED(g_activeCM3->HandleMenuMsg2(msg, wp, lp, &outResult))) {
                return true;
            }
        }
    } else if (g_activeCM2) {
        if (msg == WM_INITMENUPOPUP || msg == WM_DRAWITEM || msg == WM_MEASUREITEM) {
            if (SUCCEEDED(g_activeCM2->HandleMenuMsg(msg, wp, lp))) {
                outResult = 0;
                return true;
            }
        }
    }
    return false;
}

void ShowNativeContextMenu(HWND hwnd,
                           POINT screenPt,
                           const std::vector<std::wstring>& fullPaths,
                           const std::vector<CategoryConfig>& categories,
                           const std::wstring& currentCategoryId,
                           const ContextMenuCallbacks& callbacks) {
    if (fullPaths.empty()) return;

    IShellFolder* parentFolder = nullptr;
    std::vector<PITEMID_CHILD> childPidls;
    std::vector<PIDLIST_ABSOLUTE> absPidls;
    if (!GetShellFolderAndChildPidls(fullPaths, &parentFolder, childPidls, absPidls)) {
        return;
    }

    IContextMenu* cm = nullptr;
    HRESULT hr = parentFolder->GetUIObjectOf(
        hwnd,
        (UINT)childPidls.size(),
        const_cast<PCUITEMID_CHILD*>(childPidls.data()),
        IID_IContextMenu,
        nullptr,
        reinterpret_cast<void**>(&cm));

    if (FAILED(hr) || !cm) {
        parentFolder->Release();
        FreePidls(childPidls, absPidls);
        return;
    }

    cm->QueryInterface(IID_PPV_ARGS(&g_activeCM2));
    cm->QueryInterface(IID_PPV_ARGS(&g_activeCM3));

    HMENU hMenu = CreatePopupMenu();
    constexpr UINT kShellMin = 1;
    constexpr UINT kShellMax = 0x7000;
    constexpr UINT kMoveCatBase = 0x7100;

    UINT flags = CMF_EXPLORE | CMF_CANRENAME;
    if (GetKeyState(VK_SHIFT) & 0x8000) flags |= CMF_EXTENDEDVERBS;

    if (SUCCEEDED(cm->QueryContextMenu(hMenu, 0, kShellMin, kShellMax, flags))) {
        // Inject "移动到分类" submenu cleanly at the top so user can recategorize with 1 click
        if (categories.size() > 1) {
            HMENU hSub = CreatePopupMenu();
            UINT idx = 0;
            for (const auto& cat : categories) {
                UINT itemFlags = MF_STRING;
                if (cat.id == currentCategoryId) itemFlags |= MF_CHECKED | MF_GRAYED;
                AppendMenuW(hSub, itemFlags, kMoveCatBase + idx, cat.name.c_str());
                ++idx;
            }
            InsertMenuW(hMenu, 0, MF_BYPOSITION | MF_SEPARATOR, 0, nullptr);
            InsertMenuW(hMenu, 0, MF_BYPOSITION | MF_POPUP, reinterpret_cast<UINT_PTR>(hSub), L"移动到分类 (DeskGlass)");
        }

        SetForegroundWindow(hwnd);
        UINT cmd = TrackPopupMenuEx(hMenu, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_LEFTALIGN,
                                    screenPt.x, screenPt.y, hwnd, nullptr);

        if (cmd >= kMoveCatBase && cmd < kMoveCatBase + categories.size()) {
            const auto& targetCat = categories[cmd - kMoveCatBase];
            if (callbacks.onMoveToCategory) {
                callbacks.onMoveToCategory(targetCat.id);
            }
        } else if (cmd >= kShellMin && cmd <= kShellMax) {
            UINT offset = cmd - kShellMin;
            char verbA[128] = {};
            bool isRename = false;
            if (SUCCEEDED(cm->GetCommandString(offset, GCS_VERBA, nullptr, verbA, (UINT)sizeof(verbA)))) {
                if (_stricmp(verbA, "rename") == 0) {
                    isRename = true;
                }
            }

            if (isRename && fullPaths.size() == 1 && callbacks.onRequestInlineRename) {
                callbacks.onRequestInlineRename();
            } else {
                CMINVOKECOMMANDINFOEX ici = {};
                ici.cbSize = sizeof(ici);
                ici.fMask = CMIC_MASK_UNICODE | CMIC_MASK_PTINVOKE;
                if (GetKeyState(VK_CONTROL) & 0x8000) ici.fMask |= CMIC_MASK_CONTROL_DOWN;
                if (GetKeyState(VK_SHIFT) & 0x8000) ici.fMask |= CMIC_MASK_SHIFT_DOWN;
                ici.hwnd = hwnd;
                ici.lpVerb = MAKEINTRESOURCEA(offset);
                ici.lpVerbW = MAKEINTRESOURCEW(offset);
                ici.nShow = SW_SHOWNORMAL;
                ici.ptInvoke = screenPt;
                cm->InvokeCommand(reinterpret_cast<CMINVOKECOMMANDINFO*>(&ici));

                if (callbacks.onRefreshNeeded) {
                    callbacks.onRefreshNeeded();
                }
            }
        }
    }

    DestroyMenu(hMenu);
    if (g_activeCM3) { g_activeCM3->Release(); g_activeCM3 = nullptr; }
    if (g_activeCM2) { g_activeCM2->Release(); g_activeCM2 = nullptr; }
    cm->Release();
    parentFolder->Release();
    FreePidls(childPidls, absPidls);
}

bool DeleteItemsToRecycleBin(HWND hwnd, const std::vector<std::wstring>& fullPaths, bool permanent) {
    if (fullPaths.empty()) return false;
    std::wstring from = BuildDoubleNullList(fullPaths);
    SHFILEOPSTRUCTW op = {};
    op.hwnd = hwnd;
    op.wFunc = FO_DELETE;
    op.pFrom = from.c_str();
    op.fFlags = permanent ? 0 : FOF_ALLOWUNDO;
    return SHFileOperationW(&op) == 0 && !op.fAnyOperationsAborted;
}

bool RenameDesktopItem(HWND hwnd, const std::wstring& fullPath, const std::wstring& newFileName) {
    if (fullPath.empty() || newFileName.empty()) return false;
    std::wstring dir = GetParentDir(fullPath);
    std::wstring newPath = dir + L"\\" + newFileName;
    if (ToLowerW(fullPath) == ToLowerW(newPath)) return true;

    std::wstring from = fullPath;
    from.push_back(L'\0');
    from.push_back(L'\0');

    std::wstring to = newPath;
    to.push_back(L'\0');
    to.push_back(L'\0');

    SHFILEOPSTRUCTW op = {};
    op.hwnd = hwnd;
    op.wFunc = FO_RENAME;
    op.pFrom = from.c_str();
    op.pTo = to.c_str();
    op.fFlags = FOF_ALLOWUNDO;
    return SHFileOperationW(&op) == 0 && !op.fAnyOperationsAborted;
}

bool CopyPathsToClipboard(HWND hwnd, const std::vector<std::wstring>& fullPaths, bool cut) {
    if (fullPaths.empty()) return false;
    if (!OpenClipboard(hwnd)) return false;
    EmptyClipboard();

    std::wstring list = BuildDoubleNullList(fullPaths);
    SIZE_T dropSize = sizeof(DROPFILES) + list.size() * sizeof(wchar_t);
    HGLOBAL hDrop = GlobalAlloc(GHND | GMEM_SHARE, dropSize);
    if (hDrop) {
        auto* df = static_cast<DROPFILES*>(GlobalLock(hDrop));
        df->pFiles = sizeof(DROPFILES);
        df->fWide = TRUE;
        memcpy(reinterpret_cast<BYTE*>(df) + sizeof(DROPFILES), list.data(), list.size() * sizeof(wchar_t));
        GlobalUnlock(hDrop);
        SetClipboardData(CF_HDROP, hDrop);
    }

    UINT cfEffect = RegisterClipboardFormatW(CFSTR_PREFERREDDROPEFFECT);
    HGLOBAL hEff = GlobalAlloc(GHND | GMEM_SHARE, sizeof(DWORD));
    if (hEff) {
        auto* eff = static_cast<DWORD*>(GlobalLock(hEff));
        *eff = cut ? DROPEFFECT_MOVE : DROPEFFECT_COPY;
        GlobalUnlock(hEff);
        SetClipboardData(cfEffect, hEff);
    }

    CloseClipboard();
    return true;
}

bool PasteFromClipboardToDesktop(HWND hwnd, const std::wstring& desktopDir, std::vector<std::wstring>& outPastedNames) {
    outPastedNames.clear();
    if (desktopDir.empty() || !OpenClipboard(hwnd)) return false;

    std::vector<std::wstring> srcPaths;
    bool isCut = false;

    HANDLE hDrop = GetClipboardData(CF_HDROP);
    if (hDrop) {
        HDROP drop = static_cast<HDROP>(hDrop);
        UINT count = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
        for (UINT i = 0; i < count; ++i) {
            UINT len = DragQueryFileW(drop, i, nullptr, 0);
            std::wstring p(len, L'\0');
            DragQueryFileW(drop, i, p.data(), len + 1);
            srcPaths.push_back(std::move(p));
        }
    }

    UINT cfEffect = RegisterClipboardFormatW(CFSTR_PREFERREDDROPEFFECT);
    HANDLE hEff = GetClipboardData(cfEffect);
    if (hEff) {
        auto* eff = static_cast<DWORD*>(GlobalLock(hEff));
        if (eff && (*eff & DROPEFFECT_MOVE)) isCut = true;
        GlobalUnlock(hEff);
    }

    CloseClipboard();
    if (srcPaths.empty()) return false;

    return CopyOrMoveExternalFilesToDesktop(hwnd, srcPaths, desktopDir, isCut, outPastedNames);
}

bool CopyOrMoveExternalFilesToDesktop(HWND hwnd, const std::vector<std::wstring>& sourcePaths,
                                      const std::wstring& desktopDir, bool moveFiles,
                                      std::vector<std::wstring>& outFileNames) {
    outFileNames.clear();
    if (sourcePaths.empty() || desktopDir.empty()) return false;

    std::vector<std::wstring> toTransfer;
    for (const auto& p : sourcePaths) {
        std::wstring parent = ToLowerW(GetParentDir(p));
        if (parent == ToLowerW(desktopDir)) {
            // Already on desktop - just record filename for categorization
            outFileNames.push_back(GetFileNamePart(p));
        } else {
            toTransfer.push_back(p);
            outFileNames.push_back(GetFileNamePart(p));
        }
    }

    if (toTransfer.empty()) return true;

    std::wstring from = BuildDoubleNullList(toTransfer);
    std::wstring to = desktopDir;
    to.push_back(L'\0');
    to.push_back(L'\0');

    SHFILEOPSTRUCTW op = {};
    op.hwnd = hwnd;
    op.wFunc = moveFiles ? FO_MOVE : FO_COPY;
    op.pFrom = from.c_str();
    op.pTo = to.c_str();
    op.fFlags = FOF_ALLOWUNDO | FOF_RENAMEONCOLLISION;
    return SHFileOperationW(&op) == 0 && !op.fAnyOperationsAborted;
}

bool DropFilesOntoTargetItem(HWND hwnd, const std::vector<std::wstring>& draggedPaths,
                             const std::wstring& targetItemPath, bool copyMode) {
    if (draggedPaths.empty() || targetItemPath.empty()) return false;

    DWORD attr = GetFileAttributesW(targetItemPath.c_str());
    if (attr == INVALID_FILE_ATTRIBUTES) return false;

    // 1. If target is a folder, move or copy dragged files into it (native desktop behavior!)
    if (attr & FILE_ATTRIBUTE_DIRECTORY) {
        std::vector<std::wstring> filtered;
        for (const auto& p : draggedPaths) {
            if (ToLowerW(p) != ToLowerW(targetItemPath)) filtered.push_back(p);
        }
        if (filtered.empty()) return false;

        std::wstring from = BuildDoubleNullList(filtered);
        std::wstring to = targetItemPath;
        to.push_back(L'\0');
        to.push_back(L'\0');

        SHFILEOPSTRUCTW op = {};
        op.hwnd = hwnd;
        op.wFunc = copyMode ? FO_COPY : FO_MOVE;
        op.pFrom = from.c_str();
        op.pTo = to.c_str();
        op.fFlags = FOF_ALLOWUNDO;
        return SHFileOperationW(&op) == 0 && !op.fAnyOperationsAborted;
    }

    // 2. If target is an .exe/.lnk/.bat/.cmd, launch it with the dropped file paths as arguments
    std::wstring lowerTarget = ToLowerW(targetItemPath);
    bool isLaunchable = (lowerTarget.ends_with(L".exe") || lowerTarget.ends_with(L".lnk") ||
                         lowerTarget.ends_with(L".bat") || lowerTarget.ends_with(L".cmd"));
    if (isLaunchable) {
        std::wstring params;
        for (size_t i = 0; i < draggedPaths.size(); ++i) {
            if (i > 0) params += L" ";
            params += L"\"" + draggedPaths[i] + L"\"";
        }
        SHELLEXECUTEINFOW sei = {};
        sei.cbSize = sizeof(sei);
        sei.hwnd = hwnd;
        sei.lpFile = targetItemPath.c_str();
        sei.lpParameters = params.c_str();
        sei.nShow = SW_SHOWNORMAL;
        return ShellExecuteExW(&sei) != FALSE;
    }

    return false;
}

const InternalDragState& GetInternalDragState() {
    return g_internalDrag;
}

DWORD StartNativeDragDrop(HWND hwnd,
                          const std::wstring& sourceCategoryId,
                          const std::vector<std::wstring>& fullPaths,
                          const std::vector<std::wstring>& fileNames) {
    if (fullPaths.empty()) return DROPEFFECT_NONE;

    IShellFolder* parentFolder = nullptr;
    std::vector<PITEMID_CHILD> childPidls;
    std::vector<PIDLIST_ABSOLUTE> absPidls;
    if (!GetShellFolderAndChildPidls(fullPaths, &parentFolder, childPidls, absPidls)) {
        return DROPEFFECT_NONE;
    }

    IDataObject* dataObj = nullptr;
    HRESULT hr = parentFolder->GetUIObjectOf(
        hwnd,
        (UINT)childPidls.size(),
        const_cast<PCUITEMID_CHILD*>(childPidls.data()),
        IID_IDataObject,
        nullptr,
        reinterpret_cast<void**>(&dataObj));

    parentFolder->Release();
    FreePidls(childPidls, absPidls);

    if (FAILED(hr) || !dataObj) return DROPEFFECT_NONE;

    auto* dropSource = new SimpleDropSource();
    g_internalDrag.active = true;
    g_internalDrag.sourceCategoryId = sourceCategoryId;
    g_internalDrag.fullPaths = fullPaths;
    g_internalDrag.fileNames = fileNames;

    DWORD effect = DROPEFFECT_NONE;
    DoDragDrop(dataObj, dropSource, DROPEFFECT_COPY | DROPEFFECT_MOVE | DROPEFFECT_LINK, &effect);

    g_internalDrag.active = false;
    g_internalDrag.sourceCategoryId.clear();
    g_internalDrag.fullPaths.clear();
    g_internalDrag.fileNames.clear();

    dropSource->Release();
    dataObj->Release();
    return effect;
}

std::vector<std::wstring> ExtractPathsFromDataObject(IDataObject* pDataObj) {
    std::vector<std::wstring> result;
    if (!pDataObj) return result;

    FORMATETC fmt = { CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
    STGMEDIUM stg = {};
    if (SUCCEEDED(pDataObj->GetData(&fmt, &stg))) {
        HDROP hDrop = static_cast<HDROP>(GlobalLock(stg.hGlobal));
        if (hDrop) {
            UINT count = DragQueryFileW(hDrop, 0xFFFFFFFF, nullptr, 0);
            result.reserve(count);
            for (UINT i = 0; i < count; ++i) {
                UINT len = DragQueryFileW(hDrop, i, nullptr, 0);
                std::wstring path(len, L'\0');
                DragQueryFileW(hDrop, i, path.data(), len + 1);
                result.push_back(std::move(path));
            }
            GlobalUnlock(stg.hGlobal);
        }
        ReleaseStgMedium(&stg);
    }
    return result;
}

// ---------- CategoryDropTarget ----------

CategoryDropTarget::CategoryDropTarget(Callbacks cb) : cb_(std::move(cb)) {}

IFACEMETHODIMP CategoryDropTarget::QueryInterface(REFIID riid, void** ppv) {
    if (!ppv) return E_POINTER;
    if (riid == IID_IUnknown || riid == IID_IDropTarget) {
        *ppv = static_cast<IDropTarget*>(this);
        AddRef();
        return S_OK;
    }
    *ppv = nullptr;
    return E_NOINTERFACE;
}

IFACEMETHODIMP_(ULONG) CategoryDropTarget::AddRef() {
    return InterlockedIncrement(&refCount_);
}

IFACEMETHODIMP_(ULONG) CategoryDropTarget::Release() {
    ULONG r = InterlockedDecrement(&refCount_);
    if (r == 0) delete this;
    return r;
}

IFACEMETHODIMP CategoryDropTarget::DragEnter(IDataObject* pDataObj, DWORD grfKeyState, POINTL pt, DWORD* pdwEffect) {
    cachedPaths_ = ExtractPathsFromDataObject(pDataObj);
    if (cachedPaths_.empty()) {
        *pdwEffect = DROPEFFECT_NONE;
        return S_OK;
    }
    *pdwEffect = cb_.onDragOver ? cb_.onDragOver(pt, grfKeyState, cachedPaths_) : DROPEFFECT_MOVE;
    return S_OK;
}

IFACEMETHODIMP CategoryDropTarget::DragOver(DWORD grfKeyState, POINTL pt, DWORD* pdwEffect) {
    if (cachedPaths_.empty()) {
        *pdwEffect = DROPEFFECT_NONE;
        return S_OK;
    }
    *pdwEffect = cb_.onDragOver ? cb_.onDragOver(pt, grfKeyState, cachedPaths_) : DROPEFFECT_MOVE;
    return S_OK;
}

IFACEMETHODIMP CategoryDropTarget::DragLeave() {
    cachedPaths_.clear();
    if (cb_.onDragLeave) cb_.onDragLeave();
    return S_OK;
}

IFACEMETHODIMP CategoryDropTarget::Drop(IDataObject* pDataObj, DWORD grfKeyState, POINTL pt, DWORD* pdwEffect) {
    auto paths = ExtractPathsFromDataObject(pDataObj);
    if (paths.empty()) paths = cachedPaths_;
    cachedPaths_.clear();

    if (paths.empty()) {
        *pdwEffect = DROPEFFECT_NONE;
        return S_OK;
    }
    *pdwEffect = cb_.onDrop ? cb_.onDrop(pt, grfKeyState, paths) : DROPEFFECT_NONE;
    return S_OK;
}

} // namespace dg
