// SPDX-License-Identifier: GPL-3.0-or-later
//
// The monsters of the running map as the games of a shared session name them. Each game fills its NPC slots in its own
// order (its spawner looks at its own player), so a slot means nothing to another game: a monster of the map's spawn
// table goes by its row, one a script created by EntityWorld::spawn_id.

#pragma once

#include <cstdint>

namespace sh::entities::game {

// The number of the monster in NPC slot `slot` (1..), the same in every game; 0 for an empty slot and for a kept body
// (remains_host.h), which is each game's own.
std::uint32_t shared_monster_id(int slot);

// Puts the monster `id` of a partner's game, which this game does not have, at (x, z) facing `yaw`; its slot, or -1
// when it cannot stand here (killed for good, its model still loading, no slot left).
int bring_shared_monster(std::uint32_t id, int chara, std::int32_t x, std::int32_t z, std::int16_t yaw);

}  // namespace sh::entities::game
