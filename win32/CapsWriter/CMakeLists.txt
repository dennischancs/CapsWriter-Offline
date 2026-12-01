cmake_minimum_required(VERSION 3.25)
project(CapsWriterGui VERSION 1.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Static CRT linking → self-contained .exe, no VC Redistributable required.
if(NOT DEFINED CMAKE_MSVC_RUNTIME_LIBRARY)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

if(NOT MSVC)
    message(FATAL_ERROR "CapsWriterGui requires MSVC (Windows SDK / D2D / NT API)")
endif()

# Mirror Pulse compile flags.
add_compile_options(/utf-8 /permissive- /W4 /EHsc)
add_compile_definitions(
    UNICODE _UNICODE
    WIN32_LEAN_AND_MEAN NOMINMAX
    _WIN32_WINNT=0x0A00  # Windows 10 minimum
    WINVER=0x0A00
)

# Version header generation.
configure_file(
    cmake/capswriter_version.h.in
    ${CMAKE_BINARY_DIR}/generated/capswriter_version.h
    @ONLY
)

add_executable(capswriter WIN32
    src/main.cpp
    src/app/capswriter_app.cpp

    src/renderer/d2d_renderer.cpp
    src/renderer/text_renderer.cpp

    src/theme/theme.cpp

    src/window/main_window.cpp
    src/window/batch_window.cpp
    src/window/settings_window.cpp

    src/tray/tray_controller.cpp
    src/tray/tray_menu.cpp

    src/process/process_manager.cpp

    src/shellcore/shellcore.cpp
    src/shellcore/progress.cpp

    src/controls/control.cpp
    src/controls/button.cpp
    src/controls/edit.cpp
    src/controls/checkbox.cpp
    src/controls/combobox.cpp
    src/controls/tabview.cpp
    src/controls/progress_bar.cpp
    src/controls/log_view.cpp

    src/ui/drag_drop.cpp

    src/config/config_bridge.cpp
)

target_include_directories(capswriter PRIVATE
    ${CMAKE_SOURCE_DIR}/src
    ${CMAKE_BINARY_DIR}/generated
)

# Windows SDK libraries for D2D / DWrite / tray / drag-drop / shell.
target_link_libraries(capswriter PRIVATE
    d2d1          # Direct2D
    dwrite        # DirectWrite
    wicodec       # WIC for image decoding (placeholder)
    shcore        # DPI awareness
    shell32       # Shell_NotifyIconW, ShellExecuteW, IDropTarget
    ole32         # COM (IDropTarget, CoInitializeEx)
    user32        # Window manager
    gdi32         # GDI (fallback, icon creation)
    oleaut32      # BSTR variants (placeholder)
    ws2_32        # Winsock (tcpPortOpen probe)
)

# DPI awareness manifest — embed into the .exe so CreateWindowExW gets correct DPI.
set_target_properties(capswriter PROPERTIES
    WIN32_EXECUTABLE TRUE
)
