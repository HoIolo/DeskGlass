#pragma once

#include <windows.h>
#include <string>
#include <vector>
#include <unordered_map>

namespace dg {

enum class BlurMode : int {
    Acrylic = 0,
    Blur = 1,
    Solid = 2
};

struct CategoryConfig {
    std::wstring id;
    std::wstring name;
    std::wstring extensions; // semicolon-separated, e.g. ".png;.jpg;.webp"
    bool matchFolders = false;
    bool builtin = false;
    int posX = -1;
    int posY = -1;
    bool hasCustomPos = false;
    bool pinned = false;
};

struct AppConfig {
    // Glass & Appearance
    BlurMode blurMode = BlurMode::Acrylic;
    int tintR = 22;
    int tintG = 26;
    int tintB = 36;
    int opacity = 155;         // 25..245
    int borderAlpha = 68;      // 0..255
    int textR = 245;
    int textG = 248;
    int textB = 255;
    int accentR = 96;
    int accentG = 165;
    int accentB = 250;
    int cornerRadius = 16;
    bool lightText = true;

    // Layout & Behavior
    int collapsedSize = 82;    // width of collapsed tile (height = collapsedSize + 20)
    int iconSize = 44;         // icon size inside expanded panel
    int gridColumns = 5;       // columns in expanded panel
    int maxVisibleRows = 5;    // max rows before scrolling
    int expandDelayMs = 100;   // hover delay to expand
    int collapseDelayMs = 280; // leave delay to collapse
    bool alwaysOnTop = false;
    bool hideEmptyCategories = true;
    bool hideNativeDesktopIcons = true;
    bool showImageThumbnails = true;
    bool autoStart = false;
    int arrangePreset = 0;     // 0 = Right column, 1 = Bottom-Right row, 2 = Left column

    // Categories & overrides
    std::vector<CategoryConfig> categories;
    std::unordered_map<std::wstring, std::wstring> manualOverrides; // lower(filename) -> categoryId

    static AppConfig CreateDefault();
    void ApplyThemePreset(int presetIndex);
};

std::wstring GetConfigFilePath();
bool LoadConfig(AppConfig& outConfig);
bool SaveConfig(const AppConfig& config);

// Auto-start registry helper
bool SetAutoStartEnabled(bool enabled);
bool IsAutoStartEnabled();

// UTF-8 / UTF-16 helpers
std::string WideToUtf8(const std::wstring& w);
std::wstring Utf8ToWide(const std::string& s);
std::wstring ToLowerW(const std::wstring& s);

} // namespace dg
