/*
 * Copyright 2010-2023 JetBrains s.r.o. Use of this source code is governed by the Apache 2.0 license
 * that can be found in the LICENSE file.
 */

#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>

#include "GCSchedulerConfig.hpp"
#include "Logging.hpp"

namespace kotlin::gcScheduler::internal {
constexpr double heapTargetUtilization = 0.55;

class HeapGrowthController {
public:
    enum class MemoryBoundary {
        // Memory usage is low.
        kNone,
        // Memory usage is high, GC should be triggered.
        kTrigger,
        // Memory usage is critical, GC is running behind the mutators. Mutators should pause.
        kTarget,
    };

    explicit HeapGrowthController(GCSchedulerConfig& config) noexcept :
        config_(config), targetHeapBytes_(config.targetHeapBytes.load(std::memory_order_relaxed)) {
        triggerHeapBytes_ = targetHeapBytes_ * config_.heapTriggerCoefficient.load(std::memory_order_relaxed);
        maxGrowthSize = 350 * 1024 * 1024; // 350 MB
    }

    // Can be called by any thread.
    MemoryBoundary boundaryForHeapSize(size_t totalAllocatedBytes) noexcept {
        RuntimeLogDebug({logging::Tag::kGCScheduler}, "Total allocated %zu bytes", totalAllocatedBytes);
        if (totalAllocatedBytes >= targetHeapBytes_) {
            heapSizeBeforeGC_ = totalAllocatedBytes;
            return config_.mutatorAssists() ? MemoryBoundary::kTarget : MemoryBoundary::kTrigger;
        } else if (totalAllocatedBytes >= triggerHeapBytes_) {
            heapSizeBeforeGC_ = totalAllocatedBytes;
            return MemoryBoundary::kTrigger;
        } else {
            return MemoryBoundary::kNone;
        }
    }

    // Called by the GC thread.
    void updateBoundaries(size_t aliveBytes) noexcept {
        if (heapSizeBeforeGC_ < triggerHeapBytes_) {
            // No need to update boundaries if we didn't cross the trigger threshold.
            RuntimeLogInfo({kTagGC}, "No need to update heap boundaries: heap before GC %zu, trigger %zu",
                            heapSizeBeforeGC_, triggerHeapBytes_);
            return;
        }

        targetHeapBytes_ = config_.targetHeapBytes.load(std::memory_order_relaxed);
        auto aliveRate = static_cast<double>(aliveBytes) / targetHeapBytes_;
        if (!config_.autoTune.load()) {
            RuntimeLogInfo({logging::Tag::kGCScheduler},
                           "Updated heap boundaries: alive %zu, target %zu, trigger %zu", aliveBytes, targetHeapBytes_, triggerHeapBytes_);
            return;
        }

        auto targetHeapBytes = static_cast<double>(targetHeapBytes_);
        if (aliveRate < config_.targetHeapAliveRateForShrink.load(std::memory_order_relaxed)) {
            // when aliveRate is less than the target rate, shrink the target heap size by the coefficient
            targetHeapBytes = targetHeapBytes * config_.targetHeapShrinkUtilization;
        } else {
            // take average from the previous target size and alived bytes after this gc to balance the target boundary base
            // we can avoid the drastic mutation on the target size caused by the gc release from this calculation
            targetHeapBytes = (static_cast<double>(aliveBytes) + targetHeapBytes_) / 2;
            // the targetHeapBytes would grow exponentially with base of (2 + aliveRate)/(2 * heapTargetUtilization)
            targetHeapBytes = targetHeapBytes / config_.targetHeapUtilization.load(std::memory_order_relaxed);
        }
        // expand the boundary by coefficient:
        if (!std::isfinite(targetHeapBytes)) {
            // This shouldn't happen in practice: targetHeapUtilization is in (0, 1]. But in case it does, don't touch anything.
            return;
        }
        double minHeapBytes = static_cast<double>(config_.minHeapBytes.load(std::memory_order_relaxed));
        double maxHeapBytes = static_cast<double>(config_.maxHeapBytes.load(std::memory_order_relaxed));
        targetHeapBytes = std::min(std::max(targetHeapBytes, minHeapBytes), maxHeapBytes);
        targetHeapBytes = std::min(targetHeapBytes, maxGrowthSize);
        triggerHeapBytes_ = static_cast<size_t>(targetHeapBytes * config_.heapTriggerCoefficient.load(std::memory_order_relaxed));
        config_.targetHeapBytes.store(static_cast<int64_t>(targetHeapBytes), std::memory_order_relaxed);
        targetHeapBytes_ = static_cast<size_t>(targetHeapBytes);
        RuntimeLogInfo({logging::Tag::kGCScheduler},
                       "Updated heap boundaries: alive %zu, target %zu, trigger %zu", aliveBytes, targetHeapBytes_, triggerHeapBytes_);
    }

    size_t targetHeapBytes() const noexcept { return targetHeapBytes_; }
    size_t triggerHeapBytes() const noexcept { return triggerHeapBytes_; }

private:
    GCSchedulerConfig& config_;
    size_t targetHeapBytes_ = 0;
    size_t triggerHeapBytes_ = 0;
    size_t heapSizeBeforeGC_ = 0;
    double maxGrowthSize = 500 * 1024 * 1024;
};

} // namespace kotlin::gcScheduler::internal
