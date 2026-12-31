// Pictures packed into BC7 blocks (render/scene/bc7_encode.h), read back by the decoder of the mods' DDS files.

#include "framework/sh_test.h"
#include "render/scene/area_cells.h"
#include "render/scene/bc7_encode.h"
#include "render/scene/scene.h"

#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#endif
#define BCDEC_STATIC
#define BCDEC_IMPLEMENTATION
#include "bcdec/include/bcdec.h"
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <utility>
#include <vector>

namespace {

namespace sc = sh::scene;

std::vector<std::uint8_t> unpacked(const std::vector<std::uint8_t>& blocks, int width, int height) {
    std::vector<std::uint8_t> out(static_cast<std::size_t>(width) * height * 4);
    for (int y = 0; y < height; y += 4)
        for (int x = 0; x < width; x += 4)
            bcdec_bc7(&blocks[(static_cast<std::size_t>(y / 4) * (width / 4) + x / 4) * 16],
                      &out[(static_cast<std::size_t>(y) * width + x) * 4], width * 4);
    return out;
}

int worst(const std::vector<std::uint8_t>& a, const std::vector<std::uint8_t>& b, int channel) {
    int most = 0;
    for (std::size_t i = static_cast<std::size_t>(channel); i < a.size(); i += 4) most = std::max(most, std::abs(a[i] - b[i]));
    return most;
}

}  // namespace

SH_TEST(bc7_gradient_and_flat_pictures_stay_close) {
    constexpr int side = 32;
    for (const int alpha : {0, 128, 255}) {
        std::vector<std::uint8_t> px;
        for (int y = 0; y < side; ++y)
            for (int x = 0; x < side; ++x)
                for (const int v : {x * 8, x * 4 + 60, 255 - x * 7, alpha}) px.push_back(static_cast<std::uint8_t>(v));
        const auto blocks = sc::encode_bc7(px, side, side);
        SH_CHECK(blocks.size() == sc::bc7_size(side, side) && blocks.size() * 4 == px.size());
        const auto back = unpacked(blocks, side, side);
        for (int c = 0; c < 3; ++c) SH_CHECK(worst(px, back, c) <= 3);
        SH_CHECK(worst(px, back, 3) == 0);
    }
    for (const int v : {0, 1, 77, 254, 255}) {
        std::vector<std::uint8_t> px(16 * 4, static_cast<std::uint8_t>(v));
        for (std::size_t i = 3; i < px.size(); i += 4) px[i] = 255;
        SH_CHECK(worst(px, unpacked(sc::encode_bc7(px, 4, 4), 4, 4), 0) <= 1);
    }
}

// The scene tells three kinds of texel by their alpha: none under 0.25, half-transparent under 0.75, solid above.
SH_TEST(bc7_cut_out_edges_keep_their_alpha_kinds) {
    const auto kind = [](int a) { return a < 64 ? 0 : (a < 192 ? 1 : 2); };
    unsigned seed = 7;
    for (int round = 0; round < 200; ++round) {
        std::vector<std::uint8_t> px;
        for (int i = 0; i < 16; ++i) {
            seed = seed * 1103515245u + 12345u;
            constexpr int kAlphas[3] = {0, 128, 255};
            const int a = kAlphas[(seed >> 16) % (round % 2 == 0 ? 3u : 2u)];
            // The colour under a hole is the marker of a wrong fit: it must not pull the others.
            const std::uint8_t c = a == 0 ? 255 : 40;
            px.insert(px.end(), {c, c, c, static_cast<std::uint8_t>(a)});
        }
        const auto back = unpacked(sc::encode_bc7(px, 4, 4), 4, 4);
        for (std::size_t i = 0; i < px.size(); i += 4) {
            SH_CHECK(kind(px[i + 3]) == kind(back[i + 3]));
            if (px[i + 3] != 0) SH_CHECK(std::abs(px[i] - back[i]) <= 1);
        }
    }
}

SH_TEST(bc7_odd_sides_and_short_pictures) {
    SH_CHECK(sc::bc7_size(5, 1) == 32 && sc::bc7_size(1, 1) == 16);
    SH_CHECK(sc::encode_bc7(std::vector<std::uint8_t>(5 * 3 * 4, 200), 5, 3).size() == 32);
    SH_CHECK(sc::encode_bc7(std::vector<std::uint8_t>(8), 4, 4).empty());
}

SH_TEST(bc7_decode_gives_the_picture_back) {
    for (const auto& [w, h] : {std::pair{32, 16}, std::pair{5, 3}, std::pair{1, 1}}) {
        std::vector<std::uint8_t> px;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                for (const int v : {x * 8, x * 4 + 60, 255 - x * 7, 255}) px.push_back(static_cast<std::uint8_t>(v));
        const auto back = sc::decode_bc7(sc::encode_bc7(px, w, h), w, h);
        SH_CHECK(back.size() == px.size());
        if (back.size() != px.size()) continue;
        for (int c = 0; c < 4; ++c) SH_CHECK(worst(px, back, c) <= 3);
    }
    SH_CHECK(sc::decode_bc7(std::vector<std::uint8_t>(15), 4, 4).empty());
    SH_CHECK(sc::decode_bc7({}, 0, 0).empty());
}

// Packed only when it is wanted and the device takes it, and only a picture larger than a page of the disc.
SH_TEST(scene_packs_large_pictures_for_a_device_that_takes_them) {
    const auto picture = [](int side) {
        sc::SceneTexture t;
        t.width = t.height = side;
        t.mipmapped = true;
        t.rgba.assign(static_cast<std::size_t>(side) * side * 4, 255);
        return t;
    };
    sc::set_texture_blocks(true);
    sc::SceneTexture t = picture(512);
    sc::prepare_levels(t);
    SH_CHECK(t.blocks.empty() && t.levels.size() == 9);
    sc::allow_texture_blocks(true);
    t = picture(512);
    sc::prepare_levels(t);
    SH_CHECK(t.levels.empty() && t.blocks.size() == 10);
    SH_CHECK(t.blocks[0].size() == 512 * 512 && t.blocks[1].size() == 256 * 256 && t.blocks[9].size() == 16);
    t = picture(256);
    sc::prepare_levels(t);
    SH_CHECK(t.blocks.empty() && t.levels.size() == 8);
    sc::set_texture_blocks(false);
    sc::allow_texture_blocks(false);
}
