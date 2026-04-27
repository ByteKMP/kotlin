/*
 * Copyright 2010-2024 JetBrains s.r.o. Use of this source code is governed by the Apache 2.0 license
 * that can be found in the LICENSE file.
 */

#include "ConcurrentMark.hpp"

#include "MarkAndSweepUtils.hpp"
#include "GCStatistics.hpp"
#include "Utils.hpp"
#include "GCImpl.hpp"
#include "ThreadData.hpp"
#include "StackMap.hpp"
#include <iostream>

using namespace kotlin;

#define DUMP_DEBUG_INFO 0
#define ENABLE_LAZY_STACKMAP 1
namespace {

class FlushActionActivator final : public mm::ExtraSafePointActionActivator<FlushActionActivator> {};

} // namespace

void gc::mark::ConcurrentMark::ThreadData::ensureFlushActionExecuted() noexcept {
    flushAction_->ensureExecuted([this] { markQueue()->forceFlush(); });
}

void gc::mark::ConcurrentMark::ThreadData::onSafePoint() noexcept {
    FlushActionActivator::doIfActive([this] { ensureFlushActionExecuted(); });
}

void gc::mark::ConcurrentMark::beginMarkingEpoch(gc::GCHandle gcHandle) {
    gcHandle_ = gcHandle;

    lockedMutatorsList_ = mm::ThreadRegistry::Instance().LockForIter();

    parallelProcessor_.construct();
}

void gc::mark::ConcurrentMark::endMarkingEpoch() {
    parallelProcessor_.destroy();
    resetMutatorFlags();
    lockedMutatorsList_ = std::nullopt;
}

void gc::mark::ConcurrentMark::runMainInSTW() {
    ParallelProcessor::Worker mainWorker(*parallelProcessor_);
    GCLogDebug(gcHandle().getEpoch(), "Creating main (#0) mark worker");

    // create mutator mark queues
    for (auto& thread : *lockedMutatorsList_) {
        thread.gc().impl().gc().mark().markQueue().construct(*parallelProcessor_);
    }

    completeMutatorsRootSet(mainWorker);

    barriers::enableBarriers(gcHandle().getEpoch());
#if DUMP_DEBUG_INFO
    std::cout << "stw1 end" << std::endl;
#endif
    resumeTheWorld(gcHandle());

    // global root set must be collected after all the mutator's global data have been published
    collectRootSetGlobals<MarkTraits>(gcHandle(), mainWorker);

    // Mutator threads might release their internal batch at a pretty arbitrary moment (during a barrier execution with overflow).
    // So there are not so many reliable ways to track releases of new work.
    // The number of batches sharad inside a parallel processor may only grow,
    // we use this number to decide when to finish the mark.
    auto everSharedBatches = parallelProcessor_->batchesEverShared();
    size_t iter = 0;
    bool terminateInSTW = false;
    do {
        GCLogDebug(gcHandle().getEpoch(), "Building mark closure (attempt #%zu)", iter);
        Mark<MarkTraits>(gcHandle(), mainWorker);

        RuntimeCheck(iter <= compiler::concurrentMarkMaxIterations(), "Failed to terminate mark in STW in a single iteration");
        ++iter;
        if (iter == compiler::concurrentMarkMaxIterations()) {
            GCLogWarning(gcHandle().getEpoch(), "Finishing mark closure in STW after (%zu concurrent attempts)", iter);
            stopTheWorld(gcHandle(), "GC stop the world #2: concurrent mark took too long");
            terminateInSTW = true;
        }
    } while (!tryTerminateMark(everSharedBatches));

    // By this point mutator mark queues may not be populated anymore.
    // However, some threads may still try to enqueue a marked object, before they observe the barrier disablement.
    // Thus, mark queue destruction takes place only later below.

    gc::processWeaks<DefaultProcessWeaksTraits>(gcHandle(), mm::SpecialRefRegistry::instance());

    if (!terminateInSTW) {
        stopTheWorld(gcHandle(), "GC stop the world #2: prepare to sweep");
    }
#if DUMP_DEBUG_INFO
    std::cout << "stw2 start" << std::endl;
#endif

    barriers::disableBarriers();

    for (auto& thread : *lockedMutatorsList_) {
        thread.gc().impl().gc().mark().markQueue().destroy();
    }
    endMarkingEpoch();
}

void gc::mark::ConcurrentMark::runOnMutator(mm::ThreadData&) {
    // no-op
}

gc::GCHandle& gc::mark::ConcurrentMark::gcHandle() {
    RuntimeAssert(gcHandle_.isValid(), "GCHandle must be initialized");
    return gcHandle_;
}

void gc::mark::ConcurrentMark::completeMutatorsRootSet(MarkTraits::MarkQueue& markQueue) {
    // workers compete for mutators to collect their root set
    for (auto& thread : *lockedMutatorsList_) {
        tryCollectRootSet(thread, markQueue);
    }
}

[[maybe_unused]] static uint64_t *GetStackMapAddress(uint64_t *fp, uint32_t *funcStartPC, mm::ThreadData& thread) {
#if KONAN_MACOSX
    uint64_t *stackMapAddress = (uint64_t *)*(fp - 2);
#else // KONAN_MACOSX
    /*  .Ltmp0:   // .Ltmp0 = function - 4
        .word   ".Lstackmap_start.function"-.Ltmp0
        "function":
    */
    int32_t stackmap2FuncStartOffset = static_cast<int32_t>(*(funcStartPC - 1));
    uint64_t *stackMapAddress = reinterpret_cast<uint64_t*>(
        (reinterpret_cast<uintptr_t>(funcStartPC) - 4) + stackmap2FuncStartOffset);
#endif // ~KONAN_MACOSX
    return stackMapAddress;
}

static void CollectStackMapBaseRoot(mm::ThreadData& thread, uint64_t* fp, uint32_t* pc, std::vector<int32_t> &baseRoots) {
#if ENABLE_LAZY_STACKMAP
    uint32_t *funcStartPC = (uint32_t *)*(fp - 1);
    uint64_t *stackMapAddress = GetStackMapAddress(fp, funcStartPC, thread);
    std::unordered_map<int32_t, std::vector<int32_t>> base2DerivedOffsets;
    stackMap::StackMapBuilder stackMapBuilder(reinterpret_cast<uintptr_t>(funcStartPC),
        reinterpret_cast<uintptr_t>(pc), stackMapAddress);
    stackMapBuilder.collectHeapReferenceMap(base2DerivedOffsets);
    for (auto elem : base2DerivedOffsets) {
        baseRoots.push_back(elem.first);
    }
#else // else of ENABLE_LAZY_STACKMAP
    auto& pc2CallSiteInfos = thread.gc().impl().gc().gc().stackMap().pc2CallSiteInfo();
    auto callsitInfoIt = pc2CallSiteInfos.find((uintptr_t)pc);
    if (callsitInfoIt != pc2CallSiteInfos.end()) {
        for (auto& callsite : callsitInfoIt->second) {
            baseRoots.push_back(callsite.second);
        }
    }
#endif // end of ENABLE_LAZY_STACKMAP
}

template <typename MarkTraits>
ALWAYS_INLINE void ProcessStackFrame(typename MarkTraits::MarkQueue& markQueue, mm::ThreadData& thread, uint64_t* fp, uint32_t* pc) {
    std::vector<int32_t> baseRoots;
    CollectStackMapBaseRoot(thread, fp, pc, baseRoots);
    for (auto& baseRootOffset : baseRoots) {
        uintptr_t address = (uintptr_t)fp + baseRootOffset;
        ObjHeader* object = (ObjHeader*)*((uint64_t*)address);

        // skip null objects
        if (!object) {
            continue;
        }
        KNStateWord *word = reinterpret_cast<KNStateWord*>(object);
        if (!(word->IsValid())) {
            continue;
        }

        [[maybe_unused]] bool result = gc::internal::collectRoot<MarkTraits>(markQueue, object);
#if DUMP_DEBUG_INFO
        if (result) {
            std::cout << "    Stackmap collecting stack root: 0x" << std::hex << (uintptr_t)(object) << std::dec << "\n";
        } else {
            std::cout << "    Stackmap skipping stack root: 0x" << std::hex << (uintptr_t)(object) << std::dec << "\n";
        }
#endif
    }
}

void gc::mark::ConcurrentMark::tryCollectRootSet(mm::ThreadData& thread, MarkTraits::MarkQueue& markQueue) {
    auto& gcData = thread.gc().impl().gc();
    if (!gcData.tryLockRootSet()) return;

    GCLogDebug(gcHandle().getEpoch(), "Root set collection on thread %d for thread %d", konan::currentThreadId(), thread.threadId());
    gcData.publish();

    collectRootSetForThread<MarkTraits>(gcHandle(), markQueue, thread);
    auto& currentKotlinFrame = thread.getLastKotlinFrame();
    const auto& frameKinds = currentKotlinFrame.kindStack_;
    const size_t stackSize = currentKotlinFrame.fpStack_.size();

    // Walk Kotlin segments between EXIT and ENTRY
    // Verify parity (Fail-fast as requested by USER)
    if (stackSize % 2 != 0) {
        RuntimeLogInfo({kTagGC}, "CRITICAL ERROR: Unbalanced Kotlin stack frames (size %zu) for thread %d. Missing Restore call?",
                       stackSize, thread.threadId());
        thread.printLastKotlinFrameLog();
        abort();
    }

    for (int i = stackSize - 1; i >= 0; i -= 2) {
        FrameKind exitKind = static_cast<FrameKind>(frameKinds[i]);
        FrameKind entryKind = static_cast<FrameKind>(frameKinds[i - 1]);

        // Identity-based validation of the pair to detect misaligned transitions
        if (!IsExitFrame(exitKind) || !IsEntryFrame(entryKind)) {
            RuntimeLogInfo({kTagGC}, "CRITICAL ERROR: Invalid frame sequence at index %d for thread %d: ExitKind(%d), EntryKind(%d)",
                           i, thread.threadId(), (int)exitKind, (int)entryKind);
            thread.printLastKotlinFrameLog();
            abort();
        }

        uint64_t* fp = currentKotlinFrame.fpStack_[i];
        uint32_t* pc = currentKotlinFrame.pcStack_[i];
        uint64_t* stopFp = currentKotlinFrame.fpStack_[i - 1];

        // Walk Kotlin segments between EXIT and ENTRY
        // Skip Cpp frame
        if (!IsKotlinFrame(exitKind)) {
            pc = (uint32_t*)*(fp + 1);
            fp = (uint64_t*)*fp;
        }

        while (fp != stopFp) {
            ProcessStackFrame<MarkTraits>(markQueue, thread, fp, pc);
            if (fp == nullptr) {
                abort();
            }
            pc = (uint32_t*)*(fp + 1);
            fp = (uint64_t*)*fp;
        }

        // Precise Judgment for stopFp: 
        // Only mark the entry boundary's caller if it's guaranteed to be Kotlin.
        if (IsKotlinFrame(entryKind)) {
            ProcessStackFrame<MarkTraits>(markQueue, thread, fp, pc);
        }
    }
}

/** Terminates the mark loop if possible, otherwise returns `false`. */
bool gc::mark::ConcurrentMark::tryTerminateMark(std::size_t& everSharedBatches) noexcept {
    // prevent unwanted mutations (such as weak-reachable resurrection) during termination detection
    std::unique_lock markTerminationGuard(markTerminationMutex_);

    // has to happen under the termination lock guard
    flushMutatorQueues();

    // After the mutators have been forced to flush their local queues,
    // there is only on possibility for this counter to remain the same as on a previous iteration:
    // 1. Mutator local queues are empty,
    // 2. AND were empty before the flush request was made,
    // 3. AND the last attempt at completing mark closure encountered 0 new objects // FIXME this is actually redundant
    const auto nowSharedBatches = parallelProcessor_->batchesEverShared();
    if (nowSharedBatches > everSharedBatches) {
        everSharedBatches = nowSharedBatches;
        parallelProcessor_->resetForNewWork();
        return false;
    }
    RuntimeAssert(nowSharedBatches == everSharedBatches, "This number must decrease");

    barriers::switchToWeakProcessingBarriers();
    return true;
}

void gc::mark::ConcurrentMark::flushMutatorQueues() noexcept {
    for (auto& mutator : *lockedMutatorsList_) {
        mutator.gc().impl().gc().mark().flushAction_.construct();
    }

    {
        FlushActionActivator flushActivator{};

        // wait all mutators flushed
        while (true) {
            bool allDone = true;
            for (auto& mutator : *lockedMutatorsList_) {
                auto& markData = mutator.gc().impl().gc().mark();
                if (mutator.suspensionData().suspendedOrNative()) {
                    markData.ensureFlushActionExecuted();
                } else if (!markData.flushAction_->executed()) {
                    allDone = false;
                }
            }
            if (allDone) break;
            std::this_thread::yield();
        }
    }

    // It's guaranteed by the activator that no mutator thread would access somethingFlushed_ at this point.
    for (auto& mutator : *lockedMutatorsList_) {
        mutator.gc().impl().gc().mark().flushAction_.destroy();
    }
}

void gc::mark::ConcurrentMark::resetMutatorFlags() {
    for (auto& mut : *lockedMutatorsList_) {
        mut.gc().impl().gc().clearMarkFlags();
    }
}

bool gc::mark::test_support::flushActionRequested() {
    return FlushActionActivator::isActive();
}
