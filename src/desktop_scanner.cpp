#include "desktop_scanner.h"

#include <shlobj.h>
#include <shlwapi.h>
#include <algorithm>
#include <unordered_set>

namespace dg {

namespace {

std::wstring GetKnownFolder(REFKNOWNFOLDERID id) {
    PWSTR p = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &p)) && p) {
        std::wstring s(p);
        CoTaskMemFree(p);
        return s;
    }
    return {};
}

bool ExtensionMatchesRule(const std::wstring& extLower, const std::wstring& ruleStr) {
    if (ruleStr.empty()) return false;
    size_t start = 0;
    while (start < ruleStr.size()) {
        size_t semi = ruleStr.find(L';', start);
        if (semi == std::wstring::npos) semi = ruleStr.size();
        std::wstring token = ToLowerW(ruleStr.substr(start, semi - start));
        // Trim whitespace
        while (!token.empty() && (token.front() == L' ' || token.front() == L'\t')) token.erase(token.begin());
        while (!token.empty() && (token.back() == L' ' || token.back() == L'\t')) token.pop_back();
        if (!token.empty() && token != L"*") {
            if (token[0] != L'.') token.insert(token.begin(), L'.');
            if (token == extLower) return true;
        }
        start = semi + 1;
    }
    return false;
}

} // namespace

DesktopScanner::DesktopScanner() {
    userDesktop_ = GetKnownFolder(FOLDERID_Desktop);
    publicDesktop_ = GetKnownFolder(FOLDERID_PublicDesktop);
}

DesktopScanner::~DesktopScanner() {
    StopWatching();
}

std::wstring DesktopScanner::ClassifyItem(const DesktopItem& item, const AppConfig& cfg) const {
    // 1. Respect manual drag/move category override first
    std::wstring key = ToLowerW(item.fileName);
    auto ovIt = cfg.manualOverrides.find(key);
    if (ovIt != cfg.manualOverrides.end()) {
        for (const auto& c : cfg.categories) {
            if (c.id == ovIt->second) return c.id;
        }
    }

    // 2. Match folders
    if (item.isDirectory) {
        for (const auto& c : cfg.categories) {
            if (c.matchFolders) return c.id;
        }
    }

    // 3. Match extension rules (check non-wildcard categories in order)
    if (!item.extension.empty()) {
        for (const auto& c : cfg.categories) {
            if (!c.matchFolders && ExtensionMatchesRule(item.extension, c.extensions)) {
                return c.id;
            }
        }
    }

    // 4. Fallback to wildcard "*" category ("other") or last category
    for (const auto& c : cfg.categories) {
        if (c.extensions == L"*") return c.id;
    }
    return cfg.categories.empty() ? L"other" : cfg.categories.back().id;
}

void DesktopScanner::ScanDirectory(const std::wstring& dir, bool isPublic, const AppConfig& cfg,
                                   std::vector<DesktopItem>& out) const {
    if (dir.empty()) return;

    std::wstring pattern = dir + L"\\*";
    WIN32_FIND_DATAW fd = {};
    HANDLE hFind = FindFirstFileExW(pattern.c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
    if (hFind == INVALID_HANDLE_VALUE) return;

    do {
        std::wstring name = fd.cFileName;
        if (name == L"." || name == L"..") continue;

        // Skip hidden or system files (such as desktop.ini, Thumbs.db)
        if (fd.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) continue;
        std::wstring lowerName = ToLowerW(name);
        if (lowerName == L"desktop.ini") continue;

        DesktopItem item;
        item.fileName = name;
        item.fullPath = dir + L"\\" + name;
        item.isDirectory = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        item.isPublicDesktop = isPublic;

        if (!item.isDirectory) {
            size_t dot = name.find_last_of(L'.');
            if (dot != std::wstring::npos && dot > 0) {
                item.extension = ToLowerW(name.substr(dot));
            }
        }

        // Display name matches native Windows Desktop (hide .lnk / .url / .appref-ms)
        if (!item.isDirectory && (item.extension == L".lnk" || item.extension == L".url" || item.extension == L".appref-ms")) {
            item.displayName = name.substr(0, name.size() - item.extension.size());
        } else {
            item.displayName = name;
        }

        item.categoryId = ClassifyItem(item, cfg);
        out.push_back(std::move(item));
    } while (FindNextFileW(hFind, &fd));

    FindClose(hFind);
}

std::vector<DesktopItem> DesktopScanner::Scan(const AppConfig& cfg) const {
    std::vector<DesktopItem> items;
    items.reserve(64);
    ScanDirectory(userDesktop_, false, cfg, items);

    // Avoid duplicate names if both User & Public desktop share identical filename
    std::unordered_set<std::wstring> seen;
    for (const auto& it : items) seen.insert(ToLowerW(it.fileName));

    if (!publicDesktop_.empty() && ToLowerW(publicDesktop_) != ToLowerW(userDesktop_)) {
        std::vector<DesktopItem> pubItems;
        ScanDirectory(publicDesktop_, true, cfg, pubItems);
        for (auto& pi : pubItems) {
            if (seen.insert(ToLowerW(pi.fileName)).second) {
                items.push_back(std::move(pi));
            }
        }
    }

    // Sort naturally like Windows Explorer (StrCmpLogicalW)
    std::sort(items.begin(), items.end(), [](const DesktopItem& a, const DesktopItem& b) {
        if (a.isDirectory != b.isDirectory) return a.isDirectory > b.isDirectory;
        return StrCmpLogicalW(a.displayName.c_str(), b.displayName.c_str()) < 0;
    });

    return items;
}

void DesktopScanner::StartWatching(HWND notifyHwnd) {
    if (watching_.exchange(true)) return;
    stopEvent_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    watchThread_ = std::thread(&DesktopScanner::WatchThreadProc, this, notifyHwnd);
}

void DesktopScanner::StopWatching() {
    if (!watching_.exchange(false)) return;
    if (stopEvent_) SetEvent(stopEvent_);
    if (watchThread_.joinable()) watchThread_.join();
    if (stopEvent_) {
        CloseHandle(stopEvent_);
        stopEvent_ = nullptr;
    }
}

void DesktopScanner::WatchThreadProc(HWND notifyHwnd) {
    HANDLE hUserChange = INVALID_HANDLE_VALUE;
    HANDLE hPubChange = INVALID_HANDLE_VALUE;

    DWORD filter = FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME | FILE_NOTIFY_CHANGE_ATTRIBUTES;
    if (!userDesktop_.empty()) {
        hUserChange = FindFirstChangeNotificationW(userDesktop_.c_str(), FALSE, filter);
    }
    if (!publicDesktop_.empty() && ToLowerW(publicDesktop_) != ToLowerW(userDesktop_)) {
        hPubChange = FindFirstChangeNotificationW(publicDesktop_.c_str(), FALSE, filter);
    }

    HANDLE handles[3];
    int count = 0;
    handles[count++] = stopEvent_;
    int userIdx = -1, pubIdx = -1;
    if (hUserChange != INVALID_HANDLE_VALUE) { userIdx = count; handles[count++] = hUserChange; }
    if (hPubChange != INVALID_HANDLE_VALUE) { pubIdx = count; handles[count++] = hPubChange; }

    while (watching_.load()) {
        DWORD wait = WaitForMultipleObjects((DWORD)count, handles, FALSE, INFINITE);
        if (!watching_.load() || wait == WAIT_OBJECT_0) break;

        bool changed = false;
        if (userIdx >= 0 && wait == WAIT_OBJECT_0 + (DWORD)userIdx) {
            FindNextChangeNotification(hUserChange);
            changed = true;
        } else if (pubIdx >= 0 && wait == WAIT_OBJECT_0 + (DWORD)pubIdx) {
            FindNextChangeNotification(hPubChange);
            changed = true;
        }

        if (changed && IsWindow(notifyHwnd)) {
            // Brief coalesce sleep so batch file operations trigger one clean refresh
            if (WaitForSingleObject(stopEvent_, 220) == WAIT_OBJECT_0) break;
            PostMessageW(notifyHwnd, WM_APP_DESKTOP_CHANGED, 0, 0);
        }
    }

    if (hUserChange != INVALID_HANDLE_VALUE) FindCloseChangeNotification(hUserChange);
    if (hPubChange != INVALID_HANDLE_VALUE) FindCloseChangeNotification(hPubChange);
}

} // namespace dg
