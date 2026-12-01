#pragma once

#include "renderer/d2d_renderer.h"

// Light / dark theme color palettes (Phase 0: light only).
struct Theme {
    D2D1_COLOR_F background;       // Window background
    D2D1_COLOR_F panel;            // Group box / panel background
    D2D1_COLOR_F panel_border;     // Group box border
    D2D1_COLOR_F text_primary;     // Regular text
    D2D1_COLOR_F text_secondary;   // Hint / disabled
    D2D1_COLOR_F accent;           // Primary button / active
    D2D1_COLOR_F hover;            // Button hover fill
    D2D1_COLOR_F pressed;          // Button pressed fill
    D2D1_COLOR_F ready_green;      // Lamp state
    D2D1_COLOR_F ready_yellow;
    D2D1_COLOR_F ready_red;

    static Theme Light();
    static Theme Dark();

    // Cached foreground brush color for label-free controls.
    bool is_dark = false;
};
