// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright 2026 Vladislav Tislenko (keklick1337)
//
// Everything the frames draw with is made before play (RENDER.md section 2.2d). What the pipeline cache on disk holds
// is ready in the background without a screen; what it lacks (a first start, another build or driver, a changed
// shader or setting) is compiled behind "Preparing shaders… N%", until all of it is ready.
#pragma once

namespace sh::app {

// Returns when no pipeline is left to compile.
void prepare_shaders();

}  // namespace sh::app
