#include "render/draw3d/draw3d.h"

#include <algorithm>
#include <cmath>

namespace sh::draw3d {

CommandRing::CommandRing(std::size_t capacity_log2) : slots_(std::size_t{1} << capacity_log2) {}

CommandId CommandRing::record(const Command& command) {
    const CommandId id = next_;
    next_ = (next_ + 1) & kIdMask;
    if (next_ == 0) next_ = 1;
    Slot& slot = slots_[id & (slots_.size() - 1)];
    slot.id = id;
    slot.command = command;
    ++recorded_;
    return id;
}

const Command* CommandRing::find(CommandId id) const {
    if (id == 0 || id > kIdMask) return nullptr;
    const Slot& slot = slots_[id & (slots_.size() - 1)];
    return slot.id == id ? &slot.command : nullptr;
}

CommandRing& frame_commands() {
    static CommandRing ring;
    return ring;
}

bool seen_from(Polygon& polygon, const ViewChange& change) {
    Polygon out = polygon;
    const std::size_t n = polygon.count == 3 ? 3 : 4;
    for (std::size_t k = 0; k < n; ++k) {
        Vertex& v = out.v[k];
        if (!v.view) return false;
        ViewPosition& e = *v.view;
        const double x = e.x, y = e.y, z = e.z;
        const auto& m = change.turn;
        const double z_now = m[6] * x + m[7] * y + m[8] * z + change.shift[2];
        if (!(z_now >= 1.0)) return false;
        e.x = static_cast<float>(m[0] * x + m[1] * y + m[2] * z + change.shift[0]);
        e.y = static_cast<float>(m[3] * x + m[4] * y + m[5] * z + change.shift[1]);
        e.z = static_cast<float>(z_now);
        e.h = static_cast<float>(e.h * change.zoom);
        const float sx = e.ofx + e.x * e.h / e.z;
        const float sy = e.ofy + e.y * e.h / e.z;
        const auto corner = [](float s) { return static_cast<std::int16_t>(std::lround(std::clamp(s, -1024.f, 1023.f))); };
        v.xy.x = corner(sx);
        v.xy.y = corner(sy);
        if (v.precise) *v.precise = Precise{sx, sy, std::max(1.f, static_cast<float>(v.precise->w + (z_now - z)))};
        if (out.depth) {
            const double sz = out.depth->sz[k] + (z_now - z);
            out.depth->sz[k] = static_cast<std::uint32_t>(std::max(1.0, sz));
        }
    }
    polygon = out;
    return true;
}

CommandId submit(const Polygon& polygon, frame::OrderKey key, std::uint32_t depth_max) {
    frame::state().note_item_depth(depth_max);
    const CommandId id = frame_commands().record(polygon);
    frame::submit_keyed(frame::Kind::Draw3D, id, key);
    return id;
}

CommandId submit_projected(Polygon polygon, const std::array<std::uint16_t, 4>& newest, frame::OrderKey key) {
    polygon.depth = projection_depth(newest, polygon.count);
    std::uint32_t mx = 0;
    for (const std::uint16_t z : newest) mx = z > mx ? z : mx;
    return submit(polygon, key, mx);
}

CommandId submit_placed(Polygon polygon, const std::array<std::uint16_t, 4>& newest, frame::OrderKey key) {
    if (!polygon.depth) return submit_projected(polygon, newest, key);
    std::uint32_t mx = 0;
    for (int k = 0; k < polygon.count && k < 4; ++k) {
        const std::uint32_t z = polygon.depth->sz[static_cast<std::size_t>(k)];
        mx = z > mx ? z : mx;
    }
    return submit(polygon, key, mx);
}

}  // namespace sh::draw3d
