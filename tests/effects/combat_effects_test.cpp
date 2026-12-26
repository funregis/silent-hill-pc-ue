// Blood and gunfire effects (src/engine/effects/combat_effects.h): the data file, a hit's sprays and anchor, the
// drop's landing, the muzzle flash's mirrored blades and the one-frame hit spark, on a fake slot table.

#include "engine/effects/combat_effects.h"

#include "engine/effects/effect_view.h"
#include "formats/common/json.h"
#include "framework/sh_test.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <fstream>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace {

namespace fx = sh::effects;

fx::CombatEffectParams load_params() {
    std::ifstream in(std::string(SH_PROJECT_ROOT) + "/gamedata/effects/combat_effects.json", std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    auto r = fx::parse_combat_effect_params(ss.str());
    SH_CHECK(static_cast<bool>(r));
    return r ? r.value() : fx::CombatEffectParams{};
}

class FakeHost final : public fx::CombatEffectHost {
public:
    std::vector<fx::EffectSlot> table = std::vector<fx::EffectSlot>(16);
    std::vector<std::int32_t> splats = std::vector<std::int32_t>(10, -1);
    fx::SlotView v;
    fx::AnchorMotion m;
    struct Emitted {
        sh::draw3d::Polygon polygon;
        std::int32_t bucket;
        bool bind;
    };
    std::vector<Emitted> emitted;
    std::uint32_t seed = 7;
    std::int32_t ground = 0;
    std::int32_t ground_type = 1;
    std::int32_t depth = 800;
    int flashes = 0;
    std::vector<std::array<std::int32_t, 3>> shown;  // kind, age, life
    bool lit = true;
    std::int32_t option = 0;
    std::optional<fx::FlashPlace> place;
    int flash_quads = 0;
    std::vector<std::array<fx::Vec3s, 4>> ground_quads;  // the corners of each quad laid on the ground
    std::vector<std::int32_t> set_backs;
    int behind_x = INT16_MIN;  // what lies left of it is behind the eye

    FakeHost() { v.screen_distance = 512; }

    std::int32_t rand16() override {
        seed = seed * 1103515245u + 12345u;
        return static_cast<std::int32_t>((seed >> 16) & 0x7FFF);
    }
    std::int32_t sin(std::int32_t) override { return 0; }
    std::int32_t cos(std::int32_t) override { return 4096; }
    std::int32_t atan2(std::int32_t, std::int32_t) override { return 0; }
    std::int32_t sqrt(std::int32_t) override { return 0; }
    std::int32_t angle_remap(std::int32_t a) override { return a; }
    std::int32_t length2(std::int32_t, std::int32_t) override { return 0; }
    std::int32_t delta_time() override { return 136; }
    std::int32_t gravity_step() override { return 4096; }
    fx::Vec3 player_position() override { return {}; }
    std::int32_t ground_height(std::int32_t, std::int32_t) override { return ground; }
    void restore_view() override {}
    void play_landing_sound(const fx::Vec3&) override {}
    std::int32_t darkness(std::int32_t, std::int32_t, std::int32_t) override { return 0; }
    const fx::SlotView& view() override { return v; }
    fx::ScreenPoint project(const fx::Vec3s& r) override {
        return {r.x, r.z, r.x < behind_x ? 0 : depth};
    }
    void project_corners(const fx::Vec3s r[4], fx::ScreenPoint out[4]) override { project_quad(r, out); }
    int slot_count() override { return static_cast<int>(table.size()); }
    fx::EffectSlot load(int s) override { return table[static_cast<std::size_t>(s)]; }
    void store(int s, const fx::EffectSlot& e) override { table[static_cast<std::size_t>(s)] = e; }
    int alloc(std::uint8_t kind) override {
        for (std::size_t i = 0; i < table.size(); i++) {
            if (table[i].kind == 0) {
                table[i].kind = kind;
                return static_cast<int>(i);
            }
        }
        return -1;
    }
    void set_effect_flag(std::uint32_t) override {}
    fx::DripSource drip_source(int) override { return {}; }
    fx::SmokeColumnParams smoke_params() override { return {}; }
    void store_smoke_params(const fx::SmokeColumnParams&) override {}
    fx::EmitterParams emitter_params() override { return {}; }
    void store_emitter_params(const fx::EmitterParams&) override {}
    void emit(const sh::draw3d::Polygon&, fx::SlotLayer, std::int32_t) override {}
    void screen_copy() override {}

    std::int32_t blood_option() override { return option; }
    bool fog_lit() override { return lit; }
    fx::FogColors fog_colors(std::uint8_t level, std::int32_t) override { return {{level, level, level}, {9, 9, 9}}; }
    sh::draw3d::Rgb faded_tint(std::uint8_t level) override { return {level, level, level}; }
    std::int32_t fog_keep(std::int32_t) override { return 256; }
    fx::GroundSample surface(std::int32_t, std::int32_t) override { return {ground, ground_type}; }
    fx::Vec3 camera_position() override { return {}; }
    std::array<std::int16_t, 2> camera_forward() override { return {0, 4096}; }
    bool raining() override { return false; }
    bool snowing() override { return false; }
    std::array<std::int32_t, 2> wind() override { return {0, 0}; }
    bool npc_present(int) override { return true; }
    void flash_light() override { flashes++; }
    void flash_shown(int, int flash, const fx::Vec3&, std::int32_t age, std::int32_t life) override {
        shown.push_back({flash, age, life});
    }
    std::optional<fx::FlashPlace> flash_place(int) override { return place; }
    fx::EffectAnchor anchor(int i) override { return fx::effect_anchors()[static_cast<std::size_t>(i)]; }
    void store_anchor(int i, const fx::EffectAnchor& a) override { fx::effect_anchors()[static_cast<std::size_t>(i)] = a; }
    const fx::AnchorMotion& motion() override { return m; }
    int blood_splat_count() override { return static_cast<int>(splats.size()); }
    std::int32_t blood_splat_slot(int i) override { return splats[static_cast<std::size_t>(i)]; }
    void set_blood_splat(int i, std::int32_t slot) override { splats[static_cast<std::size_t>(i)] = slot; }
    sh::math::Transform bone_frame(fx::MuzzleBones) override { return {}; }
    fx::Vec3 transform(const sh::math::Transform&, const fx::Vec3s& p) override { return {p.x, p.y, p.z}; }
    void project_quad(const fx::Vec3s r[4], fx::ScreenPoint out[4]) override {
        for (int i = 0; i < 4; i++) out[i] = project(r[i]);
    }
    void emit_quad(const sh::draw3d::Polygon& p, std::int32_t bucket, bool bind) override {
        emitted.push_back({p, bucket, bind});
    }
    void emit_flash_quad(const sh::draw3d::Polygon& p, std::int32_t bucket) override {
        flash_quads++;
        emit_quad(p, bucket, true);
    }
    void emit_ground_quad(const sh::draw3d::Polygon& p, const fx::Vec3s c[4], std::int32_t bucket,
                          std::int32_t set_back) override {
        ground_quads.push_back({c[0], c[1], c[2], c[3]});
        set_backs.push_back(set_back);
        emit_quad(p, bucket, false);
    }
};

// A puddle of half size 20 units on the ground at (x, z) in the view's units (the fake projects them to the screen).
fx::EffectSlot puddle_at(std::int32_t x, std::int32_t z) {
    fx::EffectSlot s;
    s.kind = fx::combat_kind::kBloodDrop;
    s.flags = 2;
    s.x = x * 16;
    s.z = z * 16;
    s.b = 0xCC0;
    fx::set_byte(s.a, 1, 10);
    fx::set_byte(s.a, 3, 0x80);
    return s;
}

}  // namespace

SH_TEST(combat_effects_data_file) {
    const fx::CombatEffectParams p = load_params();
    SH_CHECK(p.blood_hits.size() == 10 && p.body_pools.size() == 16);
    SH_CHECK(p.flashes.size() == 5 && p.smoke.size() == 3);
    SH_CHECK(p.blood_hits[3].splats_random && p.blood_hits[3].splats_min == 1 && p.blood_hits[3].splats_max == 2);
    SH_CHECK(!p.blood_hits[2].splats_random && p.blood_hits[2].splats_min == 1);
    SH_CHECK(p.body_pools[1].size == 72 && p.body_pools[1].patches.size() == 3);
    SH_CHECK(p.body_pools[1].patches[2].forward_range == 2496 && p.body_pools[1].patches[2].forward_base == -1712);
    const auto kaufmann = p.guns.find("KaufmannGun");
    SH_CHECK(kaufmann != p.guns.end() && kaufmann->second.flash_angles.has_value());
    SH_CHECK(kaufmann->second.bones == fx::MuzzleBones::Second && *kaufmann->second.flash == 3);
    const auto saw = p.guns.find("Chainsaw");
    SH_CHECK(saw != p.guns.end() && !saw->second.flash.has_value() && saw->second.puffs == 3);
    SH_CHECK(p.guns.size() == 7);
    // A bad value is reported with its place.
    SH_CHECK(!fx::parse_combat_effect_params("{\"blood_hits\": 3}"));
}

SH_TEST(combat_effects_hit_takes_an_anchor_and_sprays) {
    const fx::CombatEffectParams p = load_params();
    fx::effect_anchors() = {};
    FakeHost host;
    fx::Bleeder who;
    who.chara = 2;
    who.anchor = {4096, -8192, 12288};
    fx::CombatEffects::spawn_blood(host, p, who, {0, 0, 0}, 2, 0);
    // Strength 2: two sprays following anchor 0, and one drop.
    const fx::EffectAnchor a = fx::effect_anchors()[0];
    SH_CHECK(a.chara == 2 && a.x == 4096 && a.y == -8192 && a.z == 12288);
    int sprays = 0;
    int drops = 0;
    for (const fx::EffectSlot& s : host.table) {
        if (s.kind == fx::combat_kind::kBloodSpray) {
            sprays++;
            SH_CHECK(s.flags == 0 && fx::byte_of(s.a, 1) == 12 && fx::byte_of(s.a, 3) == 32);
        }
        if (s.kind == fx::combat_kind::kBloodDrop) drops++;
    }
    SH_CHECK(sprays == 2 && drops == 1);
    // The drop landed on the ground: the anchor counts the spray and the falling drop.
    SH_CHECK(a.refs == 3);
    // A type whose blood does not follow its body (the Split Head)...
    FakeHost other;
    who.follows_body = false;
    fx::effect_anchors() = {};
    fx::CombatEffects::spawn_blood(other, p, who, {0, 0, 0}, 1, 0);
    SH_CHECK(fx::effect_anchors()[0].refs == 0 && other.table[0].flags == fx::kNoAnchor * 4);
}

SH_TEST(combat_effects_drop_lands_and_releases_its_anchor) {
    fx::effect_anchors() = {};
    fx::effect_anchors()[1].refs = 3;
    FakeHost host;
    fx::EffectSlot& s = host.table[0];
    s.kind = fx::combat_kind::kBloodDrop;
    s.flags = 1 * 4;  // falling, anchor 1
    s.y = -100;
    fx::set_hi16(s.b, 0);  // the ground under it
    fx::set_byte(s.a, 1, 10);
    const fx::EffectSlot falling = s;
    SH_CHECK(fx::CombatEffects::draw_drop(host, 0));
    SH_CHECK(host.table[0].flags == 1 && host.table[0].y == 0 && fx::effect_anchors()[1].refs == 1);
    // A step under the splat clears it.
    host.ground = 2000;
    host.table[1] = falling;
    host.table[1].flags = fx::kNoAnchor * 4;
    fx::CombatEffects::draw_drop(host, 1);
    SH_CHECK(host.table[1].kind == 0);
}

// A stain is drawn as long as any of it is in the picture or about to enter it, whichever corner left it first.
SH_TEST(combat_effects_puddle_stays_while_any_of_it_shows) {
    FakeHost host;
    const auto drawn = [&](std::int32_t x, std::int32_t z) {
        host.emitted.clear();
        host.ground_quads.clear();
        host.table[0] = puddle_at(x, z);
        const bool answer = fx::CombatEffects::draw_drop(host, 0);
        SH_CHECK(answer == !host.emitted.empty());
        SH_CHECK(host.ground_quads.size() == host.emitted.size());
        return answer;
    };
    SH_CHECK(drawn(0, 0));
    for (const int side : {-1, 1}) {
        SH_CHECK(drawn(side * 270, 0) && !drawn(side * 290, 0));
        SH_CHECK(drawn(0, side * 230) && !drawn(0, side * 250));
    }
    // A wider frame shows more to the sides.
    fx::set_screen_box_gain(54);
    SH_CHECK(drawn(325, 0) && !drawn(345, 0));
    fx::set_screen_box_gain(0);
    // Not with a corner behind the eye.
    host.behind_x = 0;
    SH_CHECK(!drawn(10, 0) && drawn(30, 0));
}

// Every cell of a pool is laid on the ground by its own corners and goes only when all of it left the picture.
SH_TEST(combat_effects_pool_cells_lie_on_the_ground) {
    const auto draw = [](FakeHost& host, std::uint8_t kind, std::int32_t x) {
        fx::EffectSlot& s = host.table[0];
        s = {};
        s.kind = kind;
        s.x = x * 16;
        s.b = 20480;  // fully spread
        fx::set_hi16(s.a, 80);
        fx::CombatEffects::draw_pool(host, 0);
    };
    FakeHost host;
    host.lit = false;  // one layer a cell
    draw(host, fx::combat_kind::kBodyPool, 0);
    SH_CHECK(host.emitted.size() == 16 && host.ground_quads.size() == 16);
    if (host.ground_quads.size() != 16) return;
    const auto& first = host.ground_quads.front();
    SH_CHECK(first[0].x == -80 && first[0].z == -80 && first[1].x == -40 && first[2].z == -40);
    SH_CHECK(first[3].x == -40 && first[3].z == -40);
    SH_CHECK(host.set_backs.front() == 12);
    // From -364 to -204 across: the third column, whose left corners are at -284, may still show.
    FakeHost edge;
    edge.lit = false;
    draw(edge, fx::combat_kind::kWoundPool, -284);
    SH_CHECK(edge.ground_quads.size() == 8 && edge.set_backs.front() == 0);
}

SH_TEST(combat_effects_flash_blades_mirror) {
    const fx::CombatEffectParams p = load_params();
    FakeHost host;
    host.depth = 400;
    fx::EffectSlot& s = host.table[0];
    s.kind = fx::combat_kind::kMuzzleFlash;
    s.flags = 0;
    SH_CHECK(fx::CombatEffects::draw_flash(host, p, 0));
    SH_CHECK(host.flashes == 1 && host.emitted.size() == 6);
    // Every drawn frame reports the flash to the modern lighting, with its kind and age.
    SH_CHECK(host.shown.size() == 1 && host.shown[0][0] == 0 && host.shown[0][1] == 0 &&
             host.shown[0][2] == p.flashes[0].life);
    if (host.emitted.size() != 6) return;
    SH_CHECK(host.emitted[0].bind);
    SH_CHECK(host.emitted[0].polygon.v[0].uv.u == 0xE0 && host.emitted[0].polygon.v[1].uv.u == 0xFF);
    host.emitted.clear();
    host.table[1] = s;
    host.table[1].flags = 1;
    fx::CombatEffects::draw_flash(host, p, 1);
    if (host.emitted.empty()) return;
    SH_CHECK(host.emitted[0].polygon.v[0].uv.u == 0xFF && host.emitted[0].polygon.v[1].uv.u == 0xE0);
    // Past its life the flash is gone.
    fx::set_hi16(host.table[1].b, 4000);
    SH_CHECK(!fx::CombatEffects::draw_flash(host, p, 1) && host.table[1].kind == 0);
}

SH_TEST(combat_effects_spark_lives_one_frame) {
    FakeHost host;
    fx::CombatEffects::spawn_spark(host, {1024, 0, 2048}, 3, 64);
    SH_CHECK(host.table[0].kind == fx::combat_kind::kHitSpark && host.table[0].x == 64 && host.table[0].z == 128);
    host.depth = 300;
    SH_CHECK(fx::CombatEffects::draw_spark(host, 0));
    SH_CHECK(host.table[0].kind == 0 && host.emitted.size() == 1);
    if (host.emitted.empty()) return;
    SH_CHECK(!host.emitted[0].bind);
    const sh::draw3d::Polygon& q = host.emitted[0].polygon;
    // Upside down: the first corners are the lower ones.
    SH_CHECK(q.v[0].xy.y > q.v[2].xy.y && q.shade.translucent);
    SH_CHECK(host.emitted[0].bucket == (300 - 0x20) >> 3);
}

// A weapon file's "muzzle" (metres, the model file's axes) in the hand bone's space: the converter's half turn about z
// and 256 units a metre. Every base gun's barrel end lies on the end face the original's flash point marks (the
// middle of the bore and a hair in front, where the original took a corner of the face).
SH_TEST(combat_effects_muzzle_point_of_the_weapon_files) {
    const fx::Vec3s handgun = fx::muzzle_point({-0.0078125f, 0.05859375f, 0.27734375f});
    SH_CHECK(handgun.x == 2 && handgun.y == -15 && handgun.z == 71);
    const fx::Vec3s rounded = fx::muzzle_point({0.0f, -0.0039f, -0.9f});
    SH_CHECK(rounded.x == 0 && rounded.y == 1 && rounded.z == -230);

    const fx::CombatEffectParams p = load_params();
    const struct {
        const char* weapon;
        int flash;
    } guns[] = {{"Handgun", 0}, {"Shotgun", 1}, {"HuntingRifle", 2}};
    for (const auto& g : guns) {
        std::ifstream in(std::string(SH_PROJECT_ROOT) + "/gamedata/weapons/" + g.weapon + ".json", std::ios::binary);
        std::stringstream ss;
        ss << in.rdbuf();
        const auto doc = sh::json::parse(ss.str());
        SH_CHECK(static_cast<bool>(doc));
        if (!doc) continue;
        const sh::json::Value* muzzle = doc.value().find("muzzle");
        const sh::json::Value* at = muzzle != nullptr ? muzzle->find("position") : nullptr;
        SH_CHECK(at != nullptr && at->is_array() && at->array().size() == 3);
        if (at == nullptr || !at->is_array() || at->array().size() != 3) continue;
        std::array<float, 3> m{};
        for (std::size_t i = 0; i < 3; i++) m[i] = static_cast<float>(at->array()[i].number());
        const fx::Vec3s point = fx::muzzle_point(m);
        const fx::Vec3s& flash = p.flashes[static_cast<std::size_t>(g.flash)].muzzle;
        SH_CHECK(std::abs(point.x - flash.x) <= 2 && std::abs(point.y - flash.y) <= 3 && point.z - flash.z == 2);
    }
}

// A flash whose gun names its own muzzle is drawn and lit there, bigger and ordered in front of the gun, while its
// slot keeps the kind's own point (the game's state); without one it is drawn as the kind says.
SH_TEST(combat_effects_flash_at_the_weapon_muzzle) {
    const fx::CombatEffectParams p = load_params();
    FakeHost host;
    host.depth = 400;
    host.table[0].kind = fx::combat_kind::kMuzzleFlash;
    SH_CHECK(fx::CombatEffects::draw_flash(host, p, 0));
    SH_CHECK(host.flash_quads == 0 && host.emitted.size() == 6);
    const std::vector<FakeHost::Emitted> own = host.emitted;
    host.emitted.clear();

    host.place = fx::FlashPlace{fx::Vec3s{10, -20, 90}, 8192};
    host.table[1].kind = fx::combat_kind::kMuzzleFlash;
    SH_CHECK(fx::CombatEffects::draw_flash(host, p, 1));
    const fx::Vec3s& kind = p.flashes[0].muzzle;
    SH_CHECK(host.table[1].x == kind.x << 4 && host.table[1].y == kind.y << 4 && host.table[1].z == kind.z << 4);
    SH_CHECK(host.flash_quads == 6 && host.emitted.size() == 6 && !own.empty());
    if (host.emitted.size() != 6 || own.empty()) return;
    // The fake projects x and z: the blade moves to the weapon's muzzle and spans twice as far.
    const auto centre = [](const sh::draw3d::Polygon& q, bool x) {
        int sum = 0;
        for (int i = 0; i < 4; i++) sum += x ? q.v[i].xy.x : q.v[i].xy.y;
        return sum / 4;
    };
    const auto span = [](const sh::draw3d::Polygon& q) {
        int lo = q.v[0].xy.y, hi = q.v[0].xy.y;
        for (int i = 1; i < 4; i++) lo = std::min<int>(lo, q.v[i].xy.y), hi = std::max<int>(hi, q.v[i].xy.y);
        return hi - lo;
    };
    const sh::draw3d::Polygon& a = own[0].polygon;
    const sh::draw3d::Polygon& b = host.emitted[0].polygon;
    SH_CHECK(std::abs(centre(b, true) - centre(a, true) - (10 - kind.x)) <= 2);
    SH_CHECK(std::abs(span(b) - 2 * span(a)) <= 2 && span(a) > 0);
    SH_CHECK(host.emitted[0].bucket < own[0].bucket);
    SH_CHECK(host.shown.size() == 2);
}
