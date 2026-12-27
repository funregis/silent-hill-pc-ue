// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 Vladislav Tislenko (keklick1337)
//
// The map's lights.json (engine/effects/map_lights.h) described into the frame (scene::Frame::lights and sun) once
// per frame: flag conditions, the bone a light follows and the effect it waits for are resolved here, so the renderer
// only sees lights in world units. Nothing here reads or changes the simulation's state beyond looking at it.

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "engine/camera/camera_types.h"
#include "engine/camera/view_system.h"
#include "engine/effects/map_lighting.h"
#include "engine/effects/map_lighting_config.h"
#include "engine/effects/map_lights.h"
#include "engine/effects/named_effects_host.h"
#include "engine/effects/street_lamps.h"
#include "engine/game_state/game_state.h"
#include "engine/game_state/session.h"
#include "engine/gameflow/anim_slots.h"
#include "engine/ids/game_numbers.h"
#include "engine/log/sh_log.h"
#include "engine/mods/data_reload.h"
#include "engine/world/carried_lights.h"
#include "engine/world/screen_glow.h"
#include "render/gpu/gpu_types.h"
#include "render/gpu/render_state.h"
#include "render/scene/scene.h"

extern "C" {
// 1 on the frames that drew the world (src/engine/app/loop/main_loop.cpp).
extern int g_worldDrawnThisFrame;
}

namespace {

namespace fx = sh::effects;

// Metres to the world units of the scene (PS1 axes, 256 per metre).
constexpr float kUnitsPerMetre = 256.0f;
// A light in Harry's hand: its shadow rays stop this short of it, or the fingers and the arm around it would hide it
// from everything (the flashlight's shadow rays stop short of its lens the same way).
constexpr float kHeldNearClip = 0.2f * kUnitsPerMetre;

// The shadow map of a held light (lights.json "shadow_map") looks from the flame towards the body of the one who
// holds it, tipped this far below the horizontal: his shadow falls behind him on the ground and up the walls, and
// the wide frustum (the renderer's) still takes both.
constexpr float kHeldShadowTilt = 30.0f * 3.14159265f / 180.0f;

// A fire whose effect drew no particle this frame keeps its last light this many frames: the effects draw on the
// frames of a game update, and the frames presented between two updates show the same fire.
constexpr int kFireHoldFrames = 4;

struct Fire {
    std::vector<fx::FireSample> last;  // the groups of its particles (FireLight::cluster)
    int held = 0;
};

struct FireData {
    std::uint32_t epoch = sh::mods::kNeverRead;
    fx::FireLights lights;
    std::array<Fire, std::size(fx::kFireEffects)> state{};
    std::uint32_t frame = 0;
};

FireData& fires() {
    static FireData d;
    if (sh::mods::data_stale(d.epoch)) {
        std::string source;
        auto r = fx::load_fire_lights(fx::named::gamedata_dir(), fx::named::mods_dir(), &source);
        d.lights = r ? std::move(r.value()) : fx::FireLights{};
        if (!r) SH_ERR("[FX] %s - fires give no light", r.error().c_str());
    }
    return d;
}

// The level of a light that follows an effect. The original redraws a hand flame with a new random brightness every
// frame and skips frames; a light copying that strobes. So the effect only says whether the flame burns (and its
// slow mean brightness), the light fades in and out with it, and the flicker is a smooth noise of its own: a few
// sines of unrelated rates, which a flame's light resembles more than per-frame jumps.
struct FollowedLevel {
    int map = -2;
    std::vector<float> on;      // 0..1, eased presence of the flame
    std::vector<float> mean;    // eased brightness of the drawn flame
    std::vector<float> unseen;  // seconds since the effect was last drawn
};

float ease_followed(std::size_t index, int map, std::optional<float> shown, float flicker, float dt, float time) {
    static FollowedLevel s;
    constexpr float kFadeIn = 0.18f, kFadeOut = 0.30f;  // time constants of the flame's presence, seconds
    constexpr float kMean = 0.40f;                      // time constant of its brightness
    constexpr float kHold = 0.20f;                      // a flame missing for less than this still burns
    if (s.map != map) {
        s = FollowedLevel{};
        s.map = map;
    }
    if (s.on.size() <= index) {
        s.on.resize(index + 1, 0.0f);
        s.mean.resize(index + 1, 1.0f);
        s.unseen.resize(index + 1, kHold);
    }
    const auto ease = [dt](float& v, float target, float tau) { v += (target - v) * (1.0f - std::exp(-dt / tau)); };
    if (shown) {
        s.unseen[index] = 0.0f;
        ease(s.mean[index], *shown, kMean);
    } else {
        s.unseen[index] += dt;
    }
    const bool burning = s.unseen[index] < kHold;
    ease(s.on[index], burning ? 1.0f : 0.0f, burning ? kFadeIn : kFadeOut);
    const float t = time + static_cast<float>(index) * 7.31f;
    const float wave = 0.5f + 0.5f * (0.5f * std::sin(t * 2.0f * 3.14159f * 2.3f) +
                                      0.3f * std::sin(t * 2.0f * 3.14159f * 4.1f + 1.7f) +
                                      0.2f * std::sin(t * 2.0f * 3.14159f * 6.7f + 4.2f));
    const float brightness = 1.0f - flicker + flicker * (0.5f * s.mean[index] + 0.5f * wave);
    return s.on[index] * brightness;
}

// A render-side noise in 0..1 for the flicker of a fire: never the game's random numbers.
float flicker_noise(std::uint32_t frame, std::size_t fire) {
    std::uint32_t h = frame * 2654435761u + static_cast<std::uint32_t>(fire) * 40503u;
    h ^= h >> 15;
    h *= 2246822519u;
    h ^= h >> 13;
    return static_cast<float>(h & 0xFFFFu) / 65535.0f;
}

struct Loaded {
    int map = -2;
    std::uint32_t epoch = sh::mods::kNeverRead;
    fx::MapLights lights;
};

Loaded& loaded() {
    static Loaded l;
    return l;
}

bool flag_set(const char* name) {
    const int f = sh::ids::flag_number(name);
    return f >= 0 && sh::game_state::event_flag(f);
}

// The game's own darkness: the environment preset in force is one that needs a light (the streets at night, the dark
// buildings; the flag the game asks before it lets the flashlight be switched off). No sun and no sky light reach a
// place then, whatever the map's lights.json says: the fog at night is black, and the flashlight's longer view
// would otherwise show sunlit window panes, roofs and the sky's light on the ground.
constexpr std::uint8_t kEnvironmentDark = 1u << 1;

bool place_dark() {
    const bool dark = (sh::game::session().system.environment.current.preset.flags & kEnvironmentDark) != 0;
    static int logged = -1;
    if (logged != static_cast<int>(dark)) {
        logged = static_cast<int>(dark);
        SH_LOG("[FX] the place is %s: the sun and the sky of lights.json are %s", dark ? "dark" : "lit",
               dark ? "off" : "on");
    }
    return dark;
}

bool flags_hold(const std::vector<std::string>& set, const std::vector<std::string>& clear,
                const std::vector<std::vector<std::string>>& any_of) {
    for (const std::string& n : set) {
        if (!flag_set(n.c_str())) return false;
    }
    for (const std::string& n : clear) {
        if (flag_set(n.c_str())) return false;
    }
    for (const std::vector<std::string>& group : any_of) {
        bool one = false;
        for (const std::string& n : group) one = one || (n[0] == '!' ? !flag_set(n.c_str() + 1) : flag_set(n.c_str()));
        if (!one) return false;
    }
    return true;
}

const fx::MapLights& lights_of(int map) {
    Loaded& l = loaded();
    if (l.map == map && !sh::mods::data_stale(l.epoch)) return l.lights;
    l.map = map;
    l.lights = {};
    const char* name = sh::game_state::map_name(map);
    if (name == nullptr) return l.lights;
    std::string source;
    auto r = fx::load_map_lights(fx::named::gamedata_dir(), fx::named::mods_dir(), name, &source);
    if (!r) {
        SH_ERR("[FX] %s - the map has no lights", r.error().c_str());
        return l.lights;
    }
    l.lights = std::move(r.value());
    if (!l.lights.lights.empty() || l.lights.sun)
        SH_LOG("[FX] %zu map lights%s from %s", l.lights.lights.size(), l.lights.sun ? " and a sun" : "",
               source.c_str());
    return l.lights;
}

// The lamps of effects/street_lamps.json that stand in the current map, as the frame takes them (intensity 1).
struct TownLamps {
    std::vector<sh::scene::FrameLight> lights;
    fx::StreetLampNight night;
};
const TownLamps& street_lamps_of(int map) {
    struct Lamps : TownLamps {
        int map = -2;
        std::uint32_t epoch = sh::mods::kNeverRead;
    };
    static Lamps s;
    if (s.map == map && !sh::mods::data_stale(s.epoch)) return s;
    s.map = map;
    s.lights.clear();
    s.night = {};
    const char* name = sh::game_state::map_name(map);
    if (name == nullptr) return s;
    std::string source;
    const auto r = fx::load_street_lamps(fx::named::gamedata_dir(), fx::named::mods_dir(), &source);
    if (!r) {
        SH_ERR("[FX] %s - the street lamps stay dark", r.error().c_str());
        return s;
    }
    s.night = r.value().night;
    for (const fx::StreetLamps& l : r.value().lamps) {
        if (std::find(l.maps.begin(), l.maps.end(), name) == l.maps.end()) continue;
        sh::scene::FrameLight out;
        out.color = {l.color[0] * l.intensity, l.color[1] * l.intensity, l.color[2] * l.intensity};
        out.range = l.range * kUnitsPerMetre;
        out.radius = l.radius * kUnitsPerMetre;
        out.near_clip = l.near_clip * kUnitsPerMetre;
        out.street_lamp = true;
        out.clears_fog = l.clears_fog;
        out.glow = l.glow * kUnitsPerMetre;
        if (l.spot) {
            out.cos_inner = std::cos(l.cone_inner * 3.14159265f / 180.0f);
            out.cos_outer = std::cos(l.cone_outer * 3.14159265f / 180.0f);
        }
        for (const fx::StreetLampPlace& p : l.places) {
            for (std::size_t i = 0; i < 3; ++i) out.position[i] = p.position[i] * kUnitsPerMetre;
            if (l.spot) out.direction = p.direction;
            s.lights.push_back(out);
        }
    }
    if (!s.lights.empty()) SH_LOG("[FX] %zu street lamps from %s", s.lights.size(), source.c_str());
    return s;
}

// The axis of a held light's shadow map: from the flame through the vertical axis of Harry's body, tipped down.
// Straight down when the flame is right above that axis.
std::array<float, 3> held_shadow_axis(const std::array<float, 3>& flame) {
    const sh::entities::Vec3 at = sh::game_state::chara_position(0);
    // Q12 metres to world units.
    const float dx = static_cast<float>(at.x) / 4096.0f * kUnitsPerMetre - flame[0];
    const float dz = static_cast<float>(at.z) / 4096.0f * kUnitsPerMetre - flame[2];
    const float h = std::sqrt(dx * dx + dz * dz);
    if (h < 1.0f) return {0.0f, 1.0f, 0.0f};
    const float c = std::cos(kHeldShadowTilt), s = std::sin(kHeldShadowTilt);
    return {dx / h * c, s, dz / h * c};
}

// A point of a bone (offset in metres in the bone's space) in world units; `axis`, when given, is turned from the
// bone's space into the world's.
std::array<float, 3> on_frame(sh::camera::FrameRecord* frame, const std::array<float, 3>& offset,
                              std::array<float, 3>* axis) {
    const sh::camera::Matrix m = sh::camera::frame_world(frame);
    std::array<float, 3> out{};
    for (int r = 0; r < 3; ++r) {
        float v = static_cast<float>(m.t[r]);
        float a = 0.0f;
        for (int c = 0; c < 3; ++c) {
            v += static_cast<float>(m.m[r][c]) / 4096.0f * offset[static_cast<std::size_t>(c)] * kUnitsPerMetre;
            if (axis) a += static_cast<float>(m.m[r][c]) / 4096.0f * (*axis)[static_cast<std::size_t>(c)];
        }
        out[static_cast<std::size_t>(r)] = v;
        if (axis) (*axis)[static_cast<std::size_t>(r)] = a;
    }
    return out;
}

// A point of a bone of Harry.
std::array<float, 3> on_bone(int bone, const std::array<float, 3>& offset, std::array<float, 3>* axis) {
    auto& bones = sh::game::session().system.characters.player_bones;
    return on_frame(reinterpret_cast<sh::camera::FrameRecord*>(&bones[bone]), offset, axis);
}

// The bones the character in `slot` is posed on and how many they are: the player's own, another character's from
// the animation slot of its type. Null while the slot is empty or its type has no animations in.
sh::camera::FrameRecord* bones_of_slot(int slot, int* count) {
    if (slot == 0) {
        auto& bones = sh::game::session().system.characters.player_bones;
        *count = static_cast<int>(std::size(bones));
        return reinterpret_cast<sh::camera::FrameRecord*>(&bones[0]);
    }
    const int type = sh::game_state::chara_id(slot);
    if (type <= 0) return nullptr;
    const sh::gameflow::AnimSlotTable& table = sh::gameflow::anim_slot_table();
    const int index = table.chara_slot_of(type);
    if (!table.has_slot(index)) return nullptr;
    const sh::gameflow::AnimSlot& held = table.slots[static_cast<std::size_t>(index)];
    if (held.bone_coords == nullptr || held.active_header == nullptr || held.active_chara != type) return nullptr;
    // The animation file's own bone count (its header), as the slot logic reads it.
    *count = static_cast<const std::uint8_t*>(held.active_header)[6];
    return static_cast<sh::camera::FrameRecord*>(held.bone_coords);
}

// A carried light where the frame poses it: world units, and the unit axis of its beam (`spot`).
struct CarriedAt {
    std::array<float, 3> position{};
    std::array<float, 3> axis{};
    bool spot = false;
};

// False while the character or the bone is not there. What the script left out of a flashlight's place is the
// player's flashlight rig: its offset in its bone, its direction turned by the rig's direction bone.
bool place_on_bones(const sh::world::CarriedLight& l, sh::camera::FrameRecord* bones, int count, CarriedAt* at) {
    if (bones == nullptr) return false;
    const fx::LightRig& rig = fx::flashlight_rig();
    const bool rigged = l.flashlight;
    const int bone = rigged && !l.own_bone ? rig.bone : (l.bone >= 0 ? l.bone : fx::harry_bone_index(l.bone_name));
    if (bone < 0 || bone >= count) return false;
    std::array<float, 3> offset = l.position;
    if (rigged && !l.own_position) {
        for (std::size_t i = 0; i < 3; ++i) offset[i] = static_cast<float>(rig.position[i]) / 4096.0f;
    }
    at->axis = l.direction;
    int axis_bone = bone;
    if (rigged && !l.own_direction) {
        const sh::world::LensFlare along = sh::world::lens_flare_get(0, 0, 1, rig.rotation);
        for (std::size_t i = 0; i < 3; ++i) at->axis[i] = static_cast<float>(along.dir[i]) / 4096.0f;
        if (rig.flare_bone >= 0 && rig.flare_bone < count) axis_bone = rig.flare_bone;
    }
    at->spot = at->axis[0] != 0.0f || at->axis[1] != 0.0f || at->axis[2] != 0.0f;
    at->position = on_frame(bones + bone, offset, at->spot && axis_bone == bone ? &at->axis : nullptr);
    if (at->spot && axis_bone != bone) on_frame(bones + axis_bone, {0.0f, 0.0f, 0.0f}, &at->axis);
    if (at->spot) {
        const float len = std::sqrt(at->axis[0] * at->axis[0] + at->axis[1] * at->axis[1] + at->axis[2] * at->axis[2]);
        if (len <= 0.0f) return false;
        for (float& a : at->axis) a /= len;
    }
    return !rigged || at->spot;
}

bool place_carried(const sh::world::CarriedLight& l, CarriedAt* at) {
    int count = 0;
    sh::camera::FrameRecord* bones = bones_of_slot(l.slot, &count);
    return place_on_bones(l, bones, count, at);
}

// The partners' flashlights of this frame (set_partner_flashlights): a flashlight on the player's rig each.
std::vector<const void*> g_partner_lights;
constexpr int kPartnerBones = 18;  // the player's skeleton, as a partner is posed

// The lights the scripts gave characters to carry (sh.light.carry), each at its bone as the frame poses it. A
// flashlight among them is the frame's own beam while the player's is not shown, a beam beside it otherwise; where
// the flashlight is not drawn per pixel (the Classic per-vertex one, a place that is not dark) it is a light like
// the others, with the flashlight's cone and brightness.
void describe_carried_lights(sh::scene::Frame& f) {
    f.beams.clear();
    f.beam_holder = 1;
    const sh::render::Flashlight& player = sh::render::flashlight();
    const bool world = g_worldDrawnThisFrame != 0;
    const bool beams = player.per_pixel != 0 && fx::flashlight_room_dark();
    int holder = 1;  // the flashlights number their holders from 2, in the order of the list, then the partners'
    std::vector<sh::world::CarriedLight> lights = sh::world::carried_lights();
    std::vector<sh::camera::FrameRecord*> posed(lights.size(), nullptr);
    for (const void* bones : g_partner_lights) {
        sh::world::CarriedLight l;
        l.flashlight = true;
        l.flare = true;
        l.owner = "coop";
        l.id = std::to_string(reinterpret_cast<std::uintptr_t>(bones));
        lights.push_back(l);
        posed.push_back(const_cast<sh::camera::FrameRecord*>(static_cast<const sh::camera::FrameRecord*>(bones)));
    }
    for (std::size_t li = 0; li < lights.size(); ++li) {
        const sh::world::CarriedLight& l = lights[li];
        if (l.flashlight) ++holder;
        CarriedAt at;
        if (posed[li] != nullptr ? !place_on_bones(l, posed[li], kPartnerBones, &at) : !place_carried(l, &at)) continue;
        // The flare is a picture of the world: no frame without the world gets one (a menu over the game).
        if (l.flare && at.spot && (l.flashlight || l.intensity > 0.0f) && world) {
            fx::carried_light_flare(std::hash<std::string>{}(l.owner + '\n' + l.id), at.position, at.axis,
                                    l.flashlight);
        }
        if (l.flashlight && beams) {
            if (!world) continue;
            if (fx::carried_beam_shown(at.position, at.axis)) {
                f.beam_holder = holder;
            } else {
                f.beams.push_back({at.position, at.axis, holder});
            }
            continue;
        }
        sh::scene::FrameLight out;
        out.position = at.position;
        if (at.spot) {
            out.direction = at.axis;
            out.shadow_axis = at.axis;
            out.cos_inner = std::cos(l.cone_inner * 3.14159265f / 180.0f);
            out.cos_outer = std::cos(l.cone_outer * 3.14159265f / 180.0f);
        }
        for (std::size_t i = 0; i < 3; ++i) out.color[i] = l.color[i] * l.intensity;
        out.range = l.range * kUnitsPerMetre;
        out.radius = l.radius * kUnitsPerMetre;
        if (l.flashlight) {
            // The Modern beam's cone, colour and reach by the player's settings (split_plan.cpp flashlight_block).
            out.cos_inner = std::max(0.05f, 1.0f - player.size * (1.0f - player.inner_cos));
            out.cos_outer = std::max(0.05f, 1.0f - player.size * (1.0f - sh::gpu::kModernOuterCos));
            out.color = {1.00f * player.intensity, 0.95f * player.intensity, 0.85f * player.intensity};
            out.range = player.range;
        }
        out.near_clip = kHeldNearClip;
        out.casts_shadows = l.casts_shadows;
        out.gi = l.gi;
        out.carried = true;
        f.lights.push_back(out);
    }
}

}  // namespace

namespace sh::effects {

int carried_flashlight_holder(const void* bones) {
    int holder = 1;
    for (const sh::world::CarriedLight& l : sh::world::carried_lights()) {
        if (!l.flashlight) continue;
        ++holder;
        int count = 0;
        if (bones_of_slot(l.slot, &count) == bones) return holder;
    }
    for (const void* partner : g_partner_lights) {
        ++holder;
        if (partner == bones) return holder;
    }
    return 0;
}

void set_partner_flashlights(std::vector<const void*> bones) { g_partner_lights = std::move(bones); }

void describe_map_lights() {
    sh::scene::Frame& f = sh::scene::current_frame();
    f.lights.clear();
    f.lamp_view = 0;
    fx::night_fog_reach() = 1.0f;
    fx::night_view() = 0.0f;
    f.sun = {};
    const int map = sh::game_state::current_map();
    const MapLights& data = lights_of(map);
    const bool extra = sh::render::graphics().extra_lights != 0;
    static std::chrono::steady_clock::time_point last = std::chrono::steady_clock::now();
    const auto now = std::chrono::steady_clock::now();
    const float dt = std::clamp(std::chrono::duration<float>(now - last).count(), 0.0f, 0.1f);
    last = now;
    static float time = 0.0f;
    time = std::fmod(time + dt, 1000.0f);
    for (std::size_t li = 0; li < data.lights.size(); ++li) {
        const MapLight& l = data.lights[li];
        if (l.extra && !extra) continue;
        if (!flags_hold(l.flags_set, l.flags_clear, l.any_of)) continue;
        float level = 1.0f;
        if (!l.while_effect.empty()) {
            level = ease_followed(li, map, effect_brightness(l.while_effect), l.flicker, dt, time);
            if (level < 0.01f) continue;
        }
        sh::scene::FrameLight out;
        std::array<float, 3> axis = l.direction;
        if (l.bone >= 0) {
            out.position = on_bone(l.bone, l.position, l.spot ? &axis : nullptr);
            out.near_clip = kHeldNearClip;
        } else {
            for (std::size_t i = 0; i < 3; ++i) out.position[i] = l.position[i] * kUnitsPerMetre;
        }
        if (l.spot) {
            out.direction = axis;
            out.cos_inner = std::cos(l.cone_inner * 3.14159265f / 180.0f);
            out.cos_outer = std::cos(l.cone_outer * 3.14159265f / 180.0f);
        }
        for (std::size_t i = 0; i < 3; ++i) out.color[i] = l.color[i] * l.intensity * level;
        out.range = l.range * kUnitsPerMetre;
        out.radius = l.radius * kUnitsPerMetre;
        out.casts_shadows = l.casts_shadows;
        out.shadow_map = l.shadow_map;
        if (l.spot)
            out.shadow_axis = axis;
        else if (l.bone >= 0)
            out.shadow_axis = held_shadow_axis(out.position);
        out.gi = l.gi;
        out.extra = l.extra;
        f.lights.push_back(out);
    }
    const sh::render::GraphicsSettings& graphics = sh::render::graphics();
    if (graphics.street_lamps != 0 && graphics.street_lamps_intensity > 0.0f) {
        const TownLamps& town = street_lamps_of(map);
        for (sh::scene::FrameLight lamp : town.lights) {
            for (float& c : lamp.color) c *= graphics.street_lamps_intensity;
            f.lights.push_back(lamp);
        }
        if (!town.lights.empty() && place_dark()) {
            f.lamp_view = town.night.view * kUnitsPerMetre;
            fx::night_fog_reach() = town.night.fog;
            fx::night_view() = town.night.view;
        }
    }
    const bool sun_listed = data.sun && flags_hold(data.sun->flags_set, data.sun->flags_clear, data.sun->any_of);
    if (sun_listed && !place_dark()) {
        const MapSun& s = *data.sun;
        f.sun.on = true;
        f.sun.direction = s.direction;
        for (std::size_t i = 0; i < 3; ++i) {
            f.sun.color[i] = s.color[i] * s.intensity;
            f.sun.sky[i] = s.sky_color[i] * s.sky_intensity;
        }
        f.sun.radius = s.angular_radius * 3.14159265f / 180.0f;
        for (const MapCeiling& c : s.ceilings)
            f.sun.ceilings.push_back({c.rect[0] * kUnitsPerMetre, c.rect[1] * kUnitsPerMetre, c.rect[2] * kUnitsPerMetre,
                                      c.rect[3] * kUnitsPerMetre, c.height * kUnitsPerMetre});
    }
    describe_carried_lights(f);
    for (const auto& [key, l] : effect_lights_shown()) {
        sh::scene::FrameLight out;
        out.position = l.position;
        out.color = l.color;
        out.range = l.range * kUnitsPerMetre;
        out.radius = l.radius * kUnitsPerMetre;
        out.near_clip = l.near_clip * kUnitsPerMetre;
        out.casts_shadows = l.casts_shadows;
        out.gi = l.gi;
        out.extra = true;  // an effect's own light: shown by every renderer, like the hand-placed lamps
        f.lights.push_back(out);
    }
    FireData& fd = fires();
    ++fd.frame;
    for (std::size_t i = 0; i < std::size(fx::kFireEffects); ++i) {
        const fx::FireLight* light = nullptr;
        for (const auto& [name, l] : fd.lights)
            if (name == fx::kFireEffects[i]) light = &l;
        Fire& state = fd.state[i];
        if (light == nullptr) {
            fx::take_fire_particles(fx::kFireEffects[i]);
            state.last.clear();
            continue;
        }
        std::vector<fx::FireSample> groups =
            fx::take_fire_groups(fx::kFireEffects[i], light->cluster * kUnitsPerMetre, light->lights);
        if (!groups.empty()) {
            state.last = groups;
            state.held = 0;
        } else if (!state.last.empty() && ++state.held <= kFireHoldFrames) {
            groups = state.last;
        } else {
            state.last.clear();
            continue;
        }
        for (std::size_t g = 0; g < groups.size(); ++g) {
            const fx::FireSample& s = groups[g];
            const float noise = flicker_noise(fd.frame, i + g * std::size(fx::kFireEffects));
            const float level =
                std::min(s.amount / light->full, 2.0f) * (1.0f - light->flicker * noise) * light->intensity;
            if (level <= 0.0f) continue;
            sh::scene::FrameLight out;
            out.position = {s.position[0], s.position[1] + light->lift * kUnitsPerMetre, s.position[2]};
            for (std::size_t k = 0; k < 3; ++k) out.color[k] = light->color[k] * level;
            out.range = light->range * kUnitsPerMetre;
            out.radius = light->radius * kUnitsPerMetre;
            out.casts_shadows = light->casts_shadows;
            out.gi = light->gi;
            out.extra = true;
            f.lights.push_back(out);
        }
    }
    clear_effects_shown();
}

}  // namespace sh::effects
