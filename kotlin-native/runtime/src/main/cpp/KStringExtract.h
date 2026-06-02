#pragma once

#include <limits>
#include <optional>

#include "KString.h"

namespace bytekmp::string {
    /**
     * NOTE: This code is copied from kotlin-native/runtime/src/main/cpp/KString.cpp, please keep consistent with the original file.
     */
    template <typename F /* = R(StringData<*>) */>
    auto encodingAware(KConstRef string, F&& impl) {
        auto header = StringHeader::of(string);
        switch (header->encoding()) {
        case StringEncoding::kUTF16: return impl(StringData<StringEncoding::kUTF16>(header));
        case StringEncoding::kLatin1: return impl(StringData<StringEncoding::kLatin1>(header));
        }
    }

    /**
     * NOTE: This code is copied from kotlin-native/runtime/src/main/cpp/KString.cpp, please keep consistent with the original file.
     */
    template <typename It1, typename It2>
    static KInt Kotlin_String_compareAt(It1 it1, It1 end1, It2 it2, It2 end2) {
        if (it1 == end1 && it2 == end2) return 0;
        if (it1 == end1) return -1;
        if (it2 == end2) return 1;
        KChar c1 = *it1, c2 = *it2;
        if (c1 == c2) {
            // Assuming the iterators were produced by std::mismatch, this is only possible
            // when searching in raw memory then rolling back to the previous unit in non-UTF-16
            // encodings. In this case this must be a surrogate pair where the first element is
            // equal, but the second element is not.
            c1 = *++it1;
            c2 = *++it2;
        }
        return c1 < c2 ? -1 : 1;
    }

    /**
     * NOTE: This code is copied from kotlin-native/runtime/src/main/cpp/KString.cpp, please keep consistent with the original file.
     */
    template <typename String, typename It>
    bool isInSurrogatePair(String&& string, It&& it) {
        return string.at(it.ptr()) != it;
    }

    std::optional<KInt> Kotlin_String_cachedHashCode(KConstRef thiz);

    /**
     * NOTE: This code is copied from kotlin-native/runtime/src/main/cpp/KString.cpp, please keep consistent with the original file.
     */
    template <KStringConversionMode mode>
    static std::string to_string_impl(const KChar* it, const KChar* end) noexcept(mode != KStringConversionMode::CHECKED);

    /**
     * NOTE: This code is copied from kotlin-native/runtime/src/main/cpp/KString.cpp, please keep consistent with the original file.
     */
    template <KStringConversionMode>
    static std::string to_string_impl(const uint8_t* it, const uint8_t* end) noexcept;

    /**
     * NOTE: This code is copied from kotlin-native/runtime/src/main/cpp/KString.cpp, please keep consistent with the original file.
     */
    static constexpr const uint32_t MAX_STRING_SIZE = static_cast<uint32_t>(std::numeric_limits<int32_t>::max());
}