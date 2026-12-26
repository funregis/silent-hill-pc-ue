// The engine's world-space effect list (render/draw3d): the command ring's ids.

#include "framework/sh_test.h"
#include "render/draw3d/draw3d.h"

#include <variant>

namespace {

namespace d3 = sh::draw3d;

d3::Polygon tagged(std::int16_t x) {
    d3::Polygon p;
    p.v[0].xy = {x, 0};
    return p;
}

}  // namespace

SH_TEST(draw3d_ring_finds_recent_commands) {
    d3::CommandRing ring(4);
    const d3::CommandId a = ring.record(tagged(1));
    const d3::CommandId b = ring.record(tagged(2));
    SH_CHECK(a != 0 && b != 0 && a != b);
    SH_CHECK(ring.find(a) != nullptr && std::get<d3::Polygon>(*ring.find(a)).v[0].xy.x == 1);
    SH_CHECK(ring.find(b) != nullptr && std::get<d3::Polygon>(*ring.find(b)).v[0].xy.x == 2);
    SH_CHECK(ring.find(0) == nullptr);
    SH_CHECK(ring.find(b + 1) == nullptr);
    SH_CHECK(ring.find(d3::kIdMask + 1) == nullptr);
    SH_CHECK(ring.recorded() == 2);
}

SH_TEST(draw3d_ring_overwrites_oldest) {
    d3::CommandRing ring(2);
    const d3::CommandId first = ring.record(tagged(0));
    for (int i = 1; i < 4; i++) ring.record(tagged(static_cast<std::int16_t>(i)));
    SH_CHECK(ring.find(first) != nullptr);
    const d3::CommandId fifth = ring.record(tagged(4));
    SH_CHECK(ring.find(first) == nullptr);
    SH_CHECK(ring.find(fifth) != nullptr && std::get<d3::Polygon>(*ring.find(fifth)).v[0].xy.x == 4);
}

SH_TEST(draw3d_ring_ids_skip_zero_on_wrap) {
    d3::CommandRing ring(1);
    const d3::Polygon p = tagged(0);
    d3::CommandId last = 0;
    bool zero = false;
    for (std::uint32_t i = 0; i < d3::kIdMask + 1; i++) {
        last = ring.record(p);
        zero = zero || last == 0;
    }
    // Ids 1..kIdMask, then 1 again.
    SH_CHECK(!zero);
    SH_CHECK(last == 1);
}

namespace {

// A square mark on the ground, 100 below the eye and 400 to 500 in front of it, drawn 20 nearer than it lies.
d3::Polygon ground_mark() {
    d3::Polygon p;
    p.on_ground = true;
    p.depth = d3::Depth{};
    for (std::size_t k = 0; k < 4; k++) {
        const float x = (k & 1) != 0 ? 50.f : -50.f, y = 100.f, z = k < 2 ? 500.f : 400.f;
        p.v[k].view = d3::ViewPosition{x, y, z, true, 0.f, 0.f, 0.f, 200.f};
        p.v[k].precise = d3::Precise{x * 200.f / z, y * 200.f / z, z - 20.f};
        p.depth->sz[k] = static_cast<std::uint32_t>(z) - 20;
    }
    return p;
}

bool close_to(float a, float b) { return a - b < 1e-3f && b - a < 1e-3f; }

}  // namespace

// A step of 100 forward and 10 to the right: the mark comes nearer and goes left, and keeps its lead over the ground.
SH_TEST(draw3d_seen_from_moves_a_ground_mark_with_the_floor) {
    d3::Polygon p = ground_mark();
    d3::ViewChange step;
    step.shift = {-10.0, 0.0, -100.0};
    SH_CHECK(d3::seen_from(p, step));
    SH_CHECK(close_to(p.v[0].view->x, -60.f) && close_to(p.v[0].view->z, 400.f));
    SH_CHECK(close_to(p.v[0].precise->x, -30.f) && close_to(p.v[0].precise->y, 50.f));
    SH_CHECK(close_to(p.v[0].precise->w, 380.f) && p.depth->sz[0] == 380);
    SH_CHECK(p.v[0].xy.x == -30 && p.v[0].xy.y == 50);
    SH_CHECK(close_to(p.v[3].view->z, 300.f) && p.depth->sz[3] == 280);
}

SH_TEST(draw3d_seen_from_the_same_camera_changes_nothing) {
    d3::Polygon p = ground_mark();
    const d3::Polygon before = p;
    SH_CHECK(d3::seen_from(p, {}));
    for (std::size_t k = 0; k < 4; k++) {
        SH_CHECK(close_to(p.v[k].precise->x, before.v[k].precise->x));
        SH_CHECK(close_to(p.v[k].precise->y, before.v[k].precise->y));
        SH_CHECK(p.depth->sz[k] == before.depth->sz[k]);
    }
}

// Behind the camera, or without a place in the view: refused, and left as it was.
SH_TEST(draw3d_seen_from_refuses_what_it_cannot_place) {
    d3::Polygon p = ground_mark();
    const d3::Polygon before = p;
    d3::ViewChange past;
    past.shift = {0.0, 0.0, -450.0};
    SH_CHECK(!d3::seen_from(p, past));
    SH_CHECK(p == before);
    p.v[2].view.reset();
    SH_CHECK(!d3::seen_from(p, {}));
}
