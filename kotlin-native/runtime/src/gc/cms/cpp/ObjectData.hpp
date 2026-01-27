/*
 * Copyright 2010-2023 JetBrains s.r.o. Use of this source code is governed by the Apache 2.0 license
 * that can be found in the LICENSE file.
 */

#pragma once

#include <atomic>
#include <type_traits>

#include "Allocator.hpp"
#include "GC.hpp"
#include "IntrusiveList.hpp"
#include "KAssert.h"

namespace kotlin::gc {

class GC::ObjectData {
    static constexpr intptr_t kNoQueueMark = 1;
public:
    bool tryMark() noexcept { return trySetNext(reinterpret_cast<ObjectData*>(kNoQueueMark)); }

    bool trySetCopyObj(ObjHeader * objHeader) noexcept {
        if (objHeader == nullptr) {
            next_.store(nullptr, std::memory_order_relaxed);
            return false;
        }
        if ((size_t)objHeader != kObjectCopy) {
            setNext(reinterpret_cast<ObjectData *>((size_t)objHeader + kObjectCopy));
        } else {
            setNext(reinterpret_cast<ObjectData *>(kObjectCopy));
        }
        return true;
    }

    bool trySetGcRoot(ObjHeader * objHeader) noexcept {
        if (objHeader == nullptr) {
            next_.store(nullptr, std::memory_order_relaxed);
            return false;
        }

        setNext(reinterpret_cast<ObjectData *>(kObjectGCRoot));
        return true;
    }

    ObjHeader* copyObj() noexcept { return reinterpret_cast<ObjHeader*>(((size_t)next()) - kObjectCopy); }

    void markUncontended() noexcept {
        RuntimeAssert(!marked(), "Must not be marked previously");
        auto nextVal = reinterpret_cast<ObjectData*>(kNoQueueMark);
        setNext(nextVal);
        RuntimeAssert(next() == nextVal, "Non-atomic marking must not be contended");
    }

    bool marked() const noexcept { return next() != nullptr && !isCopying() && !isCopied(); }

    bool isCopying() const noexcept { return next() == reinterpret_cast<ObjectData*>(kObjectCopy); }

    bool isCopied() const noexcept { return next() != nullptr && !isCopying() && (((size_t)next()) & kObjectCopy) != 0; }

    bool isGcRoot() const noexcept { return next() != nullptr &&  (((size_t)next()) & kObjectGCRoot) != 0; }

    bool tryResetMark() noexcept {
        if (next() == nullptr) {
            return false;
        } else if (isCopied()) {
            next_.store(nullptr, std::memory_order_relaxed);
            return false;
        }
        next_.store(nullptr, std::memory_order_relaxed);
        return true;
    }

private:
    friend struct DefaultIntrusiveForwardListTraits<ObjectData>;

    ObjectData* next() const noexcept { return next_.load(std::memory_order_relaxed); }
    void setNext(ObjectData* next) noexcept {
        RuntimeAssert(next, "next cannot be nullptr");
        if (isGcRoot()) {
            next_.store(reinterpret_cast<ObjectData *>((size_t)next + kObjectCopy), std::memory_order_relaxed);
        } else {
            next_.store(next, std::memory_order_relaxed);
        }
    }
    bool trySetNext(ObjectData* next) noexcept {
        RuntimeAssert(next, "next cannot be nullptr");
        ObjectData* expected = nullptr;
        if (isGcRoot()) {
            expected = reinterpret_cast<ObjectData*>(kObjectGCRoot);
        }
        return next_.compare_exchange_strong(expected, next, std::memory_order_relaxed);
    }

    std::atomic<ObjectData*> next_ = nullptr;
};
static_assert(std::is_trivially_destructible_v<GC::ObjectData>);

} // namespace kotlin::gc
