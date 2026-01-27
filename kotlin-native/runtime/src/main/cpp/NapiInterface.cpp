#if KONAN_OHOS

#include <cstdint>
#include <limits>

#include "KAssert.h"
#include "KString.h"
#include "Memory.h"
#include "Natives.h"
#include "Types.h"

#include <napi/native_api.h>

using namespace kotlin;

extern "C" {

OBJ_GETTER(Kotlin_napi_get_kotlin_string_utf16, KNativePtr env, KNativePtr value) {
    size_t str_size;
    napi_get_value_string_utf16((napi_env)env, (napi_value)value, NULL, 0, &str_size);
    // add one Char for napi null terminator
    KRef result = CreateUninitializedString(StringEncoding::kUTF16, str_size, OBJ_RESULT);
    if (str_size == 0) {
        // empty string
        RETURN_OBJ(result);
    }
    napi_get_value_string_utf16((napi_env)env, (napi_value)value, (char16_t*)StringHeader::of(result)->data(), str_size + 1, nullptr);
    RETURN_OBJ(result);
    // todo: copy twice
    // try encode latin
    // remove last null terminator
    // RETURN_RESULT_OF(CreateStringFromUtf16, (const KChar*)(StringHeader::of(result)->data()), str_size);
}

KNativePtr Kotlin_napi_create_int32(KNativePtr env, KInt value) {
    napi_value result;
    napi_create_int32((napi_env) env, value, &result);
    return (KNativePtr)result;
}

KInt Kotlin_napi_get_value_int32(KNativePtr env, KNativePtr value) {
    int32_t result;
    napi_get_value_int32((napi_env) env, (napi_value) value, &result);
    return result;
}

KNativePtr Kotlin_napi_create_int64(KNativePtr env, KLong value) {
    napi_value result;
    napi_create_int64((napi_env) env, value, &result);
    return (KNativePtr)result;
}

KLong Kotlin_napi_get_value_int64(KNativePtr env, KNativePtr value) {
    int64_t result;
    napi_get_value_int64((napi_env) env, (napi_value) value, &result);
    return result;
}

KNativePtr Kotlin_napi_create_bool(KNativePtr env, KBoolean value) {
    napi_value result;
    napi_get_boolean((napi_env) env, value, &result);
    return (KNativePtr)result;
}

KBoolean Kotlin_napi_get_value_bool(KNativePtr env, KNativePtr value) {
    bool result;
    napi_get_value_bool((napi_env) env, (napi_value) value, &result);
    return result;
}

KNativePtr Kotlin_napi_create_double(KNativePtr env, KDouble value) {
    napi_value result;
    napi_create_double((napi_env) env, value, &result);
    return (KNativePtr)result;
}

KDouble Kotlin_napi_get_value_double(KNativePtr env, KNativePtr value) {
    double result;
    napi_get_value_double((napi_env) env, (napi_value) value, &result);
    return (KDouble)result;
}

}

#endif
