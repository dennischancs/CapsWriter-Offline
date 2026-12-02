#pragma once

#include <windows.h>
#include "resource.h"

// Shared handles are owned by the system for the lifetime of the module.
inline HICON LoadAppIcon(UINT dpi, bool use_small_size) {
    const int width = GetSystemMetricsForDpi(use_small_size ? SM_CXSMICON : SM_CXICON, dpi);
    const int height = GetSystemMetricsForDpi(use_small_size ? SM_CYSMICON : SM_CYICON, dpi);
    auto icon = static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr),
        MAKEINTRESOURCEW(IDI_CAPSWRITER_ICON), IMAGE_ICON, width, height, LR_SHARED));
    return icon ? icon : LoadIconW(nullptr, IDI_APPLICATION);
}
