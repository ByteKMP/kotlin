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

#include "CRTAllocator.hpp"

#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <unistd.h>

#include "Common.h"
#include "KAssert.h"
#include "Memory.h"
#include "CRTFastpathUtils.hpp"

#include "common_interfaces/heap/heap_allocator.h"
#include "HeapInterface.hpp"
#include "KNBaseObject.hpp"
#include "MemoryManagerSwitch.hpp"
#include "macros.h"

namespace kotlin::alloc {

CRTAllocator::CRTAllocator() noexcept {
    crtTLS = common::GetThreadLocalData();
#ifdef ENABLE_GC_FASTPATH
    // Init fastpath state by moving crtTLS into x28
    SetThreadLocalDataToFixedReg(crtTLS);
    RuntimeLogInfo({kTagGC}, "fastpath initialized");
#endif
}

CRTAllocator::~CRTAllocator() {}

static NO_INLINE common::Address AllocFromCMCSlowPath(size_t size) {
    auto allocPtr = common::HeapAllocator::Allocate(size, common::LanguageType::KOTLIN);
    common::UpdateThreadLocalDataReg(); // CRT code might step on a safe-point, ensure x28 is updated
    return allocPtr;
}

uint8_t* CRTAllocator::AllocFromCMC(size_t size) {
    size_t allocSize = common::HeapAllocateSize(size);
#ifdef ENABLE_GC_FASTPATH
    uintptr_t tls;
    FixedRegToLocalVar(tls);
#else
    auto tls = reinterpret_cast<uintptr_t>(crtTLS);
#endif
    auto buffer = *reinterpret_cast<uintptr_t*>(tls + common::TLS_ALLOC_BUFFER_OFF);
    auto regionAddr = *reinterpret_cast<uintptr_t*>(buffer + common::ALLOC_BUFFER_REGION_OFF);

    uintptr_t allocPtr = *reinterpret_cast<uintptr_t*>(regionAddr + common::REGION_DESC_ALLOC_OFF);
    uintptr_t regionEnd = *reinterpret_cast<uintptr_t*>(regionAddr + common::REGION_DESC_END_OFF);

    auto endOfAlloc = allocPtr + allocSize;
    if (UNLIKELY(endOfAlloc > regionEnd)) {
        // this function need caller force inlined to kotlin function
        allocPtr = AllocFromCMCSlowPath(size);
    } else {
        *reinterpret_cast<uintptr_t*>(regionAddr + common::REGION_DESC_ALLOC_OFF) = endOfAlloc;
    }
    // Required by kotlin semantic:
    std::memset((void*)allocPtr, 0, size);
    return reinterpret_cast<uint8_t*>(allocPtr);
}

ALWAYS_INLINE ObjHeader* CRTAllocator::CreateObject(const TypeInfo* typeInfo) noexcept {
    RuntimeAssert(!typeInfo->IsArray(), "Must not be an array");
    auto descriptor = CRTHeapObject::descriptorFrom(typeInfo);
    // 在这里接入Common Runtime 的Allocate.
    auto& heapObject = *descriptor.construct(AllocFromCMC(descriptor.size()));
    auto* object = heapObject.object();
    object->typeInfoOrMeta_ = const_cast<TypeInfo*>(typeInfo);
    auto* kobj = reinterpret_cast<common::KNBaseObject*>(object);
    if (typeInfo->flags_ & TF_HAS_FINALIZER) {
        common::BaseFinalizerProcessor::RegisterFinalizableObject(kobj);
    }
    kobj->SetLanguageBitAsKotlin();
    return object;
}

ALWAYS_INLINE ArrayHeader* CRTAllocator::CreateArray(const TypeInfo* typeInfo, uint32_t count) noexcept {
    RuntimeAssert(typeInfo->IsArray(), "Must be an array");
    auto descriptor = CRTHeapArray::descriptorFrom(typeInfo, count);
    auto& heapArray = *descriptor.construct(reinterpret_cast<uint8_t*>(AllocFromCMC(descriptor.size())));
    // auto& heapArray = *descriptor.construct(Allocate(descriptor.size()));
    ArrayHeader* array = heapArray.array();
    array->typeInfoOrMeta_ = const_cast<TypeInfo*>(typeInfo);
    array->count_ = count;
    reinterpret_cast<common::KNBaseObject*>(array)->SetLanguageBitAsKotlin();
    return array;
}

mm::ExtraObjectData* CRTAllocator::CreateExtraObjectDataForObject(ObjHeader* object, const TypeInfo* info) noexcept {
    constexpr auto size = sizeof(mm::ExtraObjectData);
    static_assert(size % sizeof(uint64_t) == 0, "non-movable allocator requirement failed");
    auto holder = ObjHolder{object}; // publish `object` as GC root in case allocation steps on a safe-point
    auto extraObjectMemory = reinterpret_cast<void*>(common::HeapAllocator::AllocateExtra(size, common::LanguageType::KOTLIN));
    common::UpdateThreadLocalDataReg(); // CRT code might step on a safe-point, ensure x28 is updated
    object = holder.obj(); // refresh pointer to `object` after possible safe-point during allocation
    return new (extraObjectMemory) mm::ExtraObjectData(object, info);
}

// static
size_t CRTAllocator::GetAllocatedHeapSize(ObjHeader* object) noexcept {
    return CRTHeapObject::from(object).size();
}

} // namespace kotlin::alloc

RUNTIME_NOTHROW extern "C" KInt Kotlin_CRT_GetOrSetHashCode(ObjHeader* thiz) {
    assertUseCRT();

    // Only object (i.e., non-primitive) can be hashed. Therefore if thiz does not belong to heap
    // it must be (when there is no Escape-analysis) a compiler-generated cached boxing value, which reside
    // in the text section of the program, which is not editable or movable.
    // We simply return the address as hash value in this case.
    // TODO: Add a testcase fot this.
    if (!common::Heap::IsHeapAddress(thiz)) {
        return reinterpret_cast<uintptr_t>(thiz);
    }

    return kotlin::mm::ExtraObjectData::GetOrInstall(thiz).hashCode();
}
