cmake_minimum_required(VERSION 3.20)
project(DeskGlass LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_executable(DeskGlass WIN32
    src/main.cpp
    src/config.cpp
    src/glass_helper.cpp
    src/comp_engine.cpp
    src/icon_cache.cpp
    src/desktop_scanner.cpp
    src/shell_ops.cpp
    src/category_window.cpp
    src/tray_manager.cpp
    src/settings_window.cpp
    src/app_controller.cpp
    res/app.manifest
)

target_compile_definitions(DeskGlass PRIVATE
    UNICODE
    _UNICODE
    NOMINMAX
    WIN32_LEAN_AND_MEAN
)

if(MSVC)
    target_compile_options(DeskGlass PRIVATE
        /W3
        /utf-8
        /EHsc
        $<$<CONFIG:Release>:/O2 /Os /GL /Gy /Gw>
    )
    target_link_options(DeskGlass PRIVATE
        $<$<CONFIG:Release>:/LTCG /OPT:REF /OPT:ICF>
    )
    set_property(TARGET DeskGlass PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

target_link_libraries(DeskGlass PRIVATE
    user32
    gdi32
    msimg32
    gdiplus
    dwmapi
    d3d11
    d2d1
    dxguid
    windowsapp
    coremessaging
    shell32
    ole32
    oleaut32
    uuid
    shlwapi
    comctl32
    comdlg32
    uxtheme
    propsys
    psapi
    advapi32
)
