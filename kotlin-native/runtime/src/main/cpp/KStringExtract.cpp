#include "KStringExtract.h"
#include <iterator>
#include "utf8.h"

namespace bytekmp::string {
    /**
     * NOTE: This code is copied from kotlin-native/runtime/src/main/cpp/KString.cpp, please keep consistent with the original file.
     */
    static std::optional<KInt> Kotlin_String_cachedHashCode(KConstRef thiz) {
        auto header = StringHeader::of(thiz);
        if (header->size() == 0) return 0;
        auto hash = kotlin::std_support::atomic_ref{header->hashCode_}.load(std::memory_order_relaxed);
        if (hash || kotlin::std_support::atomic_ref{header->flags_}.load(std::memory_order_relaxed) & StringHeader::HASHCODE_IS_ZERO) {
            return hash;
        }
        return {};
    }

    /**
     * NOTE: This code is copied from kotlin-native/runtime/src/main/cpp/KString.cpp, please keep consistent with the original file.
     */
    template <KStringConversionMode mode>
    static std::string to_string_impl(const KChar* it, const KChar* end) noexcept(mode != KStringConversionMode::CHECKED) {
        std::string utf8;
        utf8.reserve(end - it);
        switch (mode) {
        case KStringConversionMode::UNCHECKED:
            utf8::unchecked::utf16to8(it, end, back_inserter(utf8));
            break;
        case KStringConversionMode::CHECKED:
            try {
                utf8::utf16to8(it, end, back_inserter(utf8));
            } catch (...) {
                ThrowCharacterCodingException();
            }
            break;
        case KStringConversionMode::REPLACE_INVALID:
            utf8::with_replacement::utf16to8(it, end, back_inserter(utf8));
            break;
        }
        return utf8;
    }

    /**
     * NOTE: This code is copied from kotlin-native/runtime/src/main/cpp/KString.cpp, please keep consistent with the original file.
     */
    template <KStringConversionMode>
    static std::string to_string_impl(const uint8_t* it, const uint8_t* end) noexcept {
        std::string result;
        result.resize((end - it) + std::count_if(it, end, [](uint8_t c) { return c & 0x80; }));
        auto out = result.begin();
        while (it != end) {
            auto latin1 = *it++;
            if (latin1 & 0x80) {
                *out++ = 0xC0 | (latin1 >> 6);
                *out++ = latin1 & 0xBF;
            } else {
                *out++ = latin1;
            }
        }
        return result;
    }


    // Explicit template instantiations
    template std::string to_string_impl<KStringConversionMode::UNCHECKED>(const KChar*, const KChar*) noexcept;
    template std::string to_string_impl<KStringConversionMode::CHECKED>(const KChar*, const KChar*);
    template std::string to_string_impl<KStringConversionMode::REPLACE_INVALID>(const KChar*, const KChar*) noexcept;

    template std::string to_string_impl<KStringConversionMode::UNCHECKED>(const uint8_t*, const uint8_t*) noexcept;
    template std::string to_string_impl<KStringConversionMode::CHECKED>(const uint8_t*, const uint8_t*);
    template std::string to_string_impl<KStringConversionMode::REPLACE_INVALID>(const uint8_t*, const uint8_t*) noexcept;
}