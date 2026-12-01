#include "controls/progress_bar.h"

void ProgressBar::Paint(D2DRenderer& r, const Theme& t) {
    if (!r.valid()) return;

    RectF track = bounds;
    r.FillRectangle(track, D2D1::ColorF(0.90f, 0.90f, 0.92f));
    r.DrawRectangle(track, D2D1::ColorF(0.82f, 0.82f, 0.85f), 1.0f);

    if (value <= 0.0f) return;
    if (value > 1.0f) value = 1.0f;

    RectF fill = track;
    fill.right = fill.left + (track.right - track.left) * value;
    r.FillRectangle(fill, t.accent);
}
