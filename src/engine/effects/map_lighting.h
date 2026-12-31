// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// The map light machine: the session's environment mix
// (sh::game::Session::system.environment) blends two pairs of environment presets (flashlight off and on) towards a
// target pair, by a watched value or at once, and the flashlight fades between the two halves; every frame the
// blended state goes to the drawn atmosphere (sh::world::atmosphere()) with the point light on Harry's light rig.
// The presets are gamedata/config/map_info.json "environments", the pairs per light mode and the rigs
// gamedata/effects/map_lighting.json. Implemented in src/engine/effects/game/map_lighting.cpp (it drives the screen
// tint and the light state set-up of the drawers).

#include <algorithm>
#include <array>
#include <cstdint>

#include "engine/game_state/session.h"

namespace sh::effects {

// The width of the value a transition watches.
enum class WatchedValue : std::int32_t { None = 0, S8 = 1, U8 = 2, S16 = 3, U16 = 4, S32 = 5 };

class MapLighting {
public:
    explicit MapLighting(game::EnvironmentMix& mix) : mix_(mix) {}

    // The start pair of the map type and light mode now running.
    void assign_for_map();
    // Target presets `to_off`/`to_on`, reached as `value` (of width `type`) goes from `from` to `to`; at once with
    // WatchedValue::None (on the next update).
    void transition(std::int32_t to_off, std::int32_t to_on, WatchedValue type, const void* value, std::int32_t from,
                    std::int32_t to);
    // transition(..., None) followed by an update.
    void set_now(std::int32_t to_off, std::int32_t to_on);
    // One frame: the flashlight fade, the transition, the blend, the flash, the drawn atmosphere and the hand flame.
    void update();

    void set_flashlight(bool on);
    void toggle_flashlight();
    bool flashlight_on() const { return mix_.flashlight_on != 0; }
    // A flash of light on the next update (gunfire).
    void flash() { mix_.flash_effect = 1; }

    // Harry's light rigs.
    void use_flashlight_rig();
    void use_load_screen_rig();

    // The snow and rain colours of the half the flashlight selects.
    game::Rgbx snow_color() const;
    game::Rgbx rain_color() const;

private:
    std::uint32_t watched_value() const;
    void apply_to_atmosphere(const game::EnvironmentState& state);

    game::EnvironmentMix& mix_;
};

// The session's machine.
inline MapLighting map_lighting() { return MapLighting(game::session().system.environment); }

// What the flashlight gives of its full light, Q12 (sh.light.set_power): a script that lets it weaken writes it while it
// plays, and every map starts at full light. The place blends that much less towards its lit half, and the beam fades.
inline std::int32_t& flashlight_power() {
    static std::int32_t power = 4096;
    return power;
}
// The light the flashlight gives now, Q12: its fade as it is switched on or off, times its power.
inline std::int32_t flashlight_output(const game::EnvironmentMix& mix) {
    return mix.flashlight_intensity * std::clamp(flashlight_power(), 0, 4096) / 4096;
}

// What a script makes of the map's air, over its light presets: how far the fog lets one see (Q12, 4096 = as the map
// has it) and the light of the world per channel (Q12). Every map starts with its own air.
struct WorldMood {
    std::int32_t fog_reach = 4096;
    std::array<std::int32_t, 3> light{4096, 4096, 4096};
};
inline WorldMood& world_mood() {
    static WorldMood mood;
    return mood;
}
// How much farther the fog of a dark place lets one see because its street lamps shine (street_lamps.json "night"),
// in shares of the preset's; the picture only, never what the enemies see.
inline float& night_fog_reach() {
    static float reach = 1.0f;
    return reach;
}
// How far those lamps are seen, in metres: the scenery is drawn at least that far; 0 where none shines in the dark.
inline float& night_view() {
    static float metres = 0.0f;
    return metres;
}
// The preset's fog distance and tint in that air.
inline std::int32_t mood_fog_distance(std::int32_t distance) {
    return static_cast<std::int32_t>(std::int64_t{distance} * std::clamp(world_mood().fog_reach, 1024, 16384) / 4096);
}
inline std::array<std::int32_t, 3> mood_tint(std::array<std::int32_t, 3> tint) {
    for (std::size_t c = 0; c < tint.size(); ++c) {
        tint[c] = static_cast<std::int32_t>(std::int64_t{tint[c]} * std::clamp(world_mood().light[c], 0, 8192) / 4096);
    }
    return tint;
}

struct LightRig;
// Where the flashlight sits on the player (effects/map_lighting.json "light_rigs").
const LightRig& flashlight_rig();
// The colour (Q12 per channel) the place gives a flashlight that is on, whether or not the player's is: what a
// flashlight another character holds shines with.
std::array<std::int16_t, 3> flashlight_room_color();
// The place takes a flashlight's beam (the game's dark-room test, asked of the half the flashlight selects when on).
bool flashlight_room_dark();

}  // namespace sh::effects
