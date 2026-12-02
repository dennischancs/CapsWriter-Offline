cmake_minimum_required(VERSION 3.25)
project(CapsWriterGui VERSION 2.8.0 LANGUAGES C CXX)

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

set(CAPSWRITER_RUNTIME_PAYLOAD "" CACHE FILEPATH "Archive embedded in the standalone GUI")
if(CAPSWRITER_RUNTIME_PAYLOAD)
    get_filename_component(runtime_payload "${CAPSWRITER_RUNTIME_PAYLOAD}" ABSOLUTE)
    if(NOT EXISTS "${runtime_payload}" OR IS_DIRECTORY "${runtime_payload}")
        message(FATAL_ERROR "CAPSWRITER_RUNTIME_PAYLOAD must identify a runtime archive")
    endif()
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${runtime_payload}")
    file(SHA256 "${runtime_payload}" CAPSWRITER_RUNTIME_SHA256)
    configure_file("${runtime_payload}" generated/capswriter_runtime.pak COPYONLY)
endif()
configure_file(cmake/capswriter_runtime.h.in generated/capswriter_runtime.h @ONLY)

add_executable(capswriter WIN32
    src/main.cpp
    src/resource.rc
    src/app/capswriter_app.cpp
    src/app/install_paths.cpp
    src/app/bundled_runtime.cpp

    src/window/main_frame.cpp
    src/window/log_view.cpp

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
    advapi32      # Per-user window preferences
    user32        # Window manager
    gdi32         # GDI
    ws2_32        # Winsock (tcpPortOpen probe)
    shlwapi       # Path helpers
    windowsapp    # Windows.Data.Json
    cabinet       # Runtime archive decompression
    bcrypt        # Runtime archive SHA-256
)

# resource.rc embeds the manifest for visual styles and per-monitor DPI.
target_link_options(capswriter PRIVATE /MANIFEST:NO)

include(CTest)
if(BUILD_TESTING)
    add_executable(capswriter_install_test
        tests/install_paths_test.cpp
        src/app/install_paths.cpp
    )
    target_include_directories(capswriter_install_test PRIVATE src)
    add_test(NAME install_paths COMMAND capswriter_install_test)

    add_executable(capswriter_process_test
        tests/process_manager_test.cpp
        src/process/process_manager.cpp
    )
    target_include_directories(capswriter_process_test PRIVATE src)
    # Exercise launching an executable whose own path contains spaces.
    set_target_properties(capswriter_process_test PROPERTIES OUTPUT_NAME "CapsWriter Process Test")
    add_test(NAME process_manager COMMAND capswriter_process_test)
    set_tests_properties(process_manager PROPERTIES TIMEOUT 30)

    add_executable(capswriter_model_test
        tests/model_catalog_test.cpp
        src/shellcore/shellcore.cpp
    )
    target_include_directories(capswriter_model_test PRIVATE src)
    add_test(NAME model_catalog COMMAND capswriter_model_test)

    add_executable(capswriter_progress_test
        tests/progress_test.cpp
        src/shellcore/progress.cpp
        src/shellcore/shellcore.cpp
    )
    target_include_directories(capswriter_progress_test PRIVATE src)
    add_test(NAME batch_progress COMMAND capswriter_progress_test)

    add_executable(capswriter_config_test
        tests/config_bridge_test.cpp
        src/config/config_bridge.cpp
    )
    target_include_directories(capswriter_config_test PRIVATE src)
    target_link_libraries(capswriter_config_test PRIVATE windowsapp)
    set_target_properties(capswriter_config_test PROPERTIES OUTPUT_NAME "CapsWriter Config Test")
    add_test(NAME config_bridge COMMAND capswriter_config_test)
    set_tests_properties(config_bridge PROPERTIES TIMEOUT 30)
endif()
