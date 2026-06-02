#ifdef KONAN_OHOS

#include <cstdio>
#include <cstdlib>
#include <limits>
#include <optional>
#include <string>
#include <codecvt>
#include <locale>

#include "ArkTSStringProxy.h"
#include "KAssert.h"
#include "Exceptions.h"
#include "Natives.h"
#include "KString.h"
#include "KStringExtract.h"
#include "KStringProxyOHOS.h"
#include "Porting.h"
#include "utf8.h"
#include "polyhash/PolyHash.h"
#include "Runtime.h"
#include "Logging.hpp"

namespace bytekmp::string {
ALWAYS_INLINE bool IsKStringProxy(KConstRef string) {
    return StringHeader::of(string)->flags_ & StringHeader::KSTRING_IS_PROXY;
}

ALWAYS_INLINE ArkTSStringProxy* KStringProxyGetArkTSStringProxy(KConstRef proxy) {
    return static_cast<ArkTSStringProxy *>(proxy->GetAssociatedObject());
}

ALWAYS_INLINE OBJ_GETTER(Kotlin_ArkTS_CreateStringByCopy, napi_env env, napi_value value) {
    // Get ArkTS string length.
    size_t length = 0;
    {
        kotlin::ThreadStateGuard guard(kotlin::ThreadState::kNative, true);
        auto status = napi_get_value_string_utf16(env, value, NULL, 0, &length);
        if (status != napi_ok) {
            RuntimeLogError({ kotlin::logging::Tag::kRT }, "Kotlin_ArkTS_CreateStringByCopy get string length failed, status = %d", status);
        }
    }
    if (length == 0) {
        // return a empty string
        RETURN_RESULT_OF0(TheEmptyString);
    }

    KRef result = CreateUninitializedString(StringEncoding::kUTF16, length, OBJ_RESULT);
    {
        // Copy ArkTS string to Kotlin
        kotlin::ThreadStateGuard guard(kotlin::ThreadState::kNative, true);
        auto status = napi_get_value_string_utf16((napi_env)env, (napi_value)value, (char16_t*)StringHeader::of(result)->data(), length + 1, nullptr);
        if (status != napi_ok) {
            RuntimeLogError({ kotlin::logging::Tag::kRT }, "Kotlin_ArkTS_CreateStringByCopy get string value failed, status = %d", status);
        }
    }
    RETURN_OBJ(result);
}

ALWAYS_INLINE OBJ_GETTER(Kotlin_ArkTS_CreateStringByProxy, ArkTSStringProxy* proxy) {
    // Create a Kotlin string instance but with length 0 (StringHeader has some necessary bytes)
    auto flags = (static_cast<uint32_t>(StringEncoding::kUTF16) << StringHeader::ENCODING_OFFSET) | StringHeader::KSTRING_IS_PROXY;
    auto length = static_cast<int32_t>(StringHeader::extraLength(flags)) / sizeof(KChar);
    KRef result = AllocStringInstance(length, OBJ_RESULT);
    // Mark this Kotlin String as a proxy.
    StringHeader::of(result)->flags_ = flags;
    // Associate the ArkTS string proxy.
    result->SetAssociatedObject((void *)proxy);
    RETURN_OBJ(result);
}

ALWAYS_INLINE OBJ_GETTER(Kotlin_StringProxy_replace, KConstRef thiz, KChar oldChar, KChar newChar) {
    ArkTSStringProxy *proxy = KStringProxyGetArkTSStringProxy(thiz);
    if (proxy->getLength() == 0) RETURN_RESULT_OF0(TheEmptyString);
    KRef result = CreateUninitializedString(StringEncoding::kUTF16, proxy->getLength(), OBJ_RESULT);
    KChar *resultPtr = reinterpret_cast<KChar*>(StringHeader::of(result)->data());
    proxy->withStringView([&](std::u16string_view sv) {
        for (char16_t c : sv) {
            KChar thizChar = static_cast<KChar>(c);
            *resultPtr++ = thizChar == oldChar ? newChar : thizChar;
        }
    });
    RETURN_OBJ(result);
}

ALWAYS_INLINE OBJ_GETTER(Kotlin_StringProxy_plusStringProxyImpl, KConstRef thizProxy, KConstRef otherProxy) {
    ArkTSStringProxy *thizRef = KStringProxyGetArkTSStringProxy(thizProxy);
    ArkTSStringProxy *otherRef = KStringProxyGetArkTSStringProxy(otherProxy);

    auto thizLength = thizRef->getLength();
    auto otherLength = otherRef->getLength();

    RuntimeAssert(thizLength <= MAX_STRING_SIZE, "this cannot be this large");
    RuntimeAssert(otherLength <= MAX_STRING_SIZE, "other cannot be this large");
    auto resultLength = thizLength + otherLength;
    if (resultLength > MAX_STRING_SIZE) {
        ThrowOutOfMemoryError();
    }

    // Create a Kotlin String instance with expected length.
    KRef result = CreateUninitializedString(StringEncoding::kUTF16, resultLength, OBJ_RESULT);
    auto header = StringHeader::of(result);
    thizRef->copyTo(header->data(), thizLength * sizeof(KChar), 0);
    otherRef->copyTo(header->data() + thizLength * sizeof(KChar), otherLength * sizeof(KChar), 0);
    RETURN_OBJ(result);
}

ALWAYS_INLINE OBJ_GETTER(Kotlin_StringProxy_plusStringImpl, KConstRef thizProxy, KConstRef other) {
    ArkTSStringProxy *thizRef = KStringProxyGetArkTSStringProxy(thizProxy);
    auto thizLength = thizRef->getLength();
    return encodingAware(other, [=](auto other) {
        RuntimeAssert(thizLength <= MAX_STRING_SIZE, "this cannot be this large");
        RuntimeAssert(other.sizeInChars() <= MAX_STRING_SIZE, "other cannot be this large");
        auto resultLength = thizLength + other.sizeInChars();
        if (resultLength > MAX_STRING_SIZE) {
            ThrowOutOfMemoryError();
        }
        KRef result = CreateUninitializedString(StringEncoding::kUTF16, resultLength, OBJ_RESULT);
        KChar* out = reinterpret_cast<KChar*>(StringHeader::of(result)->data());
        thizRef->copyTo(out, thizLength * sizeof(KChar), 0);
        if (other.encoding == StringEncoding::kUTF16) {
            std::copy(other.begin().ptr(), other.end().ptr(), out + thizLength);
        } else {
            std::copy(other.begin(), other.end(), out + thizLength);
        }
        RETURN_OBJ(result);
    });
}

ALWAYS_INLINE OBJ_GETTER(Kotlin_String_plusStringProxyImpl, KConstRef thiz, KConstRef otherProxy) {
    ArkTSStringProxy *otherRef = KStringProxyGetArkTSStringProxy(otherProxy);
    auto otherLength = otherRef->getLength();
    return encodingAware(thiz, [=](auto thiz) {
        RuntimeAssert(thiz.sizeInChars() <= MAX_STRING_SIZE, "this cannot be this large");
        RuntimeAssert(otherLength <= MAX_STRING_SIZE, "other cannot be this large");
        auto resultLength = thiz.sizeInChars() + otherLength;
        if (resultLength > MAX_STRING_SIZE) {
            ThrowOutOfMemoryError();
        }
        KRef result = CreateUninitializedString(StringEncoding::kUTF16, resultLength, OBJ_RESULT);
        KChar* out = reinterpret_cast<KChar*>(StringHeader::of(result)->data());
        if (thiz.encoding == StringEncoding::kUTF16) {
            auto halfway = std::copy(thiz.begin().ptr(), thiz.end().ptr(), out);
            otherRef->copyTo(halfway, otherLength * sizeof(KChar), 0);
        } else {
            auto halfway = std::copy(thiz.begin(), thiz.end(), out);
            otherRef->copyTo(halfway, otherLength * sizeof(KChar), 0);
        }
        RETURN_OBJ(result);
    });
}

ALWAYS_INLINE OBJ_GETTER(Kotlin_StringProxy_subSequence, KConstRef thizProxy, KInt startIndex, KInt endIndex) {
    ArkTSStringProxy *ref = KStringProxyGetArkTSStringProxy(thizProxy);
    if (startIndex < 0 || static_cast<size_t>(endIndex) > ref->getLength() || startIndex > endIndex) {
        ThrowArrayIndexOutOfBoundsException();
    }
    if (startIndex == endIndex) {
        RETURN_RESULT_OF0(TheEmptyString);
    }
    KInt length = endIndex - startIndex;
    KRef result = CreateUninitializedString(StringEncoding::kUTF16, length, OBJ_RESULT);
    ref->copyTo(StringHeader::of(result)->data(), length * sizeof(KChar), startIndex);
    RETURN_OBJ(result);
}

ALWAYS_INLINE KInt Kotlin_StringProxy_compareToStringProxy(KConstRef thizProxy, KConstRef otherProxy) {
    ArkTSStringProxy *thizRef = KStringProxyGetArkTSStringProxy(thizProxy);
    ArkTSStringProxy *otherRef = KStringProxyGetArkTSStringProxy(otherProxy);
    return thizRef->withStringView(otherRef, [&](std::u16string_view thizView, std::u16string_view otherView) {
        auto begin1 = &*thizView.begin(), end1 = &*thizView.end();
        auto begin2 = &*otherView.begin(), end2 = &*otherView.end();
        auto [ptr1, ptr2] = std::mismatch(begin1, end1, begin2, end2);
        return Kotlin_String_compareAt(ptr1, end1, ptr2, end2);
    });
}

ALWAYS_INLINE KInt Kotlin_StringProxy_compareToString(KConstRef thizProxy, KConstRef other) {
    ArkTSStringProxy *thizRef = KStringProxyGetArkTSStringProxy(thizProxy);
    return encodingAware(other, [=](auto other) {
        return thizRef->withStringView([=](std::u16string_view thizView) {
            auto begin1 = thizView.begin(), end1 = thizView.end();
            auto begin2 = other.begin(), end2 = other.end();
            if constexpr (other.encoding == StringEncoding::kUTF16) {
                auto [ptr1, ptr2] = std::mismatch(&*begin1, &*end1, begin2.ptr(), end2.ptr());
                return Kotlin_String_compareAt(begin1 + (ptr1 - thizView.data()), end1, other.at(ptr2), end2);
            } else {
                auto [it1, it2] = std::mismatch(begin1, end1, begin2, end2);
                return Kotlin_String_compareAt(it1, end1, it2, end2);
            }
        });
    });
}

ALWAYS_INLINE KInt Kotlin_String_compareToStringProxy(KConstRef thiz, KConstRef otherProxy) {
    ArkTSStringProxy *otherRef = KStringProxyGetArkTSStringProxy(otherProxy);
    return encodingAware(thiz, [=](auto thiz) {
        return otherRef->withStringView([=](std::u16string_view otherView) {
            auto begin1 = thiz.begin(), end1 = thiz.end();
            auto begin2 = otherView.begin(), end2 = otherView.end();
            if constexpr (thiz.encoding == StringEncoding::kUTF16) {
                auto [ptr1, ptr2] = std::mismatch(begin1.ptr(), end1.ptr(), &*begin2, &*end2);
                return Kotlin_String_compareAt(thiz.at(ptr1), end1, begin2 + (ptr2 - otherView.data()), end2);
            } else {
                auto [it1, it2] = std::mismatch(begin1, end1, begin2, end2);
                return Kotlin_String_compareAt(it1, end1, it2, end2);
            }
        });
    });
}

ALWAYS_INLINE KChar Kotlin_StringProxy_get(KConstRef thizProxy, KInt index) {
    ArkTSStringProxy *thizRef = KStringProxyGetArkTSStringProxy(thizProxy);
    if (static_cast<size_t>(index) >= thizRef->getLength()) {
        ThrowArrayIndexOutOfBoundsException();
    }
    return static_cast<KChar>(thizRef->getChar(index));
}

ALWAYS_INLINE KBoolean Kotlin_StringProxy_equalsWithStringProxy(KConstRef thizProxy, KConstRef otherProxy) {
    ArkTSStringProxy *thizRef = KStringProxyGetArkTSStringProxy(thizProxy);
    ArkTSStringProxy *otherRef = KStringProxyGetArkTSStringProxy(otherProxy);
    if (thizRef == otherRef) {
        return true;
    }

    if (auto thizHash = thizRef->getHashCode()) {
        if (auto otherHash = otherRef->getHashCode()) {
            if (*thizHash != *otherHash) return false;
        }
    }

    return thizRef->withStringView(otherRef, [&](std::u16string_view thizView, std::u16string_view otherView) {
        return std::equal(&*thizView.begin(), &*thizView.end(), &*otherView.begin(), &*otherView.end());
    });
}

ALWAYS_INLINE KBoolean Kotlin_StringProxy_equalsWithString(KConstRef thizProxy, KConstRef other) {
    ArkTSStringProxy *thizRef = KStringProxyGetArkTSStringProxy(thizProxy);
    if (auto thizHash = thizRef->getHashCode()) {
        if (auto otherHash = Kotlin_String_cachedHashCode(other)) {
            if (*thizHash != *otherHash) return false;
        }
    }
    return encodingAware(other, [=](auto other) {
        return thizRef->withStringView([=](std::u16string_view thizView) {
            if constexpr (other.encoding == StringEncoding::kUTF16) {
                return std::equal(&*thizView.begin(), &*thizView.end(), other.begin().ptr(), other.end().ptr());
            } else {
                return std::equal(thizView.begin(), thizView.end(), other.begin(), other.end());
            }
        });
    });
}

ALWAYS_INLINE KBoolean Kotlin_StringProxy_unsafeRangeEqualsWithStringProxy(KConstRef thizProxy,
                                                                           KInt thizOffset,
                                                                           KConstRef otherProxy,
                                                                           KInt otherOffset,
                                                                           KInt length) {
    ArkTSStringProxy *thizRef = KStringProxyGetArkTSStringProxy(thizProxy);
    ArkTSStringProxy *otherRef = KStringProxyGetArkTSStringProxy(otherProxy);
    return thizRef->withStringView(otherRef, [&](std::u16string_view thizView, std::u16string_view otherView) {
        return memcmp(thizView.data() + thizOffset, otherView.data() + otherOffset, length * sizeof(KChar)) == 0;
    });
}

ALWAYS_INLINE KBoolean Kotlin_StringProxy_unsafeRangeEqualsWithString(KConstRef thizProxy,
                                                                      KInt thizProxyOffset,
                                                                      KConstRef other,
                                                                      KInt otherOffset,
                                                                      KInt length) {
    ArkTSStringProxy *thizRef = KStringProxyGetArkTSStringProxy(thizProxy);
    return encodingAware(other, [=](auto other) {
        return thizRef->withStringView([=](std::u16string_view thizView) {
            auto begin1 = thizView.begin() + thizProxyOffset;
            auto begin2 = other.begin() + otherOffset;
            auto end1 = begin1 + length;
            auto end2 = begin2 + length;
            if constexpr (other.encoding == StringEncoding::kUTF16) {
                return std::equal(&*begin1, &*end1, begin2.ptr(), end2.ptr());
            } else {
                return std::equal(begin1, end1, begin2, end2);
            }
        });
    });
}

ALWAYS_INLINE KInt Kotlin_StringProxy_indexOfChar(KConstRef thizProxy, KChar ch, size_t fromIndex) {
    ArkTSStringProxy *thizRef = KStringProxyGetArkTSStringProxy(thizProxy);
    size_t pos = thizRef->withStringView([&](std::u16string_view sv) {
        return sv.find(static_cast<char16_t>(ch), fromIndex);
    });
    return (pos == std::u16string_view::npos) ? -1 : static_cast<KInt>(pos);
}

ALWAYS_INLINE KInt Kotlin_StringProxy_lastIndexOfChar(KConstRef thizProxy, KChar ch, KInt fromIndex) {
    ArkTSStringProxy *thizRef = KStringProxyGetArkTSStringProxy(thizProxy);
    size_t pos = thizRef->withStringView([&](std::u16string_view thizView) {
        return thizView.rfind(static_cast<char16_t>(ch), fromIndex);
    });
    return (pos == std::u16string_view::npos) ? -1 : static_cast<KInt>(pos);
}

ALWAYS_INLINE KInt Kotlin_StringProxy_indexOfStringProxy(KConstRef thizProxy, KConstRef otherProxy, size_t fromIndex) {
    ArkTSStringProxy *thizRef = KStringProxyGetArkTSStringProxy(thizProxy);
    ArkTSStringProxy *otherRef = KStringProxyGetArkTSStringProxy(otherProxy);
    if (fromIndex >= thizRef->getLength() || otherRef->getLength() > thizRef->getLength()) {
        return -1;
    }
    size_t pos = thizRef->withStringView(otherRef, [&](std::u16string_view thizView, std::u16string_view otherView) {
        return thizView.find(otherView, fromIndex);
    });
    return (pos == std::u16string_view::npos) ? -1 : static_cast<KInt>(pos);
}

ALWAYS_INLINE KInt Kotlin_StringProxy_indexOfString(KConstRef thizProxy, KConstRef other, size_t fromIndex) {
    ArkTSStringProxy *thizRef = KStringProxyGetArkTSStringProxy(thizProxy);
    return thizRef->withStringView([=](std::u16string_view thizView) {
        return encodingAware(other, [=](auto other) {
            auto thizLength = thizRef->getLength();
            auto otherLength = other.sizeInChars();
            if (fromIndex >= thizLength) {
                return otherLength == 0 ? static_cast<KInt>(thizLength) : -1;
            } else if (otherLength > thizLength) {
                return -1;
            } else if (otherLength == 0) {
                return static_cast<KInt>(fromIndex);
            }

            auto start = thizView.begin() + fromIndex, end = thizView.end();
            auto patternStart = other.begin(), patternEnd = other.end();
            if constexpr (other.encoding == StringEncoding::kUTF16) {
                auto shift = fromIndex;
                while (start != end) {
                    auto ptr = std::search(&*start, &*end, patternStart.ptr(), patternEnd.ptr());
                    if (ptr == &*end) break;
                    auto it = thizView.begin() + (ptr - thizView.data());
                    if (ptr == &*it) return static_cast<KInt>(it - start + shift);
                    shift += it - start + 1;
                    start = ++it;
                }
                return -1;
            } else {
                auto it = std::search(start, end, patternStart, patternEnd);
                return it == end ? -1 : static_cast<KInt>(it - start + fromIndex);
            }
        });
    });
}

ALWAYS_INLINE KInt Kotlin_String_indexOfStringProxy(KConstRef thiz, KConstRef otherProxy, size_t fromIndex) {
    return encodingAware(thiz, [=](auto thiz) {
        ArkTSStringProxy *otherRef = KStringProxyGetArkTSStringProxy(otherProxy);
        return otherRef->withStringView([&](std::u16string_view otherView) {
            auto thizLength = thiz.sizeInChars();
            auto otherLength = otherRef->getLength();
            if (fromIndex >= thizLength) {
                return otherLength == 0 ? static_cast<KInt>(thizLength) : -1;
            } else if (otherLength > thizLength) {
                return -1;
            } else if (otherLength == 0) {
                return static_cast<KInt>(fromIndex);
            }

            auto start = thiz.begin() + fromIndex, end = thiz.end();
            auto patternStart = otherView.begin(), patternEnd = otherView.end();
            if constexpr (thiz.encoding == StringEncoding::kUTF16) {
                auto shift = fromIndex;
                while (start != end) {
                    if (isInSurrogatePair(thiz, start)) {
                        ++start;
                        ++shift;
                    }
                    auto ptr = std::search(start.ptr(), end.ptr(), &*patternStart, &*patternEnd);
                    if (ptr == end.ptr()) break;
                    auto it = thiz.at(ptr);
                    if (ptr == it.ptr()) return static_cast<KInt>(it - start + shift);
                    shift += it - start + 1;
                    start = ++it;
                }
                return -1;
            } else {
                auto it = std::search(start, end, patternStart, patternEnd);
                return it == end ? -1 : static_cast<KInt>(it - start + fromIndex);
            }
        });
    });
}

ALWAYS_INLINE KInt Kotlin_StringProxy_hashCode(KConstRef thizProxy) {
    ArkTSStringProxy *thizRef = KStringProxyGetArkTSStringProxy(thizProxy);
    if (auto cached = thizRef->getHashCode()) {
        return *cached;
    }
    KInt result = thizRef->withStringView([&](std::u16string_view thizView) {
        const KChar *thizAddr = reinterpret_cast<const KChar*>(thizView.data());
        return polyHash(thizRef->getLength(), thizAddr);
    });
    if (result != 0) {
        thizRef->setHashCode(result);
    }
    return result;
}

ALWAYS_INLINE KConstNativePtr Kotlin_Arrays_getStringProxyAddressOfElement(KConstRef thiz, KInt index) {
    ArkTSStringProxy *ref = KStringProxyGetArkTSStringProxy(thiz);
    return reinterpret_cast<KConstNativePtr>(ref->getStringAddressOf(static_cast<size_t>(index)));
}

} // namespace bytekmp::string

#endif // KONAN_OHOS
