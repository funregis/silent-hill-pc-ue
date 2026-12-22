// SPDX-License-Identifier: GPL-3.0-or-later
#include "features/coop/coop_data.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <future>
#include <map>
#include <mutex>
#include <optional>
#include <thread>

#include "engine/ids/game_numbers.h"
#include "engine/log/sh_log.h"
#include "engine/mods/registry.h"
#include "engine/vfs/vfs_c.h"
#include "engine/vfs/vfs_data_json.h"
#include "features/coop/coop_mod_files.h"
#include "formats/common/json.h"
#include "net/crypto/room_key.h"

namespace sh::features::coop {

namespace fs = std::filesystem;
namespace json = sh::json;
using sh::coop::ItemRole;

namespace {

std::optional<sh::coop::Rules>& rules_slot() {
    static std::optional<sh::coop::Rules> r;
    return r;
}

// What the import writes into gamedata/ (the .gitignore of the repository lists the same): never part of the base
// data's fingerprint, since it comes from the player's disc, not from the game's release.
bool imported(const std::string& rel) {
    static const char* const kDirs[] = {"raw/", "convert/", "tables/", "maps/areas/", "save/", "fmv/", "load/",
                                        "texturemods/", "cache/"};
    for (const char* d : kDirs) {
        if (rel.starts_with(d)) return true;
    }
    if (rel == "index.tsv" || rel == "version.cfg") return true;
    if (rel.starts_with("maps/")) {
        static const char* const kFiles[] = {"/map.json",    "/cameras.json", "/collision.json", "/events.json",
                                             "/header.json", "/points.json",  "/spawns.json"};
        for (const char* f : kFiles) {
            if (rel.ends_with(f) && std::count(rel.begin(), rel.end(), '/') == 2) return true;
        }
    }
    return false;
}

sh::coop::Rules load_rules() {
    const std::optional<std::string> text = ShVfs_ReadDataJsonText("config/coop.json");
    if (text) {
        Result<sh::coop::Rules> r = sh::coop::parse_rules(*text);
        if (r) return std::move(r).value();
        SH_LOG_ERROR(GAME, "[COOP] config/coop.json: %s; the built-in rules apply", r.error().c_str());
    } else {
        SH_LOG_ERROR(GAME, "[COOP] config/coop.json is missing; the built-in rules apply");
    }
    sh::coop::Rules fallback;
    fallback.characters = {{"Harry", "Harry", "Harry", true}, {"Cybil", "Cybil", "Cybil", true}};
    return fallback;
}

}  // namespace

const sh::coop::Rules& rules() {
    if (!rules_slot()) rules_slot() = load_rules();
    return *rules_slot();
}

void reload_rules() { rules_slot() = load_rules(); }

const MapData& map_data(const std::string& map) {
    static MapData data;
    if (data.map == map) return data;
    data = MapData{};
    data.map = map;
    const std::string base = "maps/" + map + "/";
    if (const std::optional<std::string> text = ShVfs_ReadDataJsonText((base + "coop.json").c_str())) {
        Result<sh::coop::MapRules> r = sh::coop::parse_map_rules(*text);
        if (r) {
            data.rules = std::move(r).value();
            data.has_rules = true;
        } else {
            SH_LOG_ERROR(GAME, "[COOP] %scoop.json: %s", base.c_str(), r.error().c_str());
        }
    }
    if (const std::optional<std::string> text = ShVfs_ReadDataJsonText((base + "handlers.json").c_str())) {
        const Result<json::Value> doc = json::parse(*text);
        const json::Value* list = doc ? doc.value().find("handlers") : nullptr;
        if (list != nullptr && list->is_array()) {
            for (const json::Value& h : list->array()) {
                const json::Value* index = h.find("index");
                if (index == nullptr || !index->is_integer()) continue;
                Handler out;
                if (const json::Value* n = h.find("name"); n != nullptr && n->is_string()) out.name = n->string();
                if (const json::Value* s = h.find("shape"); s != nullptr && s->is_string()) out.shape = s->string();
                data.handlers[static_cast<int>(index->integer())] = std::move(out);
            }
        }
    }
    if (const std::optional<std::string> text = ShVfs_ReadDataJsonText((base + "world_objects.json").c_str())) {
        const Result<json::Value> doc = json::parse(*text);
        const json::Value* list = doc ? doc.value().find("objects") : nullptr;
        if (list != nullptr && list->is_array()) {
            for (const json::Value& o : list->array()) {
                const json::Value* name = o.find("name");
                const json::Value* clear = o.find("flags_clear");
                if (name == nullptr || !name->is_string() || clear == nullptr || !clear->is_array()) continue;
                if (sh::ids::item_number(name->string().c_str()) < 0) continue;
                const ItemRole role = item_role(name->string());
                if (role != ItemRole::Weapon && role != ItemRole::Tool) continue;
                for (const json::Value& f : clear->array()) {
                    if (f.is_string()) data.own_flags.push_back(f.string());
                }
            }
        }
    }
    return data;
}

ItemRole item_role(const std::string& item) {
    static std::map<std::string, ItemRole> cache;
    std::string name = item;
    if (const auto colon = name.find(':'); colon != std::string::npos && name.compare(0, colon, "silenthill") == 0) {
        name = name.substr(colon + 1);
    }
    if (const auto it = cache.find(name); it != cache.end()) return it->second;
    const sh::coop::Rules& r = rules();
    ItemRole role = r.default_role;
    if (name.find(':') == std::string::npos) {
        if (const std::optional<std::string> text = ShVfs_ReadDataJsonText(("items/" + name + ".json").c_str())) {
            if (const Result<json::Value> doc = json::parse(*text); doc) {
                const json::Value* own = doc.value().find("coop");
                const json::Value* group = doc.value().find("group");
                if (own != nullptr && own->is_string() && sh::coop::role_from_name(own->string())) {
                    role = *sh::coop::role_from_name(own->string());
                } else if (group != nullptr && group->is_string()) {
                    if (const auto g = r.roles_by_group.find(group->string()); g != r.roles_by_group.end()) {
                        role = g->second;
                    }
                }
            }
        }
    }
    cache[name] = role;
    return role;
}

// The base data files of this build, from the source tree when it was configured (CMakeLists.txt).
constexpr const char* kBaseFiles[] = {
#include "coop_base_files.inc"
};

sh::net::Digest base_data_hash() {
    static std::once_flag once;
    static sh::net::Digest digest{};
    std::call_once(once, [] {
        sh::net::room::Sha256 h;
        const char* dir = ShVfs_GameDataDir();
        const fs::path root(dir != nullptr && dir[0] != '\0' ? dir : "gamedata");
        std::vector<char> buf(1 << 16);
        for (const char* rel : kBaseFiles) {
            // An import may also write into maps/ (map.json and the like when the source tree is the data folder).
            if (imported(rel)) continue;
            h.update(std::string_view(rel));
            h.update(std::string_view("\0", 1));
            std::ifstream in(root / rel, std::ios::binary);
            if (!in) h.update(std::string_view("missing"));
            while (in) {
                in.read(buf.data(), static_cast<std::streamsize>(buf.size()));
                const std::streamsize n = in.gcount();
                if (n > 0) h.update(std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(buf.data()),
                                                                 static_cast<std::size_t>(n)));
            }
            h.update(std::string_view("\0", 1));
        }
        digest = h.finish();
    });
    return digest;
}

namespace {

// A mod's folder as it was read: `files` tells whether it is still the same (names, sizes and times of the files).
struct HashedTree {
    sh::net::Digest files{};
    sh::net::Digest hash{};
};

sh::net::Digest files_mark(const fs::path& root) {
    sh::net::room::Sha256 h;
    for (const TreeFile& f : tree_files(root, nullptr, false)) {
        std::error_code ec;
        // libc++ counts file times in 128 bits, which to_string does not take.
        const auto time = static_cast<std::int64_t>(fs::last_write_time(f.file, ec).time_since_epoch().count());
        h.update(f.path + '\0' + std::to_string(f.size) + '\0' + std::to_string(time) + '\0');
    }
    return h.finish();
}

using TreeRead = std::shared_future<HashedTree>;

// By root folder; the game's thread alone uses it.
std::map<fs::path, TreeRead>& tree_reads() {
    static auto* reads = new std::map<fs::path, TreeRead>;  // never destroyed: a read may outlive static destructors
    return *reads;
}

// A thread of its own, not one of the background workers: a large mod would hold up the pictures they decode.
TreeRead start_tree_read(const fs::path& root) {
    std::packaged_task<HashedTree()> read([root] {
        HashedTree t;
        t.files = files_mark(root);
        t.hash = tree_hash(root);
        return t;
    });
    TreeRead result = read.get_future().share();
    std::thread(std::move(read)).detach();
    return result;
}

const TreeRead& tree_read(const fs::path& root) {
    auto it = tree_reads().find(root);
    if (it == tree_reads().end()) it = tree_reads().emplace(root, start_tree_read(root)).first;
    return it->second;
}

sh::net::ModInfo listed(const sh::mods::ResolvedMod& m) {
    sh::net::ModInfo info;
    info.id = m.candidate.manifest.id;
    info.version = m.candidate.manifest.version_text;
    return info;
}

}  // namespace

std::vector<sh::net::ModInfo> listed_mods() {
    std::vector<sh::net::ModInfo> out;
    for (const sh::mods::ResolvedMod* m : sh::mods::registry().active()) out.push_back(listed(*m));
    return out;
}

std::vector<sh::net::ModInfo> active_mods() {
    const auto mods = sh::mods::registry().active();
    for (const sh::mods::ResolvedMod* m : mods) tree_read(m->candidate.root);  // side by side
    std::vector<sh::net::ModInfo> out;
    for (const sh::mods::ResolvedMod* m : mods) {
        const fs::path& root = m->candidate.root;
        HashedTree tree = tree_read(root).get();
        if (tree.files != files_mark(root)) {
            tree_reads().erase(root);
            tree = tree_read(root).get();
        }
        out.push_back(listed(*m));
        out.back().hash = tree.hash;
    }
    return out;
}

std::vector<sh::net::ModInfo> hashed_mods() {
    std::vector<sh::net::ModInfo> out;
    for (const sh::mods::ResolvedMod* m : sh::mods::registry().active()) {
        const TreeRead& read = tree_read(m->candidate.root);
        if (read.wait_for(std::chrono::seconds(0)) != std::future_status::ready) continue;
        out.push_back(listed(*m));
        out.back().hash = read.get().hash;
    }
    return out;
}

}  // namespace sh::features::coop
