/*
 * Copyright 2010-2020 JetBrains s.r.o. Use of this source code is governed by the Apache 2.0 license
 * that can be found in the LICENSE file.
 */

#include "ExtraObjectData.hpp"

#include "PointerBits.h"
#include "ThreadData.hpp"

#ifdef KONAN_OBJC_INTEROP
#include "ObjCMMAPI.h"
#endif

#include "MemoryManagerSwitch.hpp"
#include "crt/cpp/KNFinalizer.hpp"

using namespace kotlin;

// static
mm::ExtraObjectData& mm::ExtraObjectData::Install(ObjHeader* object) noexcept {
    // TODO: Consider extracting initialization scheme with speculative load.
    // `object->typeInfoOrMeta_` is assigned at most once. If we read some old value (i.e. not a meta object),
    // we will fail at CAS below. If we read the new value, we will immediately return it.
    auto* curHeader = object->typeInfoOrMetaAcquire();

    if (auto* metaObject = ObjHeader::AsMetaObject(curHeader)) {
        // ExtraObject already installed, just return it.
        return mm::ExtraObjectData::FromMetaObjHeader(metaObject);
    }

    // Remove extra tags from `typeInfo` to avoid clearing them on every access.
    RuntimeCheck(!hasPointerBits(curHeader, KOTLIN_OBJECT_TAG_MASK), "Object must not be tagged with Kotlin tags");
    auto* typeInfo = clearPointerBits(curHeader, OBJECT_TAG_MASK);

    // Try to allocate and install a new ExtraObject.
    auto& allocator = mm::ThreadRegistry::Instance().CurrentThreadData()->allocator();
    auto& extraObj = allocator.allocateExtraObjectData(object, typeInfo);

    // Refresh the pointer to `object` after possible safe-point during allocation.
    object = extraObj.weakReferenceOrBaseObject_;

    // Ensure that `object` header would still have the same `tags`.
    const auto tags = getPointerBits(curHeader, OBJECT_TAG_MASK);
    auto* newHeader = setPointerBits(reinterpret_cast<TypeInfo*>(&extraObj), tags);

    std_support::atomic_ref objectAtomicTypeInfo{object->typeInfoOrMeta_};
    if (!objectAtomicTypeInfo.compare_exchange_strong(curHeader, newHeader)) {
        // CAS failure can only mean that somebody else created `mm::ExtraObjectData` for this object.
        // Note that GC will not change header bits of a to-space object,
        // and we guard against pointing to from-space by refreshing `object` pointer above.
        allocator.destroyUnattachedExtraObjectData(extraObj);
        auto* metaObject = ObjHeader::AsMetaObject(curHeader);
        RuntimeAssert(metaObject, "CAS failed while installing ExtraObject for %p, but new header %p is not an ExtraObject", object, curHeader);
        return mm::ExtraObjectData::FromMetaObjHeader(metaObject);
    }
    // Otherwise we have successfully installed the `extraObj`.

    checkUseCRT<CheckMode::Fast>([&] {
        // Object with an ExtraObj installed has to be finalized
        // to ensure that possible associated object is released and original `object` header is restored.
        if (!(typeInfo->flags_ & TF_HAS_FINALIZER)) { // avoid registering finalizable objects twice
            common::BaseFinalizerProcessor::RegisterFinalizableObject(reinterpret_cast<common::BaseObject*>(object));
        }
    });

    return extraObj;
}

void mm::ExtraObjectData::UnlinkFromBaseObject() noexcept {
    // Use `DirectRefAccessor` to ensure to-version of base object is read.
    auto field = DirectRefAccessor{&weakReferenceOrBaseObject_, reinterpret_cast<ObjHeader*>(this)};
    auto object = field.exchange(nullptr, std::memory_order_seq_cst);
    RuntimeAssert(
            !hasPointerBits(object, WEAK_REF_TAG), "ExtraObjectData %p has uncleared weak reference %p during unlink", this,
            clearPointerBits(object, WEAK_REF_TAG));
    auto curHeader = object->typeInfoOrMeta_;
    auto bits = getPointerBits(curHeader, OBJECT_TAG_MASK);
    auto newHeader = setPointerBits(this->typeInfo_, bits);
    std_support::atomic_ref{object->typeInfoOrMeta_}.store(const_cast<TypeInfo*>(newHeader), std::memory_order_release);
    RuntimeAssert(
            !object->has_meta_object(), "Object %p has metaobject %p after removing metaobject %p", object, object->meta_object_or_null(),
            this);
}

void mm::ExtraObjectData::ReleaseAssociatedObject() noexcept {
#ifdef KONAN_OBJC_INTEROP
    if (void* associatedObject = associatedObject_) {
        Kotlin_ObjCExport_releaseAssociatedObject(associatedObject);
        associatedObject_ = nullptr;
    }
#endif
}

void mm::ExtraObjectData::Uninstall() noexcept {
    UnlinkFromBaseObject();
    ReleaseAssociatedObject();
}

bool mm::ExtraObjectData::HasAssociatedObject() noexcept {
#ifdef KONAN_OBJC_INTEROP
    return associatedObject_ != nullptr;
#else
    return false;
#endif
}

void mm::ExtraObjectData::ClearRegularWeakReferenceImpl() noexcept {
    assertNotCRT();
    auto *object = GetBaseObject();
    // Not using `mm::SetHeapRef here`, because this code is called during sweep phase by the GC thread,
    // and so cannot affect marking.
    // TODO: Asserts on the above?
    std_support::atomic_ref{weakReferenceOrBaseObject_} = object;
}

mm::ExtraObjectData::~ExtraObjectData() {
    auto* weakReference = std_support::atomic_ref{weakReferenceOrBaseObject_}.load(std::memory_order_relaxed);
    if (hasPointerBits(weakReference, WEAK_REF_TAG)) {
        weakReference = clearPointerBits(weakReference, WEAK_REF_TAG);
    } else {
        weakReference = nullptr;
    }
    RuntimeAssert(weakReference == nullptr, "ExtraObjectData %p must have cleared weak reference %p", this, weakReference);

#ifdef KONAN_OBJC_INTEROP
    auto* associatedObject = associatedObject_.load(std::memory_order_relaxed);
    RuntimeAssert(associatedObject == nullptr, "ExtraObjectData %p must have cleared associated object %p", this, associatedObject);
#endif
}
