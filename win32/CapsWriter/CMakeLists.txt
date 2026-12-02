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
    message(FATAL_ERROR "CapsWriterGui requires MSVC (Win32++)")
endif()

# Win32++ needs /EHsc (exceptions) and /GR (RTTI).
add_compile_options(/utf-8 /W4 /EHsc /GR)
add_compile_definitions(
    UNICODE _UNICODE
    NOMINMAX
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
    src/resource.rc
    src/app/capswriter_app.cpp

    src/window/main_frame.cpp

    src/tray/tray_controller.cpp
    src/tray/tray_menu.cpp

    src/process/process_manager.cpp

    src/shellcore/shellcore.cpp
    src/shellcore/progress.cpp

    src/config/config_bridge.cpp
)

target_include_directories(capswriter PRIVATE
    ${CMAKE_SOURCE_DIR}/src
    ${CMAKE_SOURCE_DIR}/third_party/Win32xx/include
    ${CMAKE_BINARY_DIR}/generated
)

# Windows SDK libraries — COMctl32 is required by Win32++ for common controls.
target_link_libraries(capswriter PRIVATE
    Comctl32      # Common Controls (tab, list, progress, button, edit, etc.)
    shell32       # Shell_NotifyIconW, ShellExecuteW
    ole32         # COM (ShellExecuteW etc.) — Win32++ CWinApp already calls OleInitialize
    user32        # Window manager
    gdi32         # GDI
    ws2_32        # Winsock (tcpPortOpen probe)
    shlwapi       # Path helpers
)

# DPI awareness manifest — embed into the .exe so CreateWindowExW gets correct DPI.
set_target_properties(capswriter PROPERTIES
    WIN32_EXECUTABLE TRUE
)
