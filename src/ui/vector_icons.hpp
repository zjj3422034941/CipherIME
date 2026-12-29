#pragma once
#include <windows.h>
#include <gdiplus.h>
#include <cmath>

namespace cime::ui_icon {

enum class Kind {
    Home,
    Lock,
    Unlock,
    Shield,
    Keyboard,
    Sparkles,
    Sliders,
    Shuffle,
    Close,
    ChevronLeft,
    ChevronRight,
    Backspace,
    ShiftArrow,
    EnterArrow,
    Sun,
    Moon,
    Database,
    User,
    Palette,
    Command,
    Sync,
    Info,
    Bolt,
    Clock,
    BarChart,
    Calendar,
    Minimize
};

// Pure GDI+ anti-aliased geometric icons (1.6px stroke, round caps/joins).
// Zero font/emoji dependency -> never shows tofu boxes on any Windows system!
inline void draw(Gdiplus::Graphics& g, Kind kind, float cx, float cy, float size,
                 Gdiplus::Color col, float stroke_w = 1.65f) {
    Gdiplus::Pen pen(col, stroke_w);
    pen.SetStartCap(Gdiplus::LineCapRound);
    pen.SetEndCap(Gdiplus::LineCapRound);
    pen.SetLineJoin(Gdiplus::LineJoinRound);
    Gdiplus::SolidBrush br(col);

    const float r = size * 0.5f;
    const float x = cx - r;
    const float y = cy - r;

    switch (kind) {
        case Kind::Home: {
            // Clean minimalist house roof + base
            Gdiplus::PointF roof[3] = {
                {x + size * 0.12f, cy - size * 0.04f},
                {cx,               y + size * 0.12f},
                {x + size * 0.88f, cy - size * 0.04f}
            };
            g.DrawLines(&pen, roof, 3);
            Gdiplus::PointF body[4] = {
                {x + size * 0.24f, cy - size * 0.04f},
                {x + size * 0.24f, y + size * 0.86f},
                {x + size * 0.76f, y + size * 0.86f},
                {x + size * 0.76f, cy - size * 0.04f}
            };
            g.DrawLines(&pen, body, 4);
            break;
        }
        case Kind::Lock: {
            // Padlock shackle + rounded body
            float bw = size * 0.68f, bh = size * 0.48f;
            float bx = cx - bw * 0.5f, by = cy - size * 0.02f;
            Gdiplus::GraphicsPath body;
            float rad = size * 0.12f;
            body.AddArc(bx, by, rad * 2, rad * 2, 180, 90);
            body.AddArc(bx + bw - rad * 2, by, rad * 2, rad * 2, 270, 90);
            body.AddArc(bx + bw - rad * 2, by + bh - rad * 2, rad * 2, rad * 2, 0, 90);
            body.AddArc(bx, by + bh - rad * 2, rad * 2, rad * 2, 90, 90);
            body.CloseFigure();
            g.DrawPath(&pen, &body);

            float sw = size * 0.40f;
            g.DrawArc(&pen, cx - sw * 0.5f, y + size * 0.10f, sw, sw, 180, 180);
            g.DrawLine(&pen, cx - sw * 0.5f, y + size * 0.10f + sw * 0.5f, cx - sw * 0.5f, by);
            g.DrawLine(&pen, cx + sw * 0.5f, y + size * 0.10f + sw * 0.5f, cx + sw * 0.5f, by);
            g.FillEllipse(&br, cx - size * 0.06f, by + bh * 0.42f, size * 0.12f, size * 0.12f);
            break;
        }
        case Kind::Unlock: {
            float bw = size * 0.68f, bh = size * 0.48f;
            float bx = cx - bw * 0.5f, by = cy - size * 0.02f;
            Gdiplus::GraphicsPath body;
            float rad = size * 0.12f;
            body.AddArc(bx, by, rad * 2, rad * 2, 180, 90);
            body.AddArc(bx + bw - rad * 2, by, rad * 2, rad * 2, 270, 90);
            body.AddArc(bx + bw - rad * 2, by + bh - rad * 2, rad * 2, rad * 2, 0, 90);
            body.AddArc(bx, by + bh - rad * 2, rad * 2, rad * 2, 90, 90);
            body.CloseFigure();
            g.DrawPath(&pen, &body);

            float sw = size * 0.40f;
            g.DrawArc(&pen, cx - sw * 0.5f, y + size * 0.08f, sw, sw, 195, 145);
            g.DrawLine(&pen, cx - sw * 0.5f, y + size * 0.08f + sw * 0.5f, cx - sw * 0.5f, by);
            break;
        }
        case Kind::Shield: {
            Gdiplus::PointF pts[5] = {
                {cx,               y + size * 0.10f},
                {x + size * 0.84f, y + size * 0.24f},
                {x + size * 0.80f, y + size * 0.62f},
                {cx,               y + size * 0.90f},
                {x + size * 0.20f, y + size * 0.62f}
            };
            Gdiplus::GraphicsPath p;
            p.AddLine(pts[0], pts[1]);
            p.AddLine(pts[1], pts[2]);
            p.AddLine(pts[2], pts[3]);
            p.AddLine(pts[3], pts[4]);
            p.AddLine(pts[4], Gdiplus::PointF(x + size * 0.16f, y + size * 0.24f));
            p.CloseFigure();
            g.DrawPath(&pen, &p);
            // Tiny check inside shield
            Gdiplus::PointF ck[3] = {
                {cx - size * 0.14f, cy + size * 0.02f},
                {cx - size * 0.02f, cy + size * 0.14f},
                {cx + size * 0.18f, cy - size * 0.10f}
            };
            g.DrawLines(&pen, ck, 3);
            break;
        }
        case Kind::Keyboard: {
            float kw = size * 0.86f, kh = size * 0.60f;
            float kx = cx - kw * 0.5f, ky = cy - kh * 0.5f;
            Gdiplus::GraphicsPath box;
            float rad = size * 0.11f;
            box.AddArc(kx, ky, rad * 2, rad * 2, 180, 90);
            box.AddArc(kx + kw - rad * 2, ky, rad * 2, rad * 2, 270, 90);
            box.AddArc(kx + kw - rad * 2, ky + kh - rad * 2, rad * 2, rad * 2, 0, 90);
            box.AddArc(kx, ky + kh - rad * 2, rad * 2, rad * 2, 90, 90);
            box.CloseFigure();
            g.DrawPath(&pen, &box);
            // Key dots + spacebar
            float dot = std::max(1.8f, size * 0.09f);
            for (int i = 0; i < 4; ++i) {
                float dx = kx + kw * (0.18f + i * 0.20f);
                g.FillEllipse(&br, dx - dot * 0.5f, ky + kh * 0.30f - dot * 0.5f, dot, dot);
            }
            g.DrawLine(&pen, kx + kw * 0.25f, ky + kh * 0.70f, kx + kw * 0.75f, ky + kh * 0.70f);
            break;
        }
        case Kind::Sparkles: {
            // Crisp 4-point star
            Gdiplus::PointF st[8] = {
                {cx,               y + size * 0.10f},
                {cx + size * 0.12f, cy - size * 0.12f},
                {x + size * 0.90f, cy},
                {cx + size * 0.12f, cy + size * 0.12f},
                {cx,               y + size * 0.90f},
                {cx - size * 0.12f, cy + size * 0.12f},
                {x + size * 0.10f, cy},
                {cx - size * 0.12f, cy - size * 0.12f}
            };
            g.DrawPolygon(&pen, st, 8);
            break;
        }
        case Kind::Sliders: {
            float y1 = cy - size * 0.24f, y2 = cy, y3 = cy + size * 0.24f;
            g.DrawLine(&pen, x + size * 0.14f, y1, x + size * 0.86f, y1);
            g.DrawLine(&pen, x + size * 0.14f, y2, x + size * 0.86f, y2);
            g.DrawLine(&pen, x + size * 0.14f, y3, x + size * 0.86f, y3);
            float kr = size * 0.10f;
            g.FillEllipse(&br, x + size * 0.32f - kr, y1 - kr, kr * 2, kr * 2);
            g.FillEllipse(&br, x + size * 0.66f - kr, y2 - kr, kr * 2, kr * 2);
            g.FillEllipse(&br, x + size * 0.44f - kr, y3 - kr, kr * 2, kr * 2);
            break;
        }
        case Kind::Shuffle: {
            g.DrawLine(&pen, x + size * 0.16f, y + size * 0.28f, x + size * 0.82f, y + size * 0.74f);
            g.DrawLine(&pen, x + size * 0.16f, y + size * 0.74f, x + size * 0.82f, y + size * 0.28f);
            g.DrawLine(&pen, x + size * 0.64f, y + size * 0.24f, x + size * 0.84f, y + size * 0.28f);
            g.DrawLine(&pen, x + size * 0.64f, y + size * 0.78f, x + size * 0.84f, y + size * 0.74f);
            break;
        }
        case Kind::Close: {
            float d = size * 0.28f;
            g.DrawLine(&pen, cx - d, cy - d, cx + d, cy + d);
            g.DrawLine(&pen, cx + d, cy - d, cx - d, cy + d);
            break;
        }
        case Kind::ChevronLeft: {
            Gdiplus::PointF pts[3] = {
                {cx + size * 0.14f, cy - size * 0.26f},
                {cx - size * 0.14f, cy},
                {cx + size * 0.14f, cy + size * 0.26f}
            };
            g.DrawLines(&pen, pts, 3);
            break;
        }
        case Kind::ChevronRight: {
            Gdiplus::PointF pts[3] = {
                {cx - size * 0.14f, cy - size * 0.26f},
                {cx + size * 0.14f, cy},
                {cx - size * 0.14f, cy + size * 0.26f}
            };
            g.DrawLines(&pen, pts, 3);
            break;
        }
        case Kind::Backspace: {
            Gdiplus::PointF pts[5] = {
                {x + size * 0.14f, cy},
                {x + size * 0.36f, y + size * 0.22f},
                {x + size * 0.88f, y + size * 0.22f},
                {x + size * 0.88f, y + size * 0.78f},
                {x + size * 0.36f, y + size * 0.78f}
            };
            g.DrawPolygon(&pen, pts, 5);
            g.DrawLine(&pen, cx - size * 0.02f, cy - size * 0.12f, cx + size * 0.22f, cy + size * 0.12f);
            g.DrawLine(&pen, cx + size * 0.22f, cy - size * 0.12f, cx - size * 0.02f, cy + size * 0.12f);
            break;
        }
        case Kind::ShiftArrow: {
            Gdiplus::PointF pts[7] = {
                {cx,               y + size * 0.14f},
                {x + size * 0.84f, cy + size * 0.04f},
                {x + size * 0.64f, cy + size * 0.04f},
                {x + size * 0.64f, y + size * 0.84f},
                {x + size * 0.36f, y + size * 0.84f},
                {x + size * 0.36f, cy + size * 0.04f},
                {x + size * 0.16f, cy + size * 0.04f}
            };
            g.DrawPolygon(&pen, pts, 7);
            break;
        }
        case Kind::EnterArrow: {
            Gdiplus::PointF pts[3] = {
                {x + size * 0.82f, y + size * 0.26f},
                {x + size * 0.82f, cy + size * 0.12f},
                {x + size * 0.20f, cy + size * 0.12f}
            };
            g.DrawLines(&pen, pts, 3);
            Gdiplus::PointF tip[3] = {
                {x + size * 0.36f, cy - size * 0.06f},
                {x + size * 0.18f, cy + size * 0.12f},
                {x + size * 0.36f, cy + size * 0.30f}
            };
            g.DrawLines(&pen, tip, 3);
            break;
        }
        case Kind::Sun: {
            float cr = size * 0.20f;
            g.DrawEllipse(&pen, cx - cr, cy - cr, cr * 2, cr * 2);
            for (int i = 0; i < 8; ++i) {
                float ang = i * 3.14159265f / 4.0f;
                g.DrawLine(&pen,
                           cx + std::cos(ang) * size * 0.30f, cy + std::sin(ang) * size * 0.30f,
                           cx + std::cos(ang) * size * 0.42f, cy + std::sin(ang) * size * 0.42f);
            }
            break;
        }
        case Kind::Moon: {
            g.DrawArc(&pen, cx - size * 0.30f, cy - size * 0.30f, size * 0.60f, size * 0.60f, 35, 250);
            g.DrawArc(&pen, cx - size * 0.10f, cy - size * 0.34f, size * 0.46f, size * 0.46f, 80, 140);
            break;
        }
        case Kind::Database: {
            float ew = size * 0.72f, eh = size * 0.24f;
            float ex = cx - ew * 0.5f;
            g.DrawEllipse(&pen, ex, y + size * 0.12f, ew, eh);
            g.DrawLine(&pen, ex, y + size * 0.24f, ex, y + size * 0.76f);
            g.DrawLine(&pen, ex + ew, y + size * 0.24f, ex + ew, y + size * 0.76f);
            g.DrawArc(&pen, ex, y + size * 0.38f, ew, eh, 0, 180);
            g.DrawArc(&pen, ex, y + size * 0.64f, ew, eh, 0, 180);
            break;
        }
        case Kind::User: {
            float hr = size * 0.18f;
            g.DrawEllipse(&pen, cx - hr, y + size * 0.14f, hr * 2, hr * 2);
            g.DrawArc(&pen, cx - size * 0.34f, y + size * 0.54f, size * 0.68f, size * 0.52f, 190, 160);
            break;
        }
        case Kind::Palette: {
            g.DrawEllipse(&pen, x + size * 0.12f, y + size * 0.12f, size * 0.76f, size * 0.76f);
            float dr = std::max(1.8f, size * 0.08f);
            g.FillEllipse(&br, cx - size * 0.18f - dr, cy - size * 0.10f - dr, dr * 2, dr * 2);
            g.FillEllipse(&br, cx + size * 0.02f - dr, cy - size * 0.20f - dr, dr * 2, dr * 2);
            g.FillEllipse(&br, cx + size * 0.18f - dr, cy - size * 0.04f - dr, dr * 2, dr * 2);
            g.FillEllipse(&br, cx + size * 0.06f - dr, cy + size * 0.18f - dr, dr * 2, dr * 2);
            break;
        }
        case Kind::Command: {
            float d = size * 0.24f, lr = size * 0.14f;
            g.DrawRectangle(&pen, cx - d * 0.5f, cy - d * 0.5f, d, d);
            g.DrawEllipse(&pen, cx - d * 0.5f - lr * 1.6f, cy - d * 0.5f - lr * 1.6f, lr * 1.7f, lr * 1.7f);
            g.DrawEllipse(&pen, cx + d * 0.5f - lr * 0.1f, cy - d * 0.5f - lr * 1.6f, lr * 1.7f, lr * 1.7f);
            g.DrawEllipse(&pen, cx - d * 0.5f - lr * 1.6f, cy + d * 0.5f - lr * 0.1f, lr * 1.7f, lr * 1.7f);
            g.DrawEllipse(&pen, cx + d * 0.5f - lr * 0.1f, cy + d * 0.5f - lr * 0.1f, lr * 1.7f, lr * 1.7f);
            break;
        }
        case Kind::Sync: {
            g.DrawArc(&pen, x + size * 0.16f, y + size * 0.16f, size * 0.68f, size * 0.68f, 200, 145);
            g.DrawArc(&pen, x + size * 0.16f, y + size * 0.16f, size * 0.68f, size * 0.68f, 20, 145);
            break;
        }
        case Kind::Info: {
            g.DrawEllipse(&pen, x + size * 0.12f, y + size * 0.12f, size * 0.76f, size * 0.76f);
            float dr = std::max(1.5f, size * 0.07f);
            g.FillEllipse(&br, cx - dr, y + size * 0.28f - dr, dr * 2, dr * 2);
            g.DrawLine(&pen, cx, y + size * 0.44f, cx, y + size * 0.72f);
            break;
        }
        case Kind::Bolt: {
            Gdiplus::PointF pts[4] = {
                {cx + size * 0.08f, y + size * 0.10f},
                {x + size * 0.22f,  cy + size * 0.04f},
                {x + size * 0.78f,  cy - size * 0.04f},
                {cx - size * 0.08f, y + size * 0.90f}
            };
            g.DrawLines(&pen, pts, 4);
            break;
        }
        case Kind::Clock: {
            g.DrawEllipse(&pen, x + size * 0.12f, y + size * 0.12f, size * 0.76f, size * 0.76f);
            g.DrawLine(&pen, cx, cy, cx, y + size * 0.28f);
            g.DrawLine(&pen, cx, cy, cx + size * 0.20f, cy + size * 0.08f);
            break;
        }
        case Kind::BarChart: {
            g.DrawRectangle(&pen, x + size * 0.14f, y + size * 0.46f, size * 0.18f, size * 0.38f);
            g.DrawRectangle(&pen, cx - size * 0.09f, y + size * 0.20f, size * 0.18f, size * 0.64f);
            g.DrawRectangle(&pen, x + size * 0.68f, y + size * 0.34f, size * 0.18f, size * 0.50f);
            break;
        }
        case Kind::Calendar: {
            g.DrawRectangle(&pen, x + size * 0.14f, y + size * 0.22f, size * 0.72f, size * 0.64f);
            g.DrawLine(&pen, x + size * 0.14f, y + size * 0.42f, x + size * 0.86f, y + size * 0.42f);
            g.DrawLine(&pen, x + size * 0.34f, y + size * 0.12f, x + size * 0.34f, y + size * 0.28f);
            g.DrawLine(&pen, x + size * 0.66f, y + size * 0.12f, x + size * 0.66f, y + size * 0.28f);
            break;
        }
        case Kind::Minimize: {
            g.DrawLine(&pen, cx - size * 0.28f, cy, cx + size * 0.28f, cy);
            break;
        }
    }
}

} // namespace cime::ui_icon
