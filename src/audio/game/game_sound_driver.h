// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 Vladislav Tislenko (keklick1337)
//
// The running game's sound driver: sh::audio::SoundDriver over the tables of
// gamedata/config/sound_tables.json and the rules of gamedata/config/sound_driver.json, connected to the engine's
// mixer, the disc drive model and the voice-line player.

#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "engine/audio/sound_driver.h"
#include "engine/audio/sound_rules.h"

namespace sh::audio {

SoundDriver& game_sound_driver();

// The model of the console's disc drive the driver reads through; the voice lines time their start by its head.
class DiscDrive;
DiscDrive& game_disc_drive();

// gamedata/config/sound_driver.json, read once; all zero (and an error in the log) when it does not load.
const SoundRules& game_sound_rules();
// Its sound names as the game's sound numbers.
const ResolvedSoundRules& game_sound_rules_resolved();

// The bank slot effect `id` keys: `slot`, or the guest bank of a character spawned off its maps
// (guest_sound_banks.cpp).
int guest_effect_slot(std::uint16_t id, int slot);

// A multiplayer partner's weapon sounds. weapon_bank: the bank this game's weapon slot holds ("PISTOL"; "" none).
// partner_weapon_slot: the slot the sounds of a partner's weapon bank key from: the weapon slot when this game holds
// the same bank, else a guest slot it is loaded into (released with the guests on a map load); -1 when it cannot be
// loaded. While set_weapon_slot_override names a slot (-1: none), the weapon slot's sounds key that slot instead.
std::string weapon_bank();
int partner_weapon_slot(const std::string& bank);
void set_weapon_slot_override(int slot);

// The world fade (engine/audio/world_fade.h, sh.sound.world_fade): everything the world plays moves to `level`
// (0..1) over `seconds`; step sounds (keep_steps) and the sounds of `keep` keep theirs, as do streamed audio and what
// is keyed in menus. reset puts the world back at once: every map load and return to the title calls it.
void world_fade_set(float level, float seconds, bool keep_steps, std::vector<std::uint16_t> keep);
void world_fade_reset();

// A stroke of Harry's heart in the DualSense's own speaker and actuators, as config/pad_audio.json sets it: the game
// has no sound for it, only the motors' heartbeat of the low health.
void pad_heartbeat();

// While the question of an item to take up is asked, its "yes" goes the way of "pickup" in config/pad_audio.json.
void pad_pickup_question(bool open);

}  // namespace sh::audio

extern "C" {
// Loads the sound banks a character spawned by the engine needs on this map (1: all its sounds play).
int Pc_SoundBanks_EnsureFor(int charaId);
// Releases the guest banks: on a map load and on a new ambient bank.
void Pc_SoundBanks_Reset(void);
}
