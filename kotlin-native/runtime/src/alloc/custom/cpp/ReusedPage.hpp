/*
 * Copyright 2022 JetBrains s.r.o. Use of this source code is governed by the Apache 2.0 license
 * that can be found in the LICENSE file.
 */

#ifndef CUSTOM_ALLOC_CPP_REUSEDPAGE_HPP_
#define CUSTOM_ALLOC_CPP_REUSEDPAGE_HPP_

#include <atomic>
#include <cstdint>
#include <vector>

#include "AnyPage.hpp"
#include "AtomicStack.hpp"

namespace kotlin::alloc {

template<class T>
class alignas(kPageAlignment) ReusedPage : public AnyPage<ReusedPage<T>> {
public:
     ReusedPage(T* t) noexcept : t_(t){}
     T* data() {return t_;}
private:
    T* t_;
};

} // namespace kotlin::alloc

#endif
