/*
 * Copyright 2010-2020 JetBrains s.r.o. Use of this source code is governed by the Apache 2.0 license
 * that can be found in the LICENSE file.
 */

#ifndef RUNTIME_MM_THREAD_DATA_H
#define RUNTIME_MM_THREAD_DATA_H

#include <atomic>
#include <vector>
#include <stack>
#include <sstream>

#include "GlobalData.hpp"
#include "GlobalsRegistry.hpp"
#include "GC.hpp"
#include "ShadowStack.hpp"
#include "SpecialRefRegistry.hpp"
#include "ThreadLocalStorage.hpp"
#include "Utils.hpp"
#include "ThreadSuspension.hpp"
#include "common_interfaces/thread/thread_holder.h"
#include "Runtime.h"
#include "MemoryManagerSwitch.hpp"

struct ObjHeader;

namespace kotlin {
namespace mm {

struct KotlinFrame {
    std::vector<uint64_t*> fpStack_;
    std::vector<uint32_t*> pcStack_;
    std::vector<uint8_t> kindStack_;
    std::vector<uint8_t> frameLogger;
    std::vector<size_t> logIndex;
    size_t counter = 0;
};

// `ThreadData` is supposed to be thread local singleton.
// Pin it in memory to prevent accidental copying.
class ThreadData final : private Pinned {
public:
    explicit ThreadData(int threadId) noexcept :
        threadId_(threadId),
        globalsThreadQueue_(GlobalsRegistry::Instance()),
        specialRefRegistry_(SpecialRefRegistry::instance()),
        gcScheduler_(GlobalData::Instance().gcScheduler(), *this),
        allocator_(GlobalData::Instance().allocator()),
        gc_(GlobalData::Instance().gc(), *this),
        suspensionData_(ThreadState::kNative, *this) {}

    ~ThreadData() = default;

    int threadId() const noexcept { return threadId_; }

    GlobalsRegistry::ThreadQueue& globalsThreadQueue() noexcept { return globalsThreadQueue_; }

    ThreadLocalStorage& tls() noexcept { return tls_; }

    SpecialRefRegistry::ThreadQueue& specialRefRegistry() noexcept { return specialRefRegistry_; }

    ThreadState state() noexcept { return suspensionData_.state(); }

    ThreadState setState(ThreadState state) noexcept { return suspensionData_.setState(state); }

    ShadowStack& shadowStack() noexcept { return shadowStack_; }

    std::vector<std::pair<ObjHeader**, ObjHeader*>>& initializingSingletons() noexcept { return initializingSingletons_; }

    gcScheduler::GCScheduler::ThreadData& gcScheduler() noexcept { return gcScheduler_; }

    alloc::Allocator::ThreadData& allocator() noexcept { return allocator_; }

    gc::GC::ThreadData& gc() noexcept { return gc_; }

    ThreadSuspensionData& suspensionData() { return suspensionData_; }

    void setFuncPCs(std::vector<void*>& funcPCs) { funcPCs_ = funcPCs; }
    std::vector<void*>& getFuncPCs() { return funcPCs_; }
    void pushLastKotlinFrame(uint32_t* pc, uint64_t* fp, FrameKind kind) {
        lastKotlinFrame_.pcStack_.emplace_back(pc);
        lastKotlinFrame_.fpStack_.emplace_back(fp);
        lastKotlinFrame_.kindStack_.emplace_back(static_cast<uint8_t>(kind));
        lastKotlinFrame_.frameLogger.emplace_back(static_cast<uint8_t>(kind));
        lastKotlinFrame_.logIndex.emplace_back(lastKotlinFrame_.counter);
        lastKotlinFrame_.counter++;
    }

    void popLastKotlinFrame(FrameKind kind) {
        lastKotlinFrame_.counter++;
        // check not empty, if empty, crash log for debug
        if (lastKotlinFrame_.pcStack_.empty() || lastKotlinFrame_.fpStack_.empty()) {
            printLastKotlinFrameLog();
            RuntimeLogInfo({kTagGC}, "wym logger: try to pop from empty lastKotlinFrame_ for thread %d", threadId_);
            abort();
        }
        lastKotlinFrame_.pcStack_.pop_back();
        lastKotlinFrame_.fpStack_.pop_back();
        lastKotlinFrame_.logIndex.pop_back();
        lastKotlinFrame_.frameLogger.pop_back();
        lastKotlinFrame_.kindStack_.pop_back();
    }

    void printLastKotlinFrameLog() {
        RuntimeLogInfo({kTagGC}, "wym logger: lastKotlinFrame_ log for thread %d:", threadId_);
        std::stringstream log_stream;
        log_stream << "wym logger: frameLogger content: ";

        for (size_t i = 0; i < lastKotlinFrame_.frameLogger.size(); i++) {
            uint8_t value = lastKotlinFrame_.frameLogger[i];
            FrameKind kind = static_cast<FrameKind>(value);
            bool isUnmanaged = (value & static_cast<uint8_t>(FrameKind::kUnmanagedMask)) != 0;
            const char* stackType = isUnmanaged ? "Unmanaged" : "Managed";
            
            const char* kindName = "Unknown";
            switch (kind) {
                case FrameKind::kK2X: kindName = "K2X"; break;
                case FrameKind::kWeakRef: kindName = "WeakRef"; break;
                case FrameKind::kSafePoint: kindName = "SafePoint"; break;
                case FrameKind::kNativeState: kindName = "NativeState"; break;
                case FrameKind::kRuntimeToKotlin: kindName = "RuntimeToKotlin"; break;
                case FrameKind::kInitGlobals: kindName = "InitGlobals"; break;
                case FrameKind::kWorkerJob: kindName = "WorkerJob"; break;
                case FrameKind::kCExport: kindName = "CExport"; break;
                case FrameKind::kBoxing: kindName = "Boxing"; break;
                case FrameKind::kUnboxing: kindName = "Unboxing"; break;
                case FrameKind::kDisposeStableRef: kindName = "DisposeStableRef"; break;
                case FrameKind::kIsInstance: kindName = "IsInstance"; break;
                case FrameKind::kClassInstance: kindName = "ClassInstance"; break;
                case FrameKind::kEnumEntry: kindName = "EnumEntry"; break;
                default: kindName = "Unknown"; break;
            }
            
            log_stream << "[" << i << "]:" << kindName << "(" << stackType << ")" 
                      << (i < lastKotlinFrame_.frameLogger.size()-1 ? ", " : "");
        }

        RuntimeLogInfo({kTagGC}, "%s", log_stream.str().c_str());

        // print log index and its corresponding number in frameLogger
        RuntimeLogInfo({kTagGC}, "wym logger: logIndex and corresponding frames for thread %d:", threadId_);
        for (size_t i = 0; i < lastKotlinFrame_.logIndex.size(); i++) {
            size_t index = lastKotlinFrame_.logIndex[i];
            RuntimeLogInfo({kTagGC}, "wym logger: logIndex[%zu] = %zu", i, index);
        }
    }

    const KotlinFrame& getLastKotlinFrame() const { return lastKotlinFrame_; }

    void Publish() noexcept {
        // TODO: These use separate locks, which is inefficient.

        // TODO: This publishes:
        // 1. all global roots in thread-local to public
        // 2. All TLS special ref to public
        // Later we might be able to flip the mutator to do their own work
        globalsThreadQueue_.Publish();
        specialRefRegistry_.publish();
    }

    void ClearForTests() noexcept {
        globalsThreadQueue_.ClearForTests();
        specialRefRegistry_.clearForTests();
        allocator_.clearForTests();
    }

    common::ThreadHolder* GetThreadHolder() const {
        assertUseCRT();
        return threadHolder;
    }
    /**
     * TODO: CRT have a bug in ThreadHolder::RegisterJSThread ...
     *       only saved in Mutator instead of ThreadHolder.
     * 此时在线程创建的Native态，不应调用会导致线程状态切换的`ThreadHolder::RegisterJSThread`
     */
    void SetThreadHolder(common::ThreadHolder* holder) {
        assertUseCRT();
        threadHolder = holder;
        auto mutator = static_cast<common::MutatorBase*>(holder->GetMutator());
        mutator->SetThread(this, UpdateStateCallback);
        RuntimeAssert(mutator->GetThread() == this, "unknown error");
    }
    static void UpdateStateCallback(void* threadData, bool toRunnable) {
        common::CallToFFixedX28 guard{};
        static_cast<ThreadData*>(threadData)->setState(toRunnable ? ThreadState::kRunnable : ThreadState::kNative);
    }
    void ClearThreadHolder() {
        assertUseCRT();
        threadHolder->UnbindMutator();
        common::ThreadHolder::DestroyThreadHolder(threadHolder);
        threadHolder = nullptr;
    }
    static ThreadData* EvalKotlinThreadData(common::ThreadHolder* threadHolder) {
        assertUseCRT();
        auto* mutator = reinterpret_cast<common::MutatorBase*>(threadHolder->GetMutator());
        auto* result = reinterpret_cast<ThreadData*>(mutator->GetThread());
        if (result == nullptr) {
            return nullptr;
        }
        RuntimeAssert(result->threadHolder == threadHolder, "threadHolder must be bound correctly");
        return result;
    }

private:
    const int threadId_;
    GlobalsRegistry::ThreadQueue globalsThreadQueue_;
    ThreadLocalStorage tls_;
    SpecialRefRegistry::ThreadQueue specialRefRegistry_;
    ShadowStack shadowStack_;
    gcScheduler::GCScheduler::ThreadData gcScheduler_;
    alloc::Allocator::ThreadData allocator_;
    gc::GC::ThreadData gc_;
    std::vector<std::pair<ObjHeader**, ObjHeader*>> initializingSingletons_;
    ThreadSuspensionData suspensionData_;
    common::ThreadHolder* threadHolder = nullptr;
    // save all function pc in this thread
    std::vector<void*> funcPCs_;

    KotlinFrame lastKotlinFrame_{};
};

} // namespace mm
} // namespace kotlin

#endif // RUNTIME_MM_THREAD_DATA_H
