// SPDX-FileCopyrightText: 2026 keepvaibin
// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include <cstdint>

namespace galaxy::render {

// The GPU shares the system's memory (an integrated GPU): set by the renderer once its device exists (render thread),
// read from any thread. The first start's calibration and the benchmark's report read it.
void set_device_unified_memory(bool unified) noexcept;
[[nodiscard]] bool device_unified_memory() noexcept;

// The system's video memory budget for the game in bytes (0: not told yet, or the device cannot say): the render thread's
// last reading (RenderCore::enforce_video_memory), read from any thread. The GRAPHICS page's AUTO reads it.
void set_device_video_budget(std::uint64_t bytes) noexcept;
[[nodiscard]] std::uint64_t device_video_budget() noexcept;

// The GRAPHICS page's AUTO asks for the internal resolution to be measured as on a first start (RenderCore's
// calibrate_first_start): asked once its settings are applied, taken by the render thread once the menu is closed.
void request_resolution_measure() noexcept;
[[nodiscard]] bool take_resolution_measure_request() noexcept;

}  // namespace galaxy::render
