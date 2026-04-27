/*
 * Copyright 2010-2023 JetBrains s.r.o. Use of this source code is governed by the Apache 2.0 license
 * that can be found in the LICENSE file.
 */

#include "AllocatorImpl.hpp"

#include "GCApi.hpp"
#include "Heap.hpp"

#include "MemoryManagerSwitch.hpp"

using namespace kotlin;

namespace common {
void* LoadCachedCRTTLS(alloc::Allocator::ThreadData::Impl& impl) {
    assertUseCRT();
    return impl.crt_alloc().getCrtTls();
}
} // namespace common

alloc::Allocator::ThreadData::ThreadData(Allocator& allocator) noexcept : impl_(std::make_unique<Impl>(allocator.impl())) {}

alloc::Allocator::ThreadData::~ThreadData() = default;

ALWAYS_INLINE ObjHeader* alloc::Allocator::ThreadData::allocateObject(const TypeInfo* typeInfo) noexcept {
    return checkUseCRT<CheckMode::Fast>([&] {
        return impl_->crt_alloc().CreateObject(typeInfo);
    }, [&] {
        return impl_->alloc().CreateObject(typeInfo);
    });
}

ALWAYS_INLINE ArrayHeader* alloc::Allocator::ThreadData::allocateArray(const TypeInfo* typeInfo, uint32_t elements) noexcept {
    return checkUseCRT<CheckMode::Fast>([&] {
        return impl_->crt_alloc().CreateArray(typeInfo, elements);
    }, [&] {
        return impl_->alloc().CreateArray(typeInfo, elements);
    });
}

ALWAYS_INLINE mm::ExtraObjectData& alloc::Allocator::ThreadData::allocateExtraObjectData(
        ObjHeader* object, const TypeInfo* typeInfo) noexcept {
    return *checkUseCRT<CheckMode::Fast>([&] {
        return impl_->crt_alloc().CreateExtraObjectDataForObject(object, typeInfo);
    }, [&] {
        return impl_->alloc().CreateExtraObjectDataForObject(object, typeInfo);
    });
}

ALWAYS_INLINE void alloc::Allocator::ThreadData::destroyUnattachedExtraObjectData(mm::ExtraObjectData& extraObject) noexcept {
    checkNotCRT<CheckMode::Fast>([&] {
        extraObject.setFlag(mm::ExtraObjectData::FLAGS_SWEEPABLE);
    });
}

void alloc::Allocator::ThreadData::prepareForGC() noexcept {
    checkNotCRT<CheckMode::Slow>([&] { // TODO: can it be an assert instead?
        impl_->alloc().PrepareForGC();
    });
}

void alloc::Allocator::ThreadData::clearForTests() noexcept {
    checkNotCRT<CheckMode::Slow>([&] { // TODO: can it be an assert instead?
        impl_->alloc().PrepareForGC();
    });
}

alloc::Allocator::Allocator() noexcept : impl_(std::make_unique<Impl>()) {}

alloc::Allocator::~Allocator() = default;

void alloc::Allocator::prepareForGC() noexcept {
    checkNotCRT<CheckMode::Slow>([&] { // TODO: can it be an assert instead?
        impl_->heap().PrepareForGC();
    });
}

void alloc::Allocator::clearForTests() noexcept {
    checkNotCRT<CheckMode::Slow>([&] { // TODO: can it be an assert instead?
        impl_->heap().ClearForTests();
    });
}

void alloc::initObjectPool() noexcept {}

void alloc::compactObjectPoolInCurrentThread() noexcept {}

gc::GC::ObjectData& alloc::objectDataForObject(ObjHeader* object) noexcept {
    assertNotCRT();
    return CustomHeapObject::from(object).heapHeader();
}

ObjHeader* alloc::objectForObjectData(gc::GC::ObjectData& objectData) noexcept {
    assertNotCRT();
    return CustomHeapObject::from(objectData).object();
}

size_t alloc::allocatedHeapSize(ObjHeader* object) noexcept {
    // TODO: can't be fast as it is invoked from GC thread,
    //       but maybe it can be assertUseCRT() instead? Seems it is only used by CRT.
    return checkUseCRT<CheckMode::Slow>([&] {
        return CRTAllocator::GetAllocatedHeapSize(object);
    }, [&] {
        return CustomAllocator::GetAllocatedHeapSize(object);
    });
}

size_t alloc::allocatedBytes() noexcept {
    assertNotCRT();
    return GetAllocatedBytes();
}

void alloc::destroyExtraObjectData(mm::ExtraObjectData& extraObject) noexcept {
    checkUseCRT<CheckMode::Slow>([&] {
        extraObject.Uninstall();
    }, [&] {
        extraObject.ReleaseAssociatedObject();
        if (extraObject.GetBaseObject()) {
            // If there's an object attached to this extra object, the next
            // GC sweep will have to resolve this cycle.
            extraObject.setFlag(mm::ExtraObjectData::FLAGS_FINALIZED);
        } else {
            // If there's no object attached to this extra object, the next
            // GC sweep will just collect this extra object.
            extraObject.setFlag(mm::ExtraObjectData::FLAGS_SWEEPABLE);
        }
    });
}
