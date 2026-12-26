// SPDX-License-Identifier: GPL-3.0-or-later

#include "render/scene/bc7_encode.h"

#include "formats/common/parallel.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

// The vendored decoder, private to this file; only its BC7 part is used.
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wpedantic"
#endif
#define BCDEC_IMPLEMENTATION
#define BCDEC_STATIC
#include "bcdec/include/bcdec.h"
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

namespace sh::scene {

namespace {

constexpr std::array<int, 16> kWeights4 = {0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64};
constexpr std::array<int, 4> kWeights2 = {0, 21, 43, 64};

struct Bits {
    std::uint64_t low = 0, high = 0;
    unsigned at = 0;
    void put(std::uint64_t value, unsigned count) {
        if (at < 64) {
            low |= value << at;
            if (at + count > 64) high |= value >> (64 - at);
        } else {
            high |= value << (at - 64);
        }
        at += count;
    }
    void store(std::uint8_t out[16]) const {
        for (int i = 0; i < 8; ++i) {
            out[i] = static_cast<std::uint8_t>(low >> (8 * i));
            out[8 + i] = static_cast<std::uint8_t>(high >> (8 * i));
        }
    }
};

struct Line {
    float a[4], b[4];
};

// The texels as columns; `weight` 0 leaves one out.
struct Block {
    float c[4][16];
    float weight[16];
    float total = 0;
};

// The two ends of the line through the colours along their widest spread.
Line fit_line(const Block& b, int channels) {
    float mean[4] = {};
    for (int c = 0; c < channels; ++c) {
        float sum = 0;
        for (int i = 0; i < 16; ++i) sum += b.c[c][i] * b.weight[i];
        mean[c] = sum / b.total;
    }
    float d[4][16];
    for (int c = 0; c < channels; ++c)
        for (int i = 0; i < 16; ++i) d[c][i] = (b.c[c][i] - mean[c]) * b.weight[i];
    float cov[4][4] = {};
    for (int r = 0; r < channels; ++r)
        for (int c = r; c < channels; ++c) {
            float sum = 0;
            for (int i = 0; i < 16; ++i) sum += d[r][i] * d[c][i];
            cov[r][c] = cov[c][r] = sum;
        }
    int widest = 0;
    for (int c = 1; c < channels; ++c)
        if (cov[c][c] > cov[widest][widest]) widest = c;
    float axis[4] = {};
    for (int c = 0; c < channels; ++c) axis[c] = cov[widest][c];
    for (int step = 0; step < 4; ++step) {
        float next[4] = {}, longest = 0;
        for (int r = 0; r < channels; ++r) {
            for (int c = 0; c < channels; ++c) next[r] += cov[r][c] * axis[c];
            longest = std::max(longest, std::fabs(next[r]));
        }
        if (longest <= 0) break;
        for (int c = 0; c < channels; ++c) axis[c] = next[c] / longest;
    }
    float length = 0;
    for (int c = 0; c < channels; ++c) length += axis[c] * axis[c];
    float low = 0, high = 0;
    if (length > 0) {
        for (int i = 0; i < 16; ++i) {
            float t = 0;
            for (int c = 0; c < channels; ++c) t += d[c][i] * axis[c];
            low = std::min(low, t);
            high = std::max(high, t);
        }
        low /= length;
        high /= length;
    }
    Line line{};
    for (int c = 0; c < channels; ++c) {
        line.a[c] = std::clamp(mean[c] + low * axis[c], 0.f, 255.f);
        line.b[c] = std::clamp(mean[c] + high * axis[c], 0.f, 255.f);
    }
    return line;
}

// The nearest of `steps` + 1 even places on the line for each texel. The format's weights are within half a unit of
// even ones.
void place(const Block& b, int channels, const Line& line, int steps, int index[16]) {
    float axis[4] = {}, length = 0, from = 0;
    for (int c = 0; c < channels; ++c) {
        axis[c] = line.b[c] - line.a[c];
        length += axis[c] * axis[c];
        from += axis[c] * line.a[c];
    }
    const float scale = length > 0 ? static_cast<float>(steps) / length : 0;
    float t[16] = {};
    for (int c = 0; c < channels; ++c)
        for (int i = 0; i < 16; ++i) t[i] += b.c[c][i] * axis[c];
    for (int i = 0; i < 16; ++i)
        index[i] = static_cast<int>(std::clamp((t[i] - from) * scale + 0.5f, 0.f, static_cast<float>(steps)));
}

// The ends that suit the chosen places best (least squares); false when every texel sits at one place.
bool refit(const Block& b, int channels, const int index[16], const int* weights, Line& line) {
    float aa = 0, ab = 0, bb = 0, w[16];
    for (int i = 0; i < 16; ++i) {
        w[i] = static_cast<float>(weights[index[i]]) / 64.f;
        aa += (1 - w[i]) * (1 - w[i]) * b.weight[i];
        ab += (1 - w[i]) * w[i] * b.weight[i];
        bb += w[i] * w[i] * b.weight[i];
    }
    const float det = aa * bb - ab * ab;
    if (det < 1e-3f) return false;
    for (int c = 0; c < channels; ++c) {
        float xa = 0, xb = 0;
        for (int i = 0; i < 16; ++i) {
            xa += (1 - w[i]) * b.c[c][i] * b.weight[i];
            xb += w[i] * b.c[c][i] * b.weight[i];
        }
        line.a[c] = std::clamp((xa * bb - xb * ab) / det, 0.f, 255.f);
        line.b[c] = std::clamp((xb * aa - xa * ab) / det, 0.f, 255.f);
    }
    return true;
}

// Mode 6: one line through R, G, B and A, 7 bits and a shared low bit for each end, 16 places.
void encode_one_alpha(const Block& b, int alpha, std::uint8_t out[16]) {
    Line line = fit_line(b, 3);
    int index[16];
    int ends[2][3];
    const int low_bit = alpha & 1;
    const auto quantise = [&] {
        for (int c = 0; c < 3; ++c) {
            const float v[2] = {line.a[c], line.b[c]};
            for (int e = 0; e < 2; ++e) {
                ends[e][c] = std::clamp(static_cast<int>((v[e] - static_cast<float>(low_bit)) * 0.5f + 0.5f), 0, 127);
                (e == 0 ? line.a : line.b)[c] = static_cast<float>(ends[e][c] * 2 + low_bit);
            }
        }
    };
    place(b, 3, line, 15, index);
    refit(b, 3, index, kWeights4.data(), line);
    quantise();
    place(b, 3, line, 15, index);
    if (index[0] >= 8) {  // the first index is written without its high bit
        for (int c = 0; c < 3; ++c) std::swap(ends[0][c], ends[1][c]);
        for (int& i : index) i = 15 - i;
    }
    Bits bits;
    bits.put(1u << 6, 7);
    for (int c = 0; c < 3; ++c)
        for (const auto& end : ends) bits.put(static_cast<std::uint64_t>(end[c]), 7);
    for (int e = 0; e < 2; ++e) bits.put(static_cast<std::uint64_t>(alpha >> 1), 7);
    for (int e = 0; e < 2; ++e) bits.put(static_cast<std::uint64_t>(low_bit), 1);
    for (int i = 0; i < 16; ++i) bits.put(static_cast<std::uint64_t>(index[i]), i == 0 ? 3 : 4);
    bits.store(out);
}

// Mode 5: colour and alpha on lines of their own, 4 places on each; alpha ends of 8 bits.
void encode_mixed_alpha(const Block& b, int low, int high, std::uint8_t out[16]) {
    Line line = fit_line(b, 3);
    int index[16];
    int ends[2][3];
    place(b, 3, line, 3, index);
    refit(b, 3, index, kWeights2.data(), line);
    for (int c = 0; c < 3; ++c) {
        float* v[2] = {&line.a[c], &line.b[c]};
        for (int e = 0; e < 2; ++e) {
            ends[e][c] = std::clamp(static_cast<int>(*v[e] * 127.f / 255.f + 0.5f), 0, 127);
            *v[e] = static_cast<float>((ends[e][c] << 1) | (ends[e][c] >> 6));
        }
    }
    place(b, 3, line, 3, index);
    int alphas[2] = {low, high};
    int alpha_index[16];
    for (int i = 0; i < 16; ++i)
        alpha_index[i] =
            static_cast<int>((b.c[3][i] - static_cast<float>(low)) * 3.f / static_cast<float>(high - low) + 0.5f);
    if (index[0] >= 2) {
        for (int c = 0; c < 3; ++c) std::swap(ends[0][c], ends[1][c]);
        for (int& i : index) i = 3 - i;
    }
    if (alpha_index[0] >= 2) {
        std::swap(alphas[0], alphas[1]);
        for (int& i : alpha_index) i = 3 - i;
    }
    Bits bits;
    bits.put(1u << 5, 6);
    bits.put(0, 2);
    for (int c = 0; c < 3; ++c)
        for (const auto& end : ends) bits.put(static_cast<std::uint64_t>(end[c]), 7);
    for (const int a : alphas) bits.put(static_cast<std::uint64_t>(a), 8);
    for (int i = 0; i < 16; ++i) bits.put(static_cast<std::uint64_t>(index[i]), i == 0 ? 1 : 2);
    for (int i = 0; i < 16; ++i) bits.put(static_cast<std::uint64_t>(alpha_index[i]), i == 0 ? 1 : 2);
    bits.store(out);
}

}  // namespace

void encode_bc7_block(const std::uint8_t texels[64], std::uint8_t out[16]) {
    Block b;
    int low = 255, high = 0;
    for (int i = 0; i < 16; ++i) {
        for (int c = 0; c < 4; ++c) b.c[c][i] = static_cast<float>(texels[i * 4 + c]);
        low = std::min<int>(low, texels[i * 4 + 3]);
        high = std::max<int>(high, texels[i * 4 + 3]);
    }
    if (low == high) {
        for (float& w : b.weight) w = 1;
        b.total = 16;
        encode_one_alpha(b, low, out);
        return;
    }
    for (int i = 0; i < 16; ++i) {
        b.weight[i] = texels[i * 4 + 3] != 0 ? 1.f : 0.f;
        b.total += b.weight[i];
    }
    encode_mixed_alpha(b, low, high, out);
}

std::vector<std::uint8_t> encode_bc7(std::span<const std::uint8_t> rgba, int width, int height) {
    if (width <= 0 || height <= 0 || rgba.size() < static_cast<std::size_t>(width) * height * 4) return {};
    std::vector<std::uint8_t> out(bc7_size(width, height));
    const int across = (width + 3) / 4;
    const auto row = [&](int by) {
        std::uint8_t texels[64];
        std::uint8_t* to = out.data() + static_cast<std::size_t>(by) * across * 16;
        for (int bx = 0; bx < across; ++bx, to += 16) {
            for (int y = 0; y < 4; ++y) {
                const std::uint8_t* line =
                    rgba.data() + static_cast<std::size_t>(std::min(by * 4 + y, height - 1)) * width * 4;
                if (bx * 4 + 4 <= width) {
                    std::memcpy(texels + y * 16, line + static_cast<std::size_t>(bx) * 16, 16);
                } else {
                    for (int x = 0; x < 4; ++x)
                        std::memcpy(texels + y * 16 + x * 4,
                                    line + static_cast<std::size_t>(std::min(bx * 4 + x, width - 1)) * 4, 4);
                }
            }
            encode_bc7_block(texels, to);
        }
    };
    parallel_ranges(static_cast<std::size_t>((height + 3) / 4), 16, [&](std::size_t begin, std::size_t end) {
        for (std::size_t y = begin; y < end; ++y) row(static_cast<int>(y));
    });
    return out;
}

std::vector<std::uint8_t> decode_bc7(std::span<const std::uint8_t> blocks, int width, int height) {
    if (width <= 0 || height <= 0 || blocks.size() < bc7_size(width, height)) return {};
    std::vector<std::uint8_t> out(static_cast<std::size_t>(width) * height * 4);
    const int across = (width + 3) / 4;
    for (int by = 0; by * 4 < height; ++by) {
        for (int bx = 0; bx < across; ++bx) {
            // The decoder reads a block as two 64-bit words.
            alignas(8) std::uint8_t block[16];
            std::uint8_t texels[64];
            std::memcpy(block, blocks.data() + (static_cast<std::size_t>(by) * across + bx) * 16, 16);
            bcdec_bc7(block, texels, 16);
            const std::size_t keep = static_cast<std::size_t>(std::min(4, width - bx * 4)) * 4;
            for (int y = 0; y < std::min(4, height - by * 4); ++y)
                std::memcpy(out.data() + (static_cast<std::size_t>(by * 4 + y) * width + bx * 4) * 4, texels + y * 16, keep);
        }
    }
    return out;
}

}  // namespace sh::scene
