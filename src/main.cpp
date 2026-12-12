#include <windows.h>
#include <roapi.h>
#include <ole2.h>
#include <objidl.h>
#include <gdiplus.h>
#include <commctrl.h>
#include "app_controller.h"

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR, int) {
    // Single-instance guard so DeskGlass never launches duplicate tray icons
    HANDLE hMutex = CreateMutexW(nullptr, TRUE, L"Local\\DeskGlass_SingleInstance_Mutex_v1");
    if (hMutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        CloseHandle(hMutex);
        return 0;
    }

    // Per-Monitor V2 DPI awareness for razor-sharp rendering on 100%~250% scaling
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    // Initialize WinRT STA first (for Windows.UI.Composition GPU compositor), then OLE (for native Shell Drag & Drop)
    HRESULT roHr = RoInitialize(RO_INIT_SINGLETHREADED);
    HRESULT oleHr = OleInitialize(nullptr);
    if (FAILED(oleHr)) {
        if (SUCCEEDED(roHr)) RoUninitialize();
        if (hMutex) CloseHandle(hMutex);
        return 1;
    }

    INITCOMMONCONTROLSEX icc = { sizeof(icc), ICC_STANDARD_CLASSES | ICC_BAR_CLASSES | ICC_LISTVIEW_CLASSES };
    InitCommonControlsEx(&icc);

    ULONG_PTR gdiplusToken = 0;
    Gdiplus::GdiplusStartupInput gdipInput;
    Gdiplus::GdiplusStartup(&gdiplusToken, &gdipInput, nullptr);

    int exitCode = 0;
    {
        dg::AppController app;
        if (app.Init(hInstance)) {
            exitCode = app.RunMessageLoop();
        }
        app.Shutdown();
    }

    Gdiplus::GdiplusShutdown(gdiplusToken);
    OleUninitialize();
    if (SUCCEEDED(roHr)) RoUninitialize();
    if (hMutex) CloseHandle(hMutex);
    return exitCode;
}
