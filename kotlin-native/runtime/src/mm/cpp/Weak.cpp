/*
 * Copyright 2010-2023 JetBrains s.r.o. Use of this source code is governed by the Apache 2.0 license
 * that can be found in the LICENSE file.
 */

#include "Weak.hpp"

#include "ExtraObjectData.hpp"
#include "WeakRef.hpp"
#include "ThreadState.hpp"
#include "Types.h"

#include "MemoryManagerSwitch.hpp"
#include "crt/cpp/KNBaseObject.hpp"

using namespace kotlin;

extern "C" {
    RUNTIME_NOTHROW OBJ_GETTER(Konan_CRTWeakReferenceImpl_get, ObjHeader* weakRef) {
        auto addr = reinterpret_cast<uintptr_t>(weakRef);
        auto field = reinterpret_cast<ObjHeader**>(addr + sizeof(ObjHeader));
        auto ref = reinterpret_cast<uintptr_t>(ReadHeapRef(field, weakRef));
        RETURN_OBJ(reinterpret_cast<ObjHeader*>(ref & common::WEAK_REF_TAGS_MASK));
    }
    OBJ_GETTER0(makeCRTWeakReferenceImpl);

    OBJ_GETTER(makeRegularWeakReferenceImpl, void*, void*);
}

namespace {

static_assert(sizeof(ObjHeader*) == sizeof(KLong));
RUNTIME_NOTHROW ALWAYS_INLINE void initCRTWeakReferenceImpl(ObjHeader* weakRef, ObjHeader* referred) {
    auto addr = reinterpret_cast<uintptr_t>(weakRef);
    auto field = reinterpret_cast<KLong*>(addr + sizeof(ObjHeader));
    *field = reinterpret_cast<KLong>(referred) | common::REF_FIELD_TAG_WEAK;
    reinterpret_cast<common::KNBaseObject*>(weakRef)->SetWeakRefImplObjectFlag(true);
}

struct RegularWeakReferenceImpl {
    ObjHeader header;
    mm::WeakRef weakRef;
    void* referred;
};

RegularWeakReferenceImpl* asRegularWeakReferenceImpl(ObjHeader* weakRef) noexcept {
    return reinterpret_cast<RegularWeakReferenceImpl*>(weakRef);
}

} // namespace

OBJ_GETTER(mm::createRegularWeakReferenceImpl, ObjHeader* object) noexcept {
    return checkUseCRT<CheckMode::Fast>([&] {
        auto* weakRef = makeCRTWeakReferenceImpl(OBJ_RESULT);
        initCRTWeakReferenceImpl(weakRef, object);
        return weakRef;
    }, [&] {
        auto* thread = mm::ThreadRegistry::Instance().CurrentThreadData();
        AssertThreadState(thread, ThreadState::kRunnable);

        auto& extraObject = mm::ExtraObjectData::GetOrInstall(object);
        if (auto* weakRef = extraObject.GetRegularWeakReferenceImpl()) {
            RETURN_OBJ(weakRef);
        }
        ObjHolder holder;
        auto* weakRef = makeRegularWeakReferenceImpl(static_cast<mm::RawSpecialRef*>(mm::WeakRef::create(object)), object, holder.slot());
        auto* setWeakRef = extraObject.GetOrSetRegularWeakReferenceImpl(object, weakRef);
        RETURN_OBJ(setWeakRef);
    });
}

void mm::disposeRegularWeakReferenceImpl(ObjHeader* weakRef) noexcept {
    std::move(asRegularWeakReferenceImpl(weakRef)->weakRef).dispose();
}

OBJ_GETTER(mm::derefRegularWeakReferenceImpl, ObjHeader* weakRef) noexcept {
    RETURN_RESULT_OF0(asRegularWeakReferenceImpl(weakRef)->weakRef.tryRef);
}

ObjHeader* mm::regularWeakReferenceImplBaseObjectUnsafe(ObjHeader* weakRef) noexcept {
    return static_cast<ObjHeader*>(asRegularWeakReferenceImpl(weakRef)->referred);
}
