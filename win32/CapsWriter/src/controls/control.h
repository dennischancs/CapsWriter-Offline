#pragma once

#include "renderer/d2d_renderer.h"
#include "theme/theme.h"

#include <d2d1.h>
#include <dwrite.h>
#include <string>
#include <string_view>
#include <vector>
#include <functional>
#include <memory>
#include <optional>
#include <windows.h>

// Absolute rect on screen (in DIPs).
using RectF = D2D1_RECT_F;
using PointF = D2D1_POINT_2F;

// Control is the base class for all D2D-rendered widgets.
class Control {
public:
    virtual ~Control() = default;

    RectF bounds = {};           // DIPs, relative to parent.
    bool visible = true;
    bool enabled = true;

    // Hit test (in local DIPs). Default: point inside bounds.
    virtual bool HitTest(PointF p) const {
        return visible && p.x >= bounds.left && p.x <= bounds.right &&
               p.y >= bounds.top && p.y <= bounds.bottom;
    }

    // Painting — called by parent when invalidated.
    virtual void Paint(D2DRenderer& r, const Theme& t);

    // Mouse / keyboard — handlers return true if consumed.
    virtual bool OnMouseDown(PointF p) { return false; }
    virtual bool OnMouseUp(PointF p)   { return false; }
    virtual bool OnMouseMove(PointF p) { return false; }
    virtual bool OnMouseWheel(float delta, PointF p) { return false; }
    virtual bool OnKeyDown(UINT vk)     { return false; }
    virtual bool OnChar(UINT ch)        { return false; }

    // Layout — default: no-op. Override if control wants to auto-size.
    virtual void Layout();
};
