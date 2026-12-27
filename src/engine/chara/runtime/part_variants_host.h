// SPDX-License-Identifier: GPL-3.0-or-later
// The parts of a character's skeleton that are hidden now (part_variants_host.cpp). Every character of a type is
// drawn from the one skeleton of that type, so whoever draws one outside its behaviour's tick, where the choice is
// made, brings that character's own parts back first.

#pragma once

#include <cstdint>
#include <optional>

namespace sh::chara {

// Bit p: part p of the skeleton is hidden.
using HiddenParts = std::uint64_t;

// The parts of `chara` hidden now; none for a character without a part_variants.json or whose model is not in.
std::optional<HiddenParts> hidden_parts(int chara);
// Hides exactly `hidden` and shows every other part. Nothing for a character without a part_variants.json.
void set_hidden_parts(int chara, HiddenParts hidden);
// What the table's "default" variants hide: for a character whose own choice is not known (a body of an older save).
std::optional<HiddenParts> default_hidden_parts(int chara);

}  // namespace sh::chara
