#pragma once

#include <windows.h>
#include "config.h"

namespace dg {

// Applies Windows 10/11 native Acrylic / Blur / Translucent effect and rounded corners
void ApplyGlassEffect(HWND hwnd, const AppConfig& cfg);
// Fast animation-safe opacity update (updates WCA_ACCENT_POLICY only, never resets DWM frame margins)
void UpdateGlassOpacityOnly(HWND hwnd, const AppConfig& cfg, int opacityOverride);

// Enables dark or light titlebar for settings dialog
void ApplyImmersiveDarkMode(HWND hwnd, bool dark);

// Finds the Windows desktop FolderView SysListView32 (works on Win10 & Win11 24H2+)
HWND FindDesktopListView();

// Safely toggles native desktop icons visibility (returns true on success)
bool SetNativeDesktopIconsVisible(bool visible);
bool AreNativeDesktopIconsVisible();

// Returns Progman window handle (desktop owner)
HWND GetDesktopOwnerWindow();

// Reduces process working set to minimize memory usage
void TrimWorkingSet();

} // namespace dg
