#include "../src/platform/touch_controller_model.h"
#include <cassert>
#include <cmath>
#include <cstdio>

using namespace touch_controller;

int main() {
    const std::array<std::pair<Control, uint32_t>, 14> buttonMap = {{
        {A, 0x8000}, {B, 0x4000}, {X, 0x2000}, {Y, 0x1000},
        {DUp, 0x0200}, {DDown, 0x0100}, {DLeft, 0x0800}, {DRight, 0x0400},
        {L, 0x0020}, {R, 0x0010}, {ZL, 0x0080}, {ZR, 0x0040},
        {Plus, 0x0008}, {Minus, 0x0004},
    }};
    for (const auto& [control, expected] : buttonMap) assert(button_bit(control) == expected);

    Layout phone = Layout::defaults(false), tablet = Layout::defaults(true);
    assert(phone.encode() != tablet.encode());
    assert(phone.center[A].x > phone.center[B].x && phone.center[B].y > phone.center[A].y);
    assert(phone.center[X].y < phone.center[A].y && phone.center[Y].x < phone.center[A].x);
    Layout restored;
    assert(Layout::decode(phone.encode(), restored));
    for (unsigned i = 0; i < Count; ++i) {
        assert(std::abs(restored.center[i].x-phone.center[i].x) < .00002f);
        assert(std::abs(restored.center[i].y-phone.center[i].y) < .00002f);
    }
    assert(!Layout::decode("bad", restored));

    Geometry g = geometry({0,0,852,393}, {48,0,48,0}, phone, 1.0f);
    assert(g.safe.x == 48 && g.safe.width == 756 && g.safe.height == 393);
    for (unsigned i = 0; i < Count; ++i) {
        assert(g.center[i].x >= g.safe.x && g.center[i].x <= g.safe.x+g.safe.width);
        assert(g.center[i].y >= g.safe.y && g.center[i].y <= g.safe.y+g.safe.height);
    }
    const Geometry tabletGeometry = geometry({0,0,1194,834}, {0,24,0,20}, tablet, 1.2f);
    assert(tabletGeometry.unit == 790);

    Tracker t;
    const Point a = g.center[A], b = g.center[B], ls = g.center[LeftStick];
    assert(t.begin(1,a,g,false));
    assert(t.begin(2,b,g,false));
    assert(t.begin(3,ls,g,false));
    t.move(3,{ls.x+g.radius[LeftStick],ls.y},g,phone);
    State s = t.state(g,.15f,1.0f);
    assert((s.buttons & (button_bit(A)|button_bit(B))) == (button_bit(A)|button_bit(B)));
    assert(std::abs(s.lx-1.0f)<.0001f && std::abs(s.ly)<.0001f);
    t.end(1); // one release must not release another finger's button
    s=t.state(g,.15f,1.0f);
    assert(!(s.buttons & button_bit(A)) && (s.buttons & button_bit(B)));
    t.end(2); t.end(3);
    s=t.state(g,.15f,1.0f);
    assert(!s.buttons && s.lx==0 && s.ly==0); // end/cancel recenters immediately

    assert(t.begin(7,a,g,false));
    t.move(7,b,g,phone);
    s=t.state(g,.15f,1.0f);
    assert(!(s.buttons & button_bit(A)) && (s.buttons & button_bit(B))); // slide switches controls
    t.move(7,{g.safe.x+g.safe.width*.5f,g.safe.y+g.safe.height*.5f},g,phone);
    assert(t.state(g,.15f,1.0f).buttons==0); // leaving controls releases the held button
    t.end(7);

    assert(t.begin(4,ls,g,false));
    t.move(4,{ls.x+g.radius[LeftStick]*.1f,ls.y},g,phone);
    assert(t.state(g,.15f,1.0f).lx==0); // dead zone
    t.move(4,{ls.x+g.radius[LeftStick]*.6f,ls.y},g,phone);
    assert(t.state(g,.15f,1.0f).lx>0 && t.state(g,.15f,1.0f).lx<1);
    t.reset();

    assert(t.begin(5,a,g,true));
    t.move(5,{a.x+30,a.y-20},g,phone);
    assert(t.state(g,.15f,1.0f).buttons==0); // editing never injects gameplay
    t.end(5);
    assert(std::abs(phone.center[A].x-(a.x+30-g.safe.x)/g.safe.width)<.0001f);
    assert(should_show(true,true,true,true));
    assert(!should_show(true,true,false,true));
    assert(should_show(true,true,false,false));
    assert(!should_show(false,false,true,false));

    // Automatic physical-controller takeover hides the overlay and releases any held touch state;
    // unplugging makes touch available again without changing the saved preference.
    Settings settings;
    Tracker takeover;
    assert(takeover.begin(6, a, g, false));
    const bool connected = true;
    if (connected && settings.auto_hide && !settings.force_show) takeover.reset();
    assert(!settings.controls_visible(connected) && takeover.state(g,.15f,1.0f).buttons == 0);
    assert(settings.controls_visible(false));

    std::puts("touch controller model: geometry, mapping, multi-touch, dead zone, cancellation, edit mode, visibility and persistence passed");
}
