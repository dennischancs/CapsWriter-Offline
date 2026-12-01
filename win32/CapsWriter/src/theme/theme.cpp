#include "theme/theme.h"

// Pulse-style light theme palette.
Theme Theme::Light() {
    using D2D1::ColorF;
    Theme t;
    t.is_dark = false;
    t.background     = ColorF(0.98f, 0.98f, 0.99f);   // Almost white
    t.panel          = ColorF(1.00f, 1.00f, 1.00f);   // Pure white
    t.panel_border   = ColorF(0.88f, 0.88f, 0.90f);
    t.text_primary   = ColorF(0.12f, 0.12f, 0.14f);   // Near black
    t.text_secondary = ColorF(0.45f, 0.45f, 0.50f);
    t.accent         = ColorF(0.21f, 0.49f, 0.87f);   // Windows blue
    t.hover          = ColorF(0.26f, 0.55f, 0.92f);
    t.pressed        = ColorF(0.17f, 0.43f, 0.80f);
    t.ready_green    = ColorF(0.18f, 0.62f, 0.27f);   // Pulse green
    t.ready_yellow   = ColorF(0.88f, 0.69f, 0.00f);
    t.ready_red      = ColorF(0.84f, 0.27f, 0.27f);
    return t;
}

Theme Theme::Dark() {
    using D2D1::ColorF;
    Theme t;
    t.is_dark = true;
    t.background     = ColorF(0.12f, 0.13f, 0.14f);
    t.panel          = ColorF(0.18f, 0.20f, 0.22f);
    t.panel_border   = ColorF(0.28f, 0.30f, 0.34f);
    t.text_primary   = ColorF(0.95f, 0.96f, 0.97f);
    t.text_secondary = ColorF(0.60f, 0.62f, 0.66f);
    t.accent         = ColorF(0.46f, 0.74f, 1.00f);
    t.hover          = ColorF(0.55f, 0.80f, 1.00f);
    t.pressed        = ColorF(0.38f, 0.66f, 0.96f);
    t.ready_green    = ColorF(0.44f, 0.82f, 0.49f);
    t.ready_yellow   = ColorF(0.98f, 0.82f, 0.26f);
    t.ready_red      = ColorF(0.94f, 0.47f, 0.47f);
    return t;
}
