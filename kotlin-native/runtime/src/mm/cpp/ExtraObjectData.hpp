/*
 * Copyright 2010-2020 JetBrains s.r.o. Use of this source code is governed by the Apache 2.0 license
 * that can be found in the LICENSE file.
 */

#ifndef RUNTIME_MM_EXTRA_OBJECT_DATA_H
#define RUNTIME_MM_EXTRA_OBJECT_DATA_H

#include <atomic>
#include <cstddef>
#include <cstdint>

#include "Memory.h"
#include "ReferenceOps.hpp"
#include "TypeInfo.h"
#include "Utils.hpp"
#include "Weak.hpp"

namespace kotlin {
namespace mm {

// Optional data that's lazily allocated only for objects that need it.
class ExtraObjectData : private Pinned {
public:
    // flags are stored as single atomic uint32, values are bit numbers in that uint32
    enum Flags : uint32_t {
        FLAGS_FROZEN = 0,
        FLAGS_NEVER_FROZEN = 1,
        FLAGS_IN_FINALIZER_QUEUE = 2,
        FLAGS_SWEEPABLE = 3,
        FLAGS_RELEASE_ON_MAIN_QUEUE = 4,
        FLAGS_FINALIZED = 5,
    };

    static constexpr unsigned WEAK_REF_TAG = 1;

    MetaObjHeader* AsMetaObjHeader() noexcept { return reinterpret_cast<MetaObjHeader*>(this); }
    static ExtraObjectData& FromMetaObjHeader(MetaObjHeader* header) noexcept { return *reinterpret_cast<ExtraObjectData*>(header); }

    // Get installed `ExtraObjectData` or `nullptr`.
    static ExtraObjectData* Get(const ObjHeader* object) noexcept {
        return reinterpret_cast<ExtraObjectData*>(object->meta_object_or_null());
    }
    static ExtraObjectData& GetOrInstall(ObjHeader* object) noexcept { return FromMetaObjHeader(object->meta_object()); }

    static ExtraObjectData& Install(ObjHeader* object) noexcept;
    void Uninstall() noexcept;
    void UnlinkFromBaseObject() noexcept;

#ifdef KONAN_OBJC_INTEROP
    std::atomic<void*>& AssociatedObject() noexcept { return associatedObject_; }
#endif
    bool HasAssociatedObject() noexcept;
    void ReleaseAssociatedObject() noexcept;

    bool getFlag(Flags value) noexcept { return (flags_.load() & (1u << static_cast<uint32_t>(value))) != 0; }
    void setFlag(Flags value) noexcept { flags_.fetch_or(1u << static_cast<uint32_t>(value)); }

    bool HasRegularWeakReferenceImpl() noexcept {
        assertNotCRT();
        return hasPointerBits(std_support::atomic_ref{weakReferenceOrBaseObject_}.load(), WEAK_REF_TAG);
    }
    void ClearRegularWeakReferenceImpl() noexcept; // TODO: Only exists for the sake of GetBaseObject. Refactor to remove the need for it.
    ObjHeader* GetRegularWeakReferenceImpl() noexcept {
        assertNotCRT();
        auto* pointer = std_support::atomic_ref{weakReferenceOrBaseObject_}.load();
        if (hasPointerBits(pointer, WEAK_REF_TAG)) return clearPointerBits(pointer, WEAK_REF_TAG);
        return nullptr;
    }
    ObjHeader* GetOrSetRegularWeakReferenceImpl(ObjHeader* object, ObjHeader* weakRef) noexcept {
        assertNotCRT();
        if (std_support::atomic_ref{weakReferenceOrBaseObject_}.compare_exchange_strong(object, setPointerBits(weakRef, WEAK_REF_TAG))) {
            return weakRef;
        } else {
            return clearPointerBits(object, WEAK_REF_TAG); // on fail current value of weakRef is stored to object
        }
    }
    ObjHeader* GetBaseObject() noexcept {
        assertNotCRT();
        auto* header = std_support::atomic_ref{weakReferenceOrBaseObject_}.load();
        if (hasPointerBits(header, WEAK_REF_TAG)) {
            return regularWeakReferenceImplBaseObjectUnsafe(clearPointerBits(header, WEAK_REF_TAG));
        } else {
            return header;
        }
    }

    int hashCode() {
        assertUseCRT();
        // CRT uses moving GC for ordinary objects and allocates ExtraObjects non-movable,
        // so identity hashcode is calculated based on the fixed address.
        // TODO: if a better-distributed hashcode is required, it should be stored in the ExtraObject,
        //       e.g. in union with flags_, to avoid increasing the size of every object.
        auto addr = reinterpret_cast<uintptr_t>(this);
        return static_cast<int>(addr + (addr >> 32));
    }

    ExtraObjectData() = default;

    // info must be equal to objHeader->type_info(), but it needs to be loaded in advance to avoid data races
    explicit ExtraObjectData(ObjHeader* objHeader, const TypeInfo* info) noexcept : typeInfo_(nullptr) {
        // Use `DirectRefAccessor` to ensure that this ExtraObj is placed in RSet if needed.
        auto field = DirectRefAccessor{&weakReferenceOrBaseObject_, reinterpret_cast<ObjHeader*>(this)};
        field.store(objHeader);
        std_support::atomic_ref{typeInfo_}.store(info, std::memory_order_release);
    }
    ~ExtraObjectData();

    template <typename F>
    void forEachRefField(F f) {
        f(weakReferenceOrBaseObject_);
    }

private:
    // Must be first to match `TypeInfo` layout.
    const TypeInfo* typeInfo_;

    std::atomic<uint32_t> flags_ = 0;

#ifdef KONAN_OBJC_INTEROP
    std::atomic<void*> associatedObject_ = nullptr;
#endif

    ObjHeader* weakReferenceOrBaseObject_;
};

} // namespace mm
} // namespace kotlin

#endif // RUNTIME_MM_EXTRA_OBJECT_DATA_H
