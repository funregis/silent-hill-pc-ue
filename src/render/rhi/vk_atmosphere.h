// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 Vladislav Tislenko (keklick1337)
//
// Ambient occlusion and froxel volumetric fog of the native Vulkan backend (RENDER.md sections 7.10 and
// 7.12). Compute passes over the world's depth, then one composite drawn over the scene colour:
//   colour' = colour * k + fog * (1 - T) * (1 - k) + S
// k is the occlusion (1 = none) faded out where the flashlight lights the surface, T the soft_fog transmittance of
// the pixel's depth, S the flashlight light the fog scatters towards the eye between the eye and the surface. The
// fog's density along each ray is the original ramp: a slice of the volume scatters exactly the share of light the
// ramp takes away over it, so the fog amount at every depth stays the original's and S is zero at scattering 0.
#pragma once

#include "render/rhi/prim_batch.h"
#include "render/rhi/rhi.h"

#include <array>
#include <memory>
#include <string>

namespace sh::rhi {

// A street has a lamp every 8 to 13 m on both sides.
inline constexpr int kAtmosphereLights = 16;

struct AtmosphereInputs {
    TextureH color;  // the scene target the world was drawn into
    TextureH depth;  // its depth, created sampled
    // The world's viewport in the target (pixels, top-left origin).
    float viewport_x = 0, viewport_y = 0, viewport_w = 0, viewport_h = 0;
    std::array<float, 4> proj{};  // view to NDC: ndc = xy * (v.xy / v.z) + zw (NDC +Y up)
    float sz_max = 65535;         // window depth 1 is this view depth
    PrimFsUniforms fs;            // fog colour and strength, flashlight, shadow matrix
    FogRampUniforms fog;          // the fog ramp
    TextureH shadow_map;          // flashlight shadow depth; empty: the beam is not shadowed
    bool ao = false;
    float ao_strength = 0.35f;  // 0..1
    float ao_radius = 96.0f;    // view units (256 per metre)
    int ao_step = 1;            // 2 to 8: the occlusion is estimated at every n-th pixel each way (phones)
    bool volumetric = false;
    float scatter = 0.25f;    // share of the beam the fog scatters, 0..1
    float anisotropy = 0.2f;  // Henyey-Greenstein g
    // The map's lights the fog scatters too (rt_lights, lights.json), in view space, unshadowed: xyz and range,
    // rgb colour. The nearest kAtmosphereLights.
    int lights = 0;
    std::array<std::array<float, 4>, kAtmosphereLights> lightPos{};
    std::array<std::array<float, 4>, kAtmosphereLights> lightColor{};  // w: a spot's inner cone cosine
    std::array<std::array<float, 4>, kAtmosphereLights> lightDir{};  // xyz: a spot's axis (zero: a point light), w: outer
                                                                    // cosine
    std::array<float, kAtmosphereLights> lightGlow{};  // a street lamp: the reach of its bulb's halo, 0 none
    // At night among street lamps: how far they are seen (view units). The fog then scatters by an even haze that ends
    // there instead of the fog ramp, which the flashlight switches on and off. 0: the ramp.
    float lamp_view = 0;
    // God rays (god_rays, RENDER.md 7.14): the sun scatters where its shadow map sees it. sunDir xyz the way the
    // light travels in view space, w the map's depth range; the matrix takes view space to the map's clip space.
    bool sun = false;
    TextureH sun_map;
    std::array<float, 4> sunDir{};
    std::array<float, 4> sunColor{};
    std::array<float, 16> sunMatrix{};
    // Phones: the composite is left to the frame's resolve (hdr_resolve.frag) or to applyLayer(): the terms are
    // written at each occlusion estimate's pixel into the layer instead (kLayerStep pixels apart each way).
    bool layer = false;
};
inline constexpr int kLayerStep = 4;

class Atmosphere {
public:
    virtual ~Atmosphere() = default;
    // Records the passes into the frame being recorded, outside any render pass, at most once per frame (a second
    // call in the same frame does nothing); the profiler lists their GPU time as "atmosphere". An error leaves the
    // image as it was.
    virtual Result<void> apply(const AtmosphereInputs& in) = 0;
    // After an apply with `layer`: the layer as a sampled RHI texture (RGBA16F, per estimate the scattered light and
    // k), and the composite drawn from it over the scene colour, as the
    // resolve folds it in (for a frame whose resolve does not: more is drawn into it, or it is captured). Until the
    // next apply; applyLayer() at most once.
    virtual TextureH layer() const { return {}; }
    // Its view z per estimate (R32F, negative where nothing wrote depth), beside layer().
    virtual TextureH layerDepth() const { return {}; }
    // Makes ahead the pipelines apply() makes for a target of this format.
    virtual void prepare(TextureFormat /*color*/) {}
    virtual Result<void> applyLayer() { return Result<void>::fail("atmosphere: no layer"); }
};

// Empty `reason` and a working object, or null and why not (another backend, no compute on the queue, a format
// without the storage use). `phone`: a phone's GPU, a coarser fog volume and a cheaper occlusion (vk_atmosphere.cpp).
std::unique_ptr<Atmosphere> createAtmosphere(Device& device, std::string* reason, bool phone = false);

}  // namespace sh::rhi
