// Platform-independent state and geometry for the native UIKit touch controller.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <utility>

namespace touch_controller {

struct Point { float x = 0, y = 0; };
struct Bounds { float x = 0, y = 0, width = 0, height = 0; };
enum Control : unsigned { LeftStick, RightStick, A, B, X, Y, DUp, DDown, DLeft, DRight, L, R, ZL, ZR, Plus, Minus, Count };

struct Layout {
    std::array<Point, Count> center{};  // normalized to the safe-area rectangle
    static Layout defaults(bool tablet) {
        Layout l;
        const float inset = tablet ? 0.02f : 0.0f;
        l.center = {{{.15f,.74f},{.85f,.74f},
                     {.88f,.47f},{.82f,.59f},{.82f,.35f},{.76f,.47f},
                     {.13f,.37f},{.13f,.56f},{.075f,.465f},{.185f,.465f},
                     {.14f+inset,.11f},{.86f-inset,.11f},{.37f,.11f},{.63f,.11f},
                     {.48f,.105f},{.57f,.105f}}};
        return l;
    }
    void sanitize() {
        for (auto& p : center) {
            if (!std::isfinite(p.x)) p.x = .5f;
            if (!std::isfinite(p.y)) p.y = .5f;
            p.x = std::clamp(p.x, .015f, .985f);
            p.y = std::clamp(p.y, .04f, .96f);
        }
    }
    std::string encode() const {
        std::string s;
        char b[48];
        for (const auto& p : center) {
            std::snprintf(b, sizeof b, "%s%.5f,%.5f", s.empty() ? "" : ";", p.x, p.y);
            s += b;
        }
        return s;
    }
    static bool decode(const std::string& text, Layout& out) {
        Layout next;
        const char* p = text.c_str();
        for (unsigned i = 0; i < Count; ++i) {
            char* end = nullptr;
            const float x = std::strtof(p, &end);
            if (end == p || *end != ',') return false;
            p = end + 1;
            const float y = std::strtof(p, &end);
            if (end == p || (i + 1 < Count ? *end != ';' : *end != '\0')) return false;
            next.center[i] = {x, y};
            p = i + 1 < Count ? end + 1 : end;
        }
        next.sanitize();
        out = next;
        return true;
    }
};

struct Settings {
    float opacity = .58f, size = 1.0f, sensitivity = 1.0f, deadzone = .15f;
    bool shown = true, auto_hide = true, force_show = false;
    Layout layout = Layout::defaults(false);
    void sanitize() {
        auto number = [](float v, float fallback, float lo, float hi) {
            return std::isfinite(v) ? std::clamp(v, lo, hi) : fallback;
        };
        opacity = number(opacity, .58f, .15f, .9f);
        size = number(size, 1, .7f, 1.5f);
        sensitivity = number(sensitivity, 1, .5f, 2.0f);
        deadzone = number(deadzone, .15f, 0, .45f);
        layout.sanitize();
    }
    bool controls_visible(bool connected) const { return shown && (!auto_hide || !connected || force_show); }
};

struct Geometry {
    Bounds safe{};
    float unit = 1, scale = 1;
    std::array<Point, Count> center{};
    std::array<float, Count> radius{};
    Point at(const Layout& l, unsigned i) const {
        return {safe.x + l.center[i].x * safe.width, safe.y + l.center[i].y * safe.height};
    }
};

inline Geometry geometry(Bounds bounds, Bounds insets, const Layout& l, float size) {
    Geometry g;
    g.safe = {bounds.x + insets.x, bounds.y + insets.y,
              std::max(1.f, bounds.width - insets.x - insets.width),
              std::max(1.f, bounds.height - insets.y - insets.height)};
    g.unit = std::min(g.safe.width, g.safe.height);
    g.scale = std::isfinite(size) ? std::clamp(size, .7f, 1.5f) : 1.f;
    for (unsigned i = 0; i < Count; ++i) {
        g.center[i] = g.at(l, i);
        float factor = .052f;
        if (i == LeftStick || i == RightStick) factor = .105f;
        else if (i >= DUp && i <= DRight) factor = .038f;
        else if (i == Plus || i == Minus) factor = .034f;
        g.radius[i] = g.unit * factor * g.scale;
    }
    return g;
}

inline uint32_t button_bit(Control c) {
    switch (c) {
        case A: return 0x8000; case B: return 0x4000; case X: return 0x2000; case Y: return 0x1000;
        case DUp: return 0x0200; case DDown: return 0x0100; case DLeft: return 0x0800; case DRight: return 0x0400;
        case L: return 0x0020; case R: return 0x0010; case ZL: return 0x0080; case ZR: return 0x0040;
        case Plus: return 0x0008; case Minus: return 0x0004; default: return 0;
    }
}

struct State { uint32_t buttons = 0; float lx = 0, ly = 0, rx = 0, ry = 0; };

inline int hit_control(Point p, const Geometry& g) {
    for (unsigned i = 0; i < Count; ++i) {
        const float dx = p.x - g.center[i].x, dy = p.y - g.center[i].y;
        const float r = g.radius[i] * (i == LeftStick || i == RightStick ? .78f : 1.0f);
        if (dx*dx + dy*dy <= r*r) return int(i);
    }
    return -1;
}

class Tracker {
    struct Finger { Control control; bool editing; Point offset; Point current; };
    std::map<uint64_t, Finger> fingers_;
    static float clamp_axis(float v) { return std::clamp(v, -1.f, 1.f); }
    static void stick(Point d, float radius, float deadzone, float sensitivity, float& x, float& y) {
        float dx = d.x / radius, dy = -d.y / radius;
        float mag = std::sqrt(dx*dx + dy*dy);
        if (!std::isfinite(mag) || mag <= deadzone) { x = y = 0; return; }
        const float scaled = std::min(1.f, (mag - deadzone) / std::max(.001f, 1.f - deadzone)) * sensitivity / mag;
        x = clamp_axis(dx * scaled); y = clamp_axis(dy * scaled);
    }
public:
    bool begin(uint64_t id, Point p, const Geometry& g, bool editing) {
        if (fingers_.contains(id)) return false;
        const int hit = hit_control(p, g);
        if (hit < 0) return false;
        const Control c = Control(hit);
        if (editing) {
            const Point center = g.center[hit];
            fingers_.emplace(id, Finger{c, true, {center.x-p.x, center.y-p.y}, p});
        } else {
            fingers_.emplace(id, Finger{c, false, {}, p});
        }
        return true;
    }
    void move(uint64_t id, Point p, const Geometry& g, Layout& l) {
        auto it = fingers_.find(id);
        if (it == fingers_.end()) return;
        auto& f = it->second;
        f.current = p;
        if (f.editing) {
            const unsigned n = unsigned(f.control);
            l.center[n] = {(p.x + f.offset.x - g.safe.x) / g.safe.width,
                           (p.y + f.offset.y - g.safe.y) / g.safe.height};
            l.sanitize();
        } else if (f.control != LeftStick && f.control != RightStick) {
            // Digital touches follow the control under the moving finger. Leaving every control
            // releases the previous button immediately; returning to one can press it again.
            const int hit = hit_control(p, g);
            f.control = hit < 0 ? Count : Control(hit);
        }
    }
    void end(uint64_t id) { fingers_.erase(id); }
    void reset() { fingers_.clear(); }
    bool editing_touch(uint64_t id) const {
        auto it = fingers_.find(id); return it != fingers_.end() && it->second.editing;
    }
    int editing_control(uint64_t id) const {
        auto it = fingers_.find(id);
        return it != fingers_.end() && it->second.editing ? int(it->second.control) : -1;
    }
    bool control_active(Control c) const {
        return std::any_of(fingers_.begin(), fingers_.end(), [c](const auto& pair) {
            return !pair.second.editing && pair.second.control == c;
        });
    }
    bool has_fingers() const { return !fingers_.empty(); }
    State state(const Geometry& g, float deadzone, float sensitivity) const {
        State out;
        for (const auto& [id, f] : fingers_) {
            (void)id;
            if (f.editing) continue;
            out.buttons |= button_bit(f.control);
            if (f.control == LeftStick)
                stick({f.current.x-g.center[LeftStick].x, f.current.y-g.center[LeftStick].y}, g.radius[LeftStick], deadzone, sensitivity, out.lx, out.ly);
            if (f.control == RightStick)
                stick({f.current.x-g.center[RightStick].x, f.current.y-g.center[RightStick].y}, g.radius[RightStick], deadzone, sensitivity, out.rx, out.ry);
        }
        return out;
    }
};

inline bool should_show(bool enabled, bool auto_hide, bool force_show, bool connected) {
    return enabled && (!auto_hide || !connected || force_show);
}

} // namespace touch_controller
