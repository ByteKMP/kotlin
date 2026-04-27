// Copyright (c) 2025 ByteDance Ltd. and/or its affiliates
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

#include "CRTRuntime.hpp"

#include "MemoryPrivate.hpp"
#include "base_runtime.h"
#include "thread/thread_holder_manager.h"
#include "crt/cpp/KNRootVisitor.hpp"
#include "crt/cpp/KNBaseObject.hpp"
#include "crt/cpp/KNFinalizer.hpp"
#include <map>

#ifndef _WIN32
#include <dlfcn.h>
#ifdef __APPLE__
#include <mach-o/getsect.h>
#endif
#endif

namespace kotlin {

inline static bool IsEnableSTWGC() {
    const char* env = std::getenv("CRT_GC_MODE");
    std::string mode = env != nullptr ? std::string(env) : "cmc";
    std::transform(mode.begin(), mode.end(), mode.begin(), ::tolower);
    return mode != "cmc";
}

bool InitCRTRuntime() {
    static bool initialized = false;
    if (initialized) {
        __builtin_unreachable();
    }
    initialized = true;

    common::RuntimeParam param = common::DefaultRuntimeParam();
    // param.gcParam.enableGC = false;
    // param.gcParam.enableStwGC = true;
    // TODO: heapSize unit is KB (regional_heap.cpp multiplies by KB), so 8*MB = 8GB actual.
    // The code reads as "8MB" but allocates 8GB. Clarify intent and fix value.
    param.heapParam.heapSize = 8ULL * common::MB;
    // KMP lacks foreground/background awareness, so ChangeGCParams() is never called.
    // Set multiplier to foreground value (3.0) at init time.
    param.gcParam.multiplier = 3.0;
    // param.gcParam.gcInterval = 100000;
    // param.gcParam.garbageThreshold = 0.1;
    // param.gcParam.gcThreads = 1;
    // param.gcParam.gcThreshold = 1;
    common::BaseRuntime::GetInstance()->InitFromDynamic(param);
    common::BaseObject::RegisterKotlin(&common::KNBaseObjectOperator::Instance());
    common::BaseRoots::Register<common::LanguageType::KOTLIN>(&common::KNRootsVisitor::Instance());
    common::RegisterFinalizationInterface(&common::KNFinalizationInterface::Instance());
    return true;
}

void DestroyCRTRuntime(MemoryState* currentThread) {
    if (currentThread) {
        // Stop all GC threads before stopping the world to avoid a deadlock:
        // it will wait for all GC threads to terminate, but some might get stuck waiting on stwMutex if the world is stopped already.
        common::Heap::GetHeap().StopGCWork();
        // Avoid still-running threads to access anything we're about to destroy.
        common::BaseRuntime::GetInstance()->GetThreadHolderManager().SuspendAll(currentThread->GetThreadData()->GetThreadHolder());
    }
    common::BaseRuntime::GetInstance()->FiniFromDynamic();
    common::BaseRuntime::DestroyInstance();
}

} // namespace kotlin
