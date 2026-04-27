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
#pragma once

#include <cstddef>
#include <map>
#include "RootSet.hpp"
#include "common_interfaces/objects/base_object.h"
#include "common_interfaces/objects/base_state_word.h"
#include "common_interfaces/heap/base_roots.h"
#include "common_interfaces/objects/base_finalization.h"
#include "KNBaseObject.hpp"

#include "Memory.h"
#include "Utils.hpp"
#include "ThreadData.hpp"

namespace common {

class KNRootsVisitor : public common::RootsRegistryInterface, private kotlin::Pinned {
public:
    void VisitGlobalRoots(const RefFieldVisitor& visitor);

    void VisitConcurrentRoots(const RefFieldVisitor& visitor) {
        // TODO:
    }

    void VisitMutatorRoots(const RefFieldVisitor& visitor, ThreadHolder* th);

    void VisitGlobalWeakRoots(const WeakRefFieldVisitor& visitor, bool isYoung) {
        // TODO:
    }

    void VisitMutatorWeakRoots(const WeakRefFieldVisitor& visitor, ThreadHolder* th, bool isYoung) {
        // TODO:
    }

    void VisitGlobalPreforwardRoots(const RefFieldVisitor& visitor) {
        // TODO:
    }

    void VisitMutatorPreforwardRoots(const RefFieldVisitor& visitor, ThreadHolder* th) {
        // TODO:
    }

    static KNRootsVisitor& Instance() {
        static KNRootsVisitor instance;
        return instance;
    }

private:
    template <typename Visitor>
    void TraverseGlobalRoots(const Visitor& visitorFunc) {
        // TODO: Remove useless mm::GlobalRootSet abstraction.
        for (auto value : kotlin::mm::GlobalRootSet()) {
            visitorFunc(value.object);
        }
    }
};

} // namespace common

namespace kotlin {

class StackMapHelper {
public:
    using RootVisitor = void (*)(void* closure, ObjHeader**);
    using DerivedPtrVisitor = void (*)(void* closure, uintptr_t*, ObjHeader*, ptrdiff_t);
    StackMapHelper(mm::ThreadData& thread) : currentThread(thread) {}

    void traverseBaseRoots(const common::RefFieldVisitor* visitor);
    void traverseBaseAndDerived(RootVisitor v1, DerivedPtrVisitor v2, void* colsure);

private:
    bool skipHandleDerivedPointer() { return visitDerived == nullptr; }
    void collectRoots(ObjHeader** address);
    void handleDerivedPointer(uintptr_t* address, ObjHeader* base, ptrdiff_t offset);

    void resolveBase2DerivedOffset(const std::pair<const int32_t, std::vector<int32_t>>& pair);
    void collectStackMapBaseRoot();
    // thread data must be published
    void tryCollectRootSet();

    std::pair<void*, void*> GetStackMapInfo();

    mm::ThreadData& currentThread;
    void* visitorClosure;
    RootVisitor visitRoot;
    DerivedPtrVisitor visitDerived;
    void* currentFP;
    void* currentPC;
};
} // namespace kotlin
