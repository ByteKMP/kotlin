#ifndef RUNTIME_KSTRINGPROXY_OHOS_H
#define RUNTIME_KSTRINGPROXY_OHOS_H

#ifdef KONAN_OHOS
#include "Common.h"
#include "Memory.h"
#include "Types.h"
#include "TypeInfo.h"
#include "ArkTSStringProxy.h"

namespace bytekmp::string {
ALWAYS_INLINE bool IsKStringProxy(KConstRef string);
ALWAYS_INLINE ArkTSStringProxy* KStringProxyGetArkTSStringProxy(KConstRef proxy);
ALWAYS_INLINE OBJ_GETTER(Kotlin_ArkTS_CreateStringByCopy, napi_env env, napi_value value);
ALWAYS_INLINE OBJ_GETTER(Kotlin_ArkTS_CreateStringByProxy, ArkTSStringProxy* proxy);
ALWAYS_INLINE OBJ_GETTER(Kotlin_StringProxy_replace, KConstRef thiz, KChar oldChar, KChar newChar);
ALWAYS_INLINE OBJ_GETTER(Kotlin_StringProxy_plusStringProxyImpl, KConstRef thizProxy, KConstRef otherProxy);
ALWAYS_INLINE OBJ_GETTER(Kotlin_StringProxy_plusStringImpl, KConstRef thizProxy, KConstRef other);
ALWAYS_INLINE OBJ_GETTER(Kotlin_String_plusStringProxyImpl, KConstRef thiz, KConstRef otherProxy);
ALWAYS_INLINE OBJ_GETTER(Kotlin_StringProxy_subSequence, KConstRef thizProxy, KInt startIndex, KInt endIndex);
ALWAYS_INLINE KInt Kotlin_StringProxy_compareToStringProxy(KConstRef thizProxy, KConstRef otherProxy);
ALWAYS_INLINE KInt Kotlin_StringProxy_compareToString(KConstRef thizProxy, KConstRef other);
ALWAYS_INLINE KInt Kotlin_String_compareToStringProxy(KConstRef thiz, KConstRef otherProxy);
ALWAYS_INLINE KChar Kotlin_StringProxy_get(KConstRef thizProxy, KInt index);

ALWAYS_INLINE KBoolean Kotlin_StringProxy_equalsWithStringProxy(KConstRef thizProxy, KConstRef otherProxy);
ALWAYS_INLINE KBoolean Kotlin_StringProxy_equalsWithString(KConstRef thizProxy, KConstRef other);

ALWAYS_INLINE KBoolean Kotlin_StringProxy_unsafeRangeEqualsWithStringProxy(KConstRef thizProxy,
                                                                           KInt thizOffset,
                                                                           KConstRef otherProxy,
                                                                           KInt otherOffset,
                                                                           KInt length);
ALWAYS_INLINE KBoolean Kotlin_StringProxy_unsafeRangeEqualsWithString(KConstRef thizProxy,
                                                                      KInt thizProxyOffset,
                                                                      KConstRef other,
                                                                      KInt otherOffset,
                                                                      KInt length);

ALWAYS_INLINE KInt Kotlin_StringProxy_indexOfChar(KConstRef thizProxy, KChar ch, size_t fromIndex);
ALWAYS_INLINE KInt Kotlin_StringProxy_lastIndexOfChar(KConstRef thizProxy, KChar ch, KInt fromIndex);

ALWAYS_INLINE KInt Kotlin_StringProxy_indexOfStringProxy(KConstRef thizProxy, KConstRef otherProxy, size_t fromIndex);
ALWAYS_INLINE KInt Kotlin_StringProxy_indexOfString(KConstRef thizProxy, KConstRef other, size_t fromIndex);
ALWAYS_INLINE KInt Kotlin_String_indexOfStringProxy(KConstRef thiz, KConstRef otherProxy, size_t fromIndex);

ALWAYS_INLINE KInt Kotlin_StringProxy_hashCode(KConstRef thizProxy);

ALWAYS_INLINE KConstNativePtr Kotlin_Arrays_getStringProxyAddressOfElement(KConstRef thiz, KInt index);

} // namespace bytekmp::string
#endif // KONAN_OHOS

#endif // RUNTIME_KSTRINGPROXY_OHOS_H
