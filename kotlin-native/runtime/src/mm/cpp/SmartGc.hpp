#include "Logging.hpp"
#include "Memory.h"
#include "Porting.h"

namespace kotlin {
namespace mm {

class SmartGC {
public:
    static const size_t IDLE = 0;
    static const size_t BUSY = 1;
    static const size_t IDLE_STABLE = 2;
    static const size_t BACKGROUND = 10;
    static const uint64_t MIN_GC_INTERVAL_MS = 10 * 1000;
    static const uint64_t MIN_IDLE_STABLE_INTERVAL_MS = 5 * 1000;
    static const uint64_t MIN_STATE_CHANGE_INTERVAL_MS = 300;
    static const uint64_t MIN_COMPACT_GC_INTERVAL_MS = 50 * 1000;
    //抑制gc 15s, 15s超时可以触发normal gc, 不做内存碎片整理，暂停线程时间很少
    static const int64_t MAX_AUTO_TRIGGER_GC_INTERVAL_MICRO_SECOND = 15 * 1000 * 1000;

private:
    volatile uint64_t lastConservativeCompactSize;
    volatile uint64_t lastGcTime = konan::getTimeMillis();
    volatile uint64_t lastBusyTime = konan::getTimeMillis();
    volatile uint64_t lastIdleStableTime = konan::getTimeMillis();
    volatile uint64_t lastConservativeCompactGcTime = konan::getTimeMillis();
    volatile int64_t regularGcIntervalMicroseconds = 10 * 1000 * 1000;
    volatile size_t heapSizeAfterGC;
    volatile size_t liveObjectSizeAfterGC;
    volatile float useRatio;
    volatile size_t lastState_ = BUSY;
    volatile size_t completeState_ = BUSY;

public:
    SmartGC() {}

    void triggerConservativeCompactGC() {
        if (!Kotlin_native_internal_GC_getSmartGC(nullptr)) {
            return;
        }

        lastConservativeCompactSize = 0;
        lastGcTime = konan::getTimeMillis();
        lastConservativeCompactGcTime = lastGcTime;
        Kotlin_native_internal_GC_conservativeCompactSchedule(nullptr);
        resetAutoGcInterval();
    }

    void triggerNormalGC() {
        if (!Kotlin_native_internal_GC_getSmartGC(nullptr)) {
            return;
        }

        lastGcTime = konan::getTimeMillis();
        Kotlin_native_internal_GC_schedule(nullptr);
        resetAutoGcInterval();
    }

    void resetAutoGcInterval() {
        if (regularGcIntervalMicroseconds >= MAX_AUTO_TRIGGER_GC_INTERVAL_MICRO_SECOND) {
            regularGcIntervalMicroseconds = 10 * 1000 * 1000;
        }
        Kotlin_native_internal_GC_setRegularGCIntervalMicroseconds(nullptr, regularGcIntervalMicroseconds);
    }

    void onAppStateChange(size_t state) {
        if (!Kotlin_native_internal_GC_getSmartGC(nullptr)) {
            return;
        }

        //滑动gc抑制
        if (state == BUSY && Kotlin_native_internal_GC_getRegularGCIntervalMicroseconds(nullptr) < MAX_AUTO_TRIGGER_GC_INTERVAL_MICRO_SECOND) {
            regularGcIntervalMicroseconds = Kotlin_native_internal_GC_getRegularGCIntervalMicroseconds(nullptr);
            Kotlin_native_internal_GC_setRegularGCIntervalMicroseconds(nullptr, MAX_AUTO_TRIGGER_GC_INTERVAL_MICRO_SECOND);
        }

        if (lastState_ == state) {
            return;
        }

        lastState_ = state;
        if (lastState_ == BUSY) {
            lastBusyTime = konan::getTimeMillis();
            completeState_ = BUSY;
        } else if (lastState_ == IDLE) {
            completeState_ = IDLE;

            if ((konan::getTimeMillis() - lastBusyTime) < MIN_STATE_CHANGE_INTERVAL_MS) {
                return;
            }

            if ((konan::getTimeMillis() - lastIdleStableTime) > MIN_IDLE_STABLE_INTERVAL_MS) {
                lastIdleStableTime = konan::getTimeMillis();
                completeState_ = IDLE_STABLE;
                resetAutoGcInterval();
                RuntimeLogInfo({ kotlin::logging::Tag::kGC }, "onAppStateChange:%zu，lastGC interval:%" PRIu64 ", last idle stable interval:%" PRIu64, state,
                               (konan::getTimeMillis() - lastGcTime), (konan::getTimeMillis() - lastIdleStableTime));
            }
        } else if (lastState_ == IDLE_STABLE) {
            if ((konan::getTimeMillis() - lastBusyTime) < MIN_STATE_CHANGE_INTERVAL_MS) {
                return;
            }
            lastIdleStableTime = konan::getTimeMillis();
            completeState_ = IDLE_STABLE;
            resetAutoGcInterval();
            RuntimeLogInfo({ kotlin::logging::Tag::kGC }, "onAppStateChange:%zu，lastGC interval:%" PRIu64, state,
                           (konan::getTimeMillis() - lastGcTime));
        }

        bool triggerGC = ((completeState_ == BACKGROUND) ||
                ((completeState_ == IDLE_STABLE) &&
                    ((konan::getTimeMillis() - lastGcTime) > MIN_GC_INTERVAL_MS)));
        if (!triggerGC) {
            return;
        }

        if ((completeState_ == IDLE_STABLE) && (alloc::allocatedBytes() > Kotlin_native_internal_GC_getCompactSize(nullptr) ||
              useRatio > Kotlin_native_internal_GC_getCompactRatio(nullptr))) {
            RuntimeLogInfo({ kotlin::logging::Tag::kGC }, "idle triggerNormalGC, allocateBytes:%zu, heap useRate:%f, lastGC interval:%" PRIu64,
                           alloc::allocatedBytes(), useRatio, (konan::getTimeMillis() - lastGcTime));
            triggerNormalGC();
            return;
        }

        RuntimeLogInfo({ kotlin::logging::Tag::kGC }, "idle triggerConservativeCompactGC, allocateBytes:%zu, heap useRate:%f, lastGC interval:%" PRIu64,
                       alloc::allocatedBytes(), useRatio, (konan::getTimeMillis() - lastGcTime));
        triggerConservativeCompactGC();
    }

    void addConservativeCompactSize(uint64_t copyObjectSize) {
        lastConservativeCompactSize += copyObjectSize;
    }

    void updateGcState(size_t liveBytes) {
        if (!Kotlin_native_internal_GC_getSmartGC(nullptr)) {
            return;
        }

        liveObjectSizeAfterGC = liveBytes;
        heapSizeAfterGC = alloc::allocatedBytes();
        useRatio =((float)liveObjectSizeAfterGC) / heapSizeAfterGC;
        lastGcTime = konan::getTimeMillis();
    }
};

} // namespace mm
} // namespace kotlin