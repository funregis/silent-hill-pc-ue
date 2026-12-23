// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 Vladislav Tislenko (keklick1337)

#include "engine/combat/enemy_pack.h"

namespace sh::combat {

namespace {

bool within(std::int64_t dx, std::int64_t dz, std::int64_t range) { return dx * dx + dz * dz <= range * range; }

}  // namespace

bool EnemyPack::aware(int slot, bool sensed, std::int32_t now, std::int32_t x, std::int32_t z, std::int32_t memory) {
    if (slot < 0 || slot >= kSlots) return sensed;
    Member& self = members_[static_cast<std::size_t>(slot)];
    // The frame count restarts with a screen: memories from before mean nothing then.
    if (self.known && now < self.until - memory) self.known = false;
    if (self.known && now - self.asked > kSilentFrames && !within(self.x - x, self.z - z, kNewcomerRange)) {
        self.known = false;
    }
    self.asked = now;
    self.x = x;
    self.z = z;
    if (sensed) {
        self.known = true;
        self.until = now + memory;
        return true;
    }
    if (self.known && now <= self.until) return true;
    for (int i = 0; i < kSlots; ++i) {
        const Member& other = members_[static_cast<std::size_t>(i)];
        if (i == slot || !other.known || now > other.until || now < other.until - memory) continue;
        if (!within(other.x - x, other.z - z, kCallRange)) continue;
        // The call is passed on, not renewed: a pack forgets Harry once every one of them has lost him.
        self.known = true;
        self.until = other.until;
        return true;
    }
    return false;
}

}  // namespace sh::combat
