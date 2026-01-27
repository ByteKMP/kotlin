/*
 * Copyright 2010-2021 JetBrains s.r.o. Use of this source code is governed by the Apache 2.0 license
 * that can be found in the LICENSE file.
 */

#pragma once

#include <atomic>
#include <cstdint>
#include <memory>

#include "ExtraObjectData.hpp"
#include "GCScheduler.hpp"
#include "ReferenceOps.hpp"
#include "RunLoopFinalizerProcessor.hpp"
#include "TypeLayout.hpp"
#include "Utils.hpp"

namespace kotlin {

namespace alloc {
class Allocator;
}

namespace mm {
class ThreadData;
}

namespace gc {

class GC : private Pinned {
public:
    class Impl;

    class ThreadData : private Pinned {
    public:
        class Impl;

        ThreadData(GC& gc, mm::ThreadData& threadData) noexcept;
        ~ThreadData();

        Impl& impl() noexcept { return *impl_; }

        void OnSuspendForGC() noexcept;

        void safePoint() noexcept;

        void onThreadRegistration() noexcept;

        void onAllocation(ObjHeader* object) noexcept;

        bool isMarking() noexcept { return isMarking_; }
        void setMarking(bool isMarking) noexcept { isMarking_ = isMarking; }

    private:
        std::unique_ptr<Impl> impl_;
        volatile bool isMarking_;
    };

    // Header to be placed before each heap object. GC will use this to keep its data if needed.
    // This is used via `type_layout::descriptor_t`, which is specialized below.
    // If GC doesn't need any data, it can make `size()` return 0 and `alignment()`
    // return 1.
    // Note: GC does not deinitialize `ObjectData`, so the implementations must ensure that
    //       the destructor is a trivial one.
    class ObjectData;

    GC(alloc::Allocator& allocator, gcScheduler::GCScheduler& gcScheduler) noexcept;
    ~GC();

    Impl& impl() noexcept { return *impl_; }

    void ClearForTests() noexcept;

    void StartFinalizerThreadIfNeeded() noexcept;
    void StopFinalizerThreadIfRunning() noexcept;
    bool FinalizersThreadIsRunning() noexcept;

    static void processObjectInMark(void* state, ObjHeader* object) noexcept;
    static void processArrayInMark(void* state, ArrayHeader* array) noexcept;

    // TODO: These should exist only in the scheduler.
    int64_t Schedule() noexcept;
    void WaitFinished(int64_t epoch) noexcept;
    void WaitFinalizers(int64_t epoch) noexcept;

    void configureMainThreadFinalizerProcessor(std::function<void(alloc::RunLoopFinalizerProcessorConfig&)> f) noexcept;
    bool mainThreadFinalizerProcessorAvailable() noexcept;
    bool isConservativeCompactOn() noexcept { return conservativeCompactState == COMPACT_ON; }
    bool isConservativeCompactRunning() noexcept { return conservativeCompactState == COMPACT_RUNNING; }
    void setConservativeCompact(int state) noexcept { conservativeCompactState = state; }
public:
    static const int COMPACT_ON = 1;
    static const int COMPACT_RUNNING = 2;
    static const int COMPACT_OFF = 3;

private:
    std::unique_ptr<Impl> impl_;
    volatile int conservativeCompactState;
};

void beforeHeapRefUpdate(mm::DirectRefAccessor ref, ObjHeader* value, bool loadAtomic) noexcept;
OBJ_GETTER(weakRefReadBarrier, std_support::atomic_ref<ObjHeader*> weakReferee) noexcept;

bool isMarked(ObjHeader* object) noexcept;
void trySetCopyObj(ObjHeader* object, ObjHeader* copyObject) noexcept;
void trySetGcRoot(ObjHeader* object) noexcept;
ObjHeader* copyObj(ObjHeader* object) noexcept;
bool isGcRoot(ObjHeader* object) noexcept;
bool isCopying(ObjHeader* object) noexcept;
bool isCopied(ObjHeader* object) noexcept;
//kNoQueueMark=1作用gc期间生成的对象，kObjectGCRoot作用Mark阶段老对象不冲突
static constexpr intptr_t kObjectGCRoot = 1;
static constexpr intptr_t kObjectCopy = 2;
static constexpr intptr_t kGcRootType = 100;
static constexpr intptr_t kGcRootStackType = 101;
static constexpr intptr_t kGcRootTlsType = 102;
static constexpr intptr_t kGcRootGlobalType = 103;
static constexpr intptr_t kGcRootStableType = 104;
static constexpr intptr_t kObjectType = 1;
static constexpr intptr_t kArrayType = 2;

// This will drop the mark bit if it was set and return `true`.
// If the mark bit was unset, this will return `false`.
bool tryResetMark(GC::ObjectData& objectData) noexcept;

inline constexpr bool kSupportsMultipleMutators = true;
} // namespace gc

template <>
struct type_layout::descriptor<gc::GC::ObjectData> {
    struct type {
        using value_type = gc::GC::ObjectData;

        static uint64_t size() noexcept;
        static size_t alignment() noexcept;

        static value_type* construct(uint8_t* ptr) noexcept;
    };
};

} // namespace kotlin
