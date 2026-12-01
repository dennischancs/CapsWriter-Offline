#include "controls/control.h"

void Control::Paint(D2DRenderer& /*r*/, const Theme& /*t*/) {
    // Default: do nothing. Subclass paints on top of its bounds.
}

void Control::Layout() {
    // Default: no-op — absolute positioning; callers set bounds directly.
}
