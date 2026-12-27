// SPDX-License-Identifier: GPL-3.0-or-later
// The model parts each NPC slot shows -- see npc_parts.h.

#include "engine/entities/game/npc_parts.h"

#include <array>

#include "engine/entities/game/entity_host.h"
#include "engine/gameflow/game/game_link.h"

namespace sh::entities::game::npc_parts {

namespace {

// The character is part of the entry: a slot may get another one without being freed first.
struct Entry {
    int chara = 0;
    std::optional<sh::chara::HiddenParts> hidden;
};

Entry& entry(int slot) {
    static std::array<Entry, kNpcSlotCount> entries;
    return entries[static_cast<std::size_t>(slot)];
}

}  // namespace

void note(int slot) { set(slot, sh::chara::hidden_parts(sh::gameflow::game::npc_chara(slot))); }

void set(int slot, std::optional<sh::chara::HiddenParts> hidden) {
    entry(slot) = {sh::gameflow::game::npc_chara(slot), hidden};
}

void show(int slot) {
    if (const auto hidden = of(slot)) sh::chara::set_hidden_parts(entry(slot).chara, *hidden);
}

std::optional<sh::chara::HiddenParts> of(int slot) {
    const Entry& e = entry(slot);
    return e.chara == sh::gameflow::game::npc_chara(slot) ? e.hidden : std::nullopt;
}

}  // namespace sh::entities::game::npc_parts
