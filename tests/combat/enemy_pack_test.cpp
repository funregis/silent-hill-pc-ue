// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 Vladislav Tislenko (keklick1337)

#include "framework/sh_test.h"

#include "engine/combat/enemy_pack.h"

using sh::combat::EnemyPack;

namespace {

constexpr std::int32_t kMetre = 4096;
constexpr std::int32_t kMemory = 600;

}  // namespace

SH_TEST(enemy_pack_remembers_harry_for_a_while) {
    EnemyPack pack;
    SH_CHECK(!pack.aware(1, false, 10, 0, 0, kMemory));
    SH_CHECK(pack.aware(1, true, 10, 0, 0, kMemory));
    SH_CHECK(pack.aware(1, false, 10 + kMemory, 0, 0, kMemory));
    SH_CHECK(!pack.aware(1, false, 11 + kMemory, 0, 0, kMemory));
}

SH_TEST(enemy_pack_calls_the_monsters_within_earshot) {
    EnemyPack pack;
    SH_CHECK(pack.aware(1, true, 100, 0, 0, kMemory));
    SH_CHECK(pack.aware(2, false, 101, 10 * kMetre, 0, kMemory));
    SH_CHECK(!pack.aware(3, false, 101, 30 * kMetre, 0, kMemory));
    // The call ends with the caller's memory, however far it was passed on.
    SH_CHECK(pack.aware(3, false, 102, 20 * kMetre, 0, kMemory));
    SH_CHECK(!pack.aware(3, false, 101 + kMemory, 20 * kMetre, 0, kMemory));
}

SH_TEST(enemy_pack_forgets_on_a_new_screen) {
    EnemyPack pack;
    SH_CHECK(pack.aware(1, true, 5000, 0, 0, kMemory));
    SH_CHECK(!pack.aware(1, false, 20, 0, 0, kMemory));
    SH_CHECK(!pack.aware(2, false, 20, 0, 0, kMemory));
}

SH_TEST(enemy_pack_knows_a_newcomer_in_a_used_slot) {
    EnemyPack pack;
    SH_CHECK(pack.aware(1, true, 100, 0, 0, kMemory));
    SH_CHECK(pack.aware(1, false, 200, 5 * kMetre, 0, kMemory));    // the same one, silent while it struck
    SH_CHECK(!pack.aware(1, false, 300, 40 * kMetre, 0, kMemory));  // freed, and another spawned far away
}
