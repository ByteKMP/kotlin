// C++ standard library
#include <string>
#include <unordered_set>

// Kotlin/Native runtime headers.
// The order is based on known-good files like Exceptions.cpp
#include "assert.h"
#include "BacktraceExtend.h"
#include "Exceptions.h"
#include "KString.h"
#include "Memory.h"
#include "Runtime.h"
#include "Natives.h"
#include "Types.h"


namespace {


// A hash set for efficient lookups.
    std::unordered_set <std::string> g_backtraceSymbolsSet;

} // namespace

extern "C" {


void Kotlin_native_internal_Backtrace_setBacktraceSymbols(ObjHeader *, ArrayHeader *value) {
    if (value == nullptr) {
        return;
    }
    g_backtraceSymbolsSet.clear();

    uint32_t arraySize = value->count_;
    if (arraySize == 0) {
        return;
    }
    g_backtraceSymbolsSet.reserve(arraySize);

    for (uint32_t i = 0; i < arraySize; ++i) {
        KRef *elementAddr = Kotlin_arrayGetElementAddress(value->obj(), i);
        if (elementAddr != nullptr && *elementAddr != nullptr) {
            std::string symbolStr = kotlin::to_string<KStringConversionMode::UNCHECKED>(*elementAddr);
            g_backtraceSymbolsSet.insert(symbolStr);
        }
    }
}

int Konan_GetBacktraceSymbolsCount(void) {
    return g_backtraceSymbolsSet.size();
}

int Konan_IsBacktraceSymbol(const char *symbolName) {
    if (symbolName == nullptr) {
        return 0;
    }
    return g_backtraceSymbolsSet.count(symbolName) ? 1 : 0;
}

} // extern "C"
