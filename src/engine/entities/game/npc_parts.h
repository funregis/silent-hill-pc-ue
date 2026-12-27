// SPDX-License-Identifier: GPL-3.0-or-later
// The model parts each NPC slot shows (one of a nurse's three heads). A type's characters share one skeleton, whose
// parts the behaviour chooses on its own tick; a character drawn on an update without that tick, and a body that has
// no behaviour any more, would show the choice of whichever of its kind ran last. So the choice is kept per slot.

#pragma once

#include <optional>

#include "engine/chara/runtime/part_variants_host.h"

namespace sh::entities::game::npc_parts {

// The behaviour of `slot` just ran: the parts shown now are its own.
void note(int slot);
// The parts of a character that never runs one (a body put back).
void set(int slot, std::optional<sh::chara::HiddenParts> hidden);
// Before `slot` is drawn: its own parts back on the shared skeleton. Nothing when they are not known.
void show(int slot);
std::optional<sh::chara::HiddenParts> of(int slot);

}  // namespace sh::entities::game::npc_parts
