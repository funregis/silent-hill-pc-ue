// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 Vladislav Tislenko (keklick1337)

// smart_enemies (GAMEPLAY CHANGE, on by default): the monsters of a map hunt as a pack. One that sees or hears Harry
// keeps knowing where he is for a while after losing him, and calls the others within earshot to him.
#pragma once

#include <array>
#include <cstdint>

namespace sh::combat {

class EnemyPack {
public:
    static constexpr int kSlots = 128;                     // above the last character slot
    static constexpr std::int32_t kCallRange = 12 * 4096;  // metres in Q12
    // A slot that was silent this long and speaks again this far off holds another monster.
    static constexpr std::int32_t kSilentFrames = 60;
    static constexpr std::int32_t kNewcomerRange = 8 * 4096;

    // Whether the monster in `slot` at (x, z) knows where Harry is on tick `now`, given what its own senses
    // say (`sensed`). A monster that sensed him stays aware for `memory` ticks of the 60 Hz frame counter; one within
    // kCallRange of an aware monster becomes aware too, though not for longer than that one.
    bool aware(int slot, bool sensed, std::int32_t now, std::int32_t x, std::int32_t z, std::int32_t memory);

private:
    struct Member {
        bool known = false;
        std::int32_t until = 0;  // aware through this frame
        std::int32_t asked = 0;
        std::int32_t x = 0, z = 0;
    };
    std::array<Member, kSlots> members_{};
};

}  // namespace sh::combat
