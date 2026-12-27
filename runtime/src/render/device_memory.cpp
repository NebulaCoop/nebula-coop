// SPDX-FileCopyrightText: 2026 keepvaibin
// SPDX-License-Identifier: GPL-3.0-only
#include "galaxy/render/device_memory.h"

#include <atomic>

namespace galaxy::render {

namespace {
std::atomic<bool> s_unified{false};
std::atomic<std::uint64_t> s_video_budget{0u};
std::atomic<bool> s_measure_asked{false};
}  // namespace

void set_device_unified_memory(bool unified) noexcept { s_unified.store(unified, std::memory_order_relaxed); }

bool device_unified_memory() noexcept { return s_unified.load(std::memory_order_relaxed); }

void set_device_video_budget(std::uint64_t bytes) noexcept { s_video_budget.store(bytes, std::memory_order_relaxed); }

std::uint64_t device_video_budget() noexcept { return s_video_budget.load(std::memory_order_relaxed); }

void request_resolution_measure() noexcept { s_measure_asked.store(true, std::memory_order_release); }

bool take_resolution_measure_request() noexcept {
    // A cheap look first: the render thread asks every frame.
    return s_measure_asked.load(std::memory_order_relaxed) && s_measure_asked.exchange(false, std::memory_order_acq_rel);
}

}  // namespace galaxy::render
