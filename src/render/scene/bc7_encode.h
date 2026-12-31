// SPDX-License-Identifier: GPL-3.0-or-later
//
// RGBA8 pictures packed into BC7 blocks for the video card: a quarter of the memory. Made for speed, since the
// decode workers run it on every large picture: two of the format's eight modes, one try each.

#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace sh::scene {

// The bytes of a BC7 picture: 16 for each 4x4 block, the sides rounded up to whole blocks.
constexpr std::size_t bc7_size(int width, int height) {
    return static_cast<std::size_t>((width + 3) / 4) * static_cast<std::size_t>((height + 3) / 4) * 16;
}

// One block of 16 texels (R, G, B, A, row by row). A block with one alpha value keeps it exactly; one that mixes them
// keeps its lowest and highest exactly. The colour of a texel with alpha 0 is not kept where others show.
void encode_bc7_block(const std::uint8_t texels[64], std::uint8_t out[16]);

// `rgba` is height rows of width texels, top row first; empty when it holds fewer. The last texels of a side repeat to
// fill its block.
std::vector<std::uint8_t> encode_bc7(std::span<const std::uint8_t> rgba, int width, int height);

// The picture of encode_bc7's blocks as RGBA8 rows; empty when there are fewer blocks than it has.
std::vector<std::uint8_t> decode_bc7(std::span<const std::uint8_t> blocks, int width, int height);

}  // namespace sh::scene
