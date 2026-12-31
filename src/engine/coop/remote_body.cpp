// SPDX-License-Identifier: GPL-3.0-or-later
#include "engine/coop/remote_body.h"

#include <algorithm>
#include <cmath>

namespace sh::coop {

namespace {

constexpr double kQ12 = 4096.0;
constexpr double kQ14 = 16384.0;
constexpr std::size_t kKept = 16;

std::int16_t clamp16(double v) {
    return static_cast<std::int16_t>(std::lround(std::clamp(v, -32768.0, 32767.0)));
}

}  // namespace

std::array<std::int16_t, 4> quaternion_of(const std::int16_t m[3][3]) {
    double a[3][3];
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) a[r][c] = m[r][c] / kQ12;
    // A sized root (harry_size) is a rotation times one factor: only the rotation is wanted.
    for (auto& row : a) {
        const double length = std::sqrt(row[0] * row[0] + row[1] * row[1] + row[2] * row[2]);
        if (length > 1e-6 && std::fabs(length - 1.0) > 0.02)
            for (double& v : row) v /= length;
    }
    double x, y, z, w;
    const double trace = a[0][0] + a[1][1] + a[2][2];
    if (trace > 0) {
        const double s = std::sqrt(trace + 1.0) * 2;
        w = 0.25 * s;
        x = (a[2][1] - a[1][2]) / s;
        y = (a[0][2] - a[2][0]) / s;
        z = (a[1][0] - a[0][1]) / s;
    } else if (a[0][0] > a[1][1] && a[0][0] > a[2][2]) {
        const double s = std::sqrt(1.0 + a[0][0] - a[1][1] - a[2][2]) * 2;
        w = (a[2][1] - a[1][2]) / s;
        x = 0.25 * s;
        y = (a[0][1] + a[1][0]) / s;
        z = (a[0][2] + a[2][0]) / s;
    } else if (a[1][1] > a[2][2]) {
        const double s = std::sqrt(1.0 + a[1][1] - a[0][0] - a[2][2]) * 2;
        w = (a[0][2] - a[2][0]) / s;
        x = (a[0][1] + a[1][0]) / s;
        y = 0.25 * s;
        z = (a[1][2] + a[2][1]) / s;
    } else {
        const double s = std::sqrt(1.0 + a[2][2] - a[0][0] - a[1][1]) * 2;
        w = (a[1][0] - a[0][1]) / s;
        x = (a[0][2] + a[2][0]) / s;
        y = (a[1][2] + a[2][1]) / s;
        z = 0.25 * s;
    }
    const double n = std::sqrt(x * x + y * y + z * z + w * w);
    if (n < 1e-9) return {0, 0, 0, 16384};
    // One sign for each rotation, so two states blend the short way round.
    const double sign = w < 0 ? -1.0 : 1.0;
    return {clamp16(sign * x / n * kQ14), clamp16(sign * y / n * kQ14), clamp16(sign * z / n * kQ14),
            clamp16(sign * w / n * kQ14)};
}

void matrix_of(const std::array<std::int16_t, 4>& q, std::int16_t m[3][3]) {
    double x = q[0] / kQ14, y = q[1] / kQ14, z = q[2] / kQ14, w = q[3] / kQ14;
    const double n = std::sqrt(x * x + y * y + z * z + w * w);
    if (n < 1e-9) {
        x = y = z = 0;
        w = 1;
    } else {
        x /= n;
        y /= n;
        z /= n;
        w /= n;
    }
    const double a[3][3] = {
        {1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)},
        {2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)},
        {2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)},
    };
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c) m[r][c] = clamp16(a[r][c] * kQ12);
}

void RemoteBody::push(const BodyState& state) {
    if (!states_.empty() && state.map != states_.back().map) {
        states_.clear();  // another map: nothing to blend from
    }
    states_.push_back(state);
    while (states_.size() > kKept) states_.pop_front();
}

const BodyState* RemoteBody::first_after(std::uint64_t ms) const {
    for (const BodyState& s : states_) {
        if (s.at_ms > ms) return &s;
    }
    return nullptr;
}

bool RemoteBody::sample(std::uint64_t now_ms, int delay_ms, BodyState& out) const {
    if (states_.empty()) return false;
    const std::uint64_t at = now_ms > static_cast<std::uint64_t>(delay_ms) ? now_ms - delay_ms : 0;
    if (states_.size() == 1 || at >= states_.back().at_ms) {
        out = states_.back();
        return true;
    }
    if (at <= states_.front().at_ms) {
        out = states_.front();
        return true;
    }
    std::size_t i = 1;
    while (i < states_.size() && states_[i].at_ms < at) ++i;
    const BodyState& a = states_[i - 1];
    const BodyState& b = states_[i];
    const double span = static_cast<double>(b.at_ms - a.at_ms);
    const double t = span > 0 ? static_cast<double>(at - a.at_ms) / span : 1.0;
    out = b;
    out.x = static_cast<std::int32_t>(std::lround(a.x + (b.x - a.x) * t));
    out.y = static_cast<std::int32_t>(std::lround(a.y + (b.y - a.y) * t));
    out.z = static_cast<std::int32_t>(std::lround(a.z + (b.z - a.z) * t));
    const int dyaw = static_cast<std::int16_t>(static_cast<std::int16_t>((b.yaw - a.yaw) << 4) >> 4);
    out.yaw = static_cast<std::int16_t>((a.yaw + static_cast<int>(std::lround(dyaw * t))) & 0xFFF);
    const int bones = std::min(a.bone_count, b.bone_count);
    for (int k = 0; k < bones; ++k) {
        const BoneState& ba = a.bones[static_cast<std::size_t>(k)];
        const BoneState& bb = b.bones[static_cast<std::size_t>(k)];
        BoneState& o = out.bones[static_cast<std::size_t>(k)];
        double dot = 0;
        for (int c = 0; c < 4; ++c) dot += static_cast<double>(ba.rotation[c]) * bb.rotation[c];
        const double flip = dot < 0 ? -1.0 : 1.0;
        // A normalised linear blend: close enough to a slerp between states a few ticks apart.
        double q[4];
        double n = 0;
        for (int c = 0; c < 4; ++c) {
            q[c] = ba.rotation[c] + (flip * bb.rotation[c] - ba.rotation[c]) * t;
            n += q[c] * q[c];
        }
        n = std::sqrt(n);
        for (int c = 0; c < 4; ++c) o.rotation[c] = n > 0 ? clamp16(q[c] / n * kQ14) : ba.rotation[c];
        for (int c = 0; c < 3; ++c) o.offset[c] = clamp16(ba.offset[c] + (bb.offset[c] - ba.offset[c]) * t);
    }
    return true;
}

}  // namespace sh::coop
