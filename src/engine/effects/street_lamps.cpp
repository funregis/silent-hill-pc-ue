// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 Vladislav Tislenko (keklick1337)
//
// gamedata/effects/street_lamps.json (street_lamps.h).

#include "engine/effects/street_lamps.h"

#include <cmath>
#include <stdexcept>
#include <utility>

#include "engine/effects/effects_file.h"
#include "engine/mods/data_merge.h"
#include "formats/common/json.h"

namespace sh::effects {

namespace {

constexpr float kDegrees = 3.14159265f / 180.0f;

float number_of(const json::Value& v, double lo, double hi) {
    if (!v.is_number()) parse::fail(v, "a number is expected");
    const double n = v.number();
    if (!std::isfinite(n) || n < lo || n > hi)
        parse::fail(v, "the number must lie in " + std::to_string(lo) + " .. " + std::to_string(hi));
    return static_cast<float>(n);
}

float number_or(const json::Value& parent, std::string_view key, float fallback, double lo, double hi) {
    const json::Value* v = parent.find(key);
    return v != nullptr ? number_of(*v, lo, hi) : fallback;
}

// [x, y, z] or [x, y, z, heading]: the bulb and, for a lamp on an arm, the way the arm points (degrees, 0 along +z,
// 90 along +x). The cone leans that way by `tilt` degrees, off the pavement and over the road.
StreetLampPlace place_of(const json::Value& v, float tilt) {
    if (!v.is_array() || (v.array().size() != 3 && v.array().size() != 4))
        parse::fail(v, "a place is [x, y, z] or [x, y, z, heading]");
    StreetLampPlace p;
    for (std::size_t i = 0; i < 3; ++i) p.position[i] = number_of(v.array()[i], -100000.0, 100000.0);
    if (v.array().size() == 4) {
        const float heading = number_of(v.array()[3], -360.0, 360.0) * kDegrees;
        const float lean = std::sin(tilt * kDegrees);
        p.direction = {std::sin(heading) * lean, std::cos(tilt * kDegrees), std::cos(heading) * lean};
    }
    return p;
}

StreetLamps lamps_of(const json::Value& v) {
    if (!v.is_object()) parse::fail(v, "a lamp is an object");
    parse::reject_unknown(v, {"name", "description", "maps", "color", "intensity", "range", "radius", "near_clip",
                              "cone", "tilt", "clears_fog", "glow", "places"});
    StreetLamps l;
    const json::Value& name = parse::member(v, "name");
    if (!name.is_string() || name.string().empty()) parse::fail(name, "\"name\" is the lamp model's name");
    l.name = name.string();
    const json::Value& maps = parse::member(v, "maps");
    if (!maps.is_array()) parse::fail(maps, "\"maps\" is a list of map names");
    for (const json::Value& m : maps.array()) {
        if (!m.is_string() || m.string().empty()) parse::fail(m, "a map name is expected");
        l.maps.push_back(m.string());
    }
    if (const json::Value* c = v.find("color")) {
        if (!c->is_array() || c->array().size() != 3) parse::fail(*c, "[r, g, b] is expected");
        for (std::size_t i = 0; i < 3; ++i) l.color[i] = number_of(c->array()[i], 0.0, 1.0);
    }
    l.intensity = number_or(v, "intensity", l.intensity, 0.0, 16.0);
    l.range = number_or(v, "range", l.range, 0.1, 64.0);
    l.radius = number_or(v, "radius", l.radius, 0.0, 2.0);
    l.near_clip = number_or(v, "near_clip", l.near_clip, 0.0, 4.0);
    if (const json::Value* c = v.find("cone")) {
        if (!c->is_array() || c->array().size() != 2) parse::fail(*c, "\"cone\" is [inner, outer] in degrees");
        l.spot = true;
        l.cone_inner = number_of(c->array()[0], 0.0, 89.0);
        l.cone_outer = number_of(c->array()[1], 1.0, 90.0);
        if (l.cone_outer <= l.cone_inner) parse::fail(*c, "the outer cone must be wider than the inner");
    }
    const float tilt = number_or(v, "tilt", 0.0f, 0.0, 80.0);
    l.clears_fog = number_or(v, "clears_fog", l.clears_fog, 0.0, 1.0);
    l.glow = number_or(v, "glow", l.glow, 0.0, 4.0);
    const json::Value& places = parse::member(v, "places");
    if (!places.is_array()) parse::fail(places, "\"places\" is a list of [x, y, z] or [x, y, z, heading]");
    for (const json::Value& p : places.array()) l.places.push_back(place_of(p, tilt));
    return l;
}

}  // namespace

Result<StreetLampSet> parse_street_lamps(std::string_view json_text) try {
    using Out = Result<StreetLampSet>;
    const Result<json::Value> doc = json::parse(json_text);
    if (!doc) return Out::fail(doc.error());
    const json::Value& root = doc.value();
    if (!root.is_object()) throw std::runtime_error("the file must be an object");
    parse::reject_unknown(root, {"format", "version", "description", "night", "lamps"});
    const json::Value& list = parse::member(root, "lamps");
    if (!list.is_array()) parse::fail(list, "\"lamps\" is a list");
    StreetLampSet out;
    if (const json::Value* night = root.find("night")) {
        if (!night->is_object()) parse::fail(*night, "\"night\" is an object");
        parse::reject_unknown(*night, {"view", "fog"});
        out.night.view = number_or(*night, "view", out.night.view, 0.0, 120.0);
        out.night.fog = number_or(*night, "fog", out.night.fog, 0.25, 8.0);
    }
    for (const json::Value& v : list.array()) {
        StreetLamps l = lamps_of(v);
        for (const StreetLamps& other : out.lamps)
            if (other.name == l.name) parse::fail(v, "two lamps are named \"" + l.name + "\"");
        out.lamps.push_back(std::move(l));
    }
    return Out::ok(std::move(out));
} catch (const std::exception& e) {
    return Result<StreetLampSet>::fail(e.what());
}

Result<StreetLampSet> load_street_lamps(const std::filesystem::path& gamedata_dir, const std::filesystem::path& mods_dir,
                                        std::string* source) {
    using Out = Result<StreetLampSet>;
    const std::filesystem::path relative = std::filesystem::path("effects") / "street_lamps.json";
    std::vector<std::string> warnings;
    const Result<mods::MergedFile> read = mods::read_data_file(gamedata_dir, mods_dir, relative, warnings);
    mods::emit_merge_warnings(warnings);
    if (!read) return Out::ok({});
    mods::emit_merge_trace(read.value());
    if (source != nullptr) *source = read.value().source();
    Out parsed = parse_street_lamps(read.value().text);
    if (!parsed) return Out::fail(read.value().source() + ": " + parsed.error());
    return parsed;
}

}  // namespace sh::effects
