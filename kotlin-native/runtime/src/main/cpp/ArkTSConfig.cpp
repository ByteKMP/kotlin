#include <atomic>

#include "ArkTSConfig.h"
#include "Logging.hpp"

struct ArkTSStringProxyConfig {
    // Whether to enable the string proxy from ArkTS to Kotlin.
    std::atomic<bool> enableArkToKotlin = false;
    // Whether to enable the string proxy from Kotlin to ArkTS.
    std::atomic<bool> enableKotlinToArk = false;
    // Minimum length of ArkTS strings to use proxy.
    std::atomic<KInt> minLengthForArkString = 200;
    // Minimum length of Kotlin strings to use proxy.
    std::atomic<KInt> minLengthForKotlinString = 300;
    // Threshold for the number of napi_ref to delete in batch.
    std::atomic<KInt> napiRefCleanupBatchSize = 500;
    // Interval seconds for batch deletion of napi_ref.
    std::atomic<KInt> napiRefCleanupIntervalSec = 7;
};

#ifdef KONAN_OHOS
static ArkTSStringProxyConfig g_arktsStringProxyConfig;
#endif

extern "C" {

RUNTIME_EXPORT ALWAYS_INLINE bool Kotlin_ArkTSConfig_isArkToKotlinEnabled() {
#ifdef KONAN_OHOS
    return g_arktsStringProxyConfig.enableArkToKotlin.load();
#else
    return false;
#endif
}

RUNTIME_EXPORT ALWAYS_INLINE void Kotlin_ArkTSConfig_setArkToKotlinEnabled(bool enable) {
#ifdef KONAN_OHOS
    RuntimeLogInfo({ kotlin::logging::Tag::kRT }, "[StringZeroCopy] Kotlin_ArkTSConfig_setArkToKotlinEnabled: enable = %d", enable);
    g_arktsStringProxyConfig.enableArkToKotlin.store(enable);
#endif
}

RUNTIME_EXPORT ALWAYS_INLINE bool Kotlin_ArkTSConfig_isKotlinToArkEnabled() {
#ifdef KONAN_OHOS
    return g_arktsStringProxyConfig.enableKotlinToArk.load();
#else
    return false;
#endif
}

RUNTIME_EXPORT ALWAYS_INLINE void Kotlin_ArkTSConfig_setKotlinToArkEnabled(bool enable) {
#ifdef KONAN_OHOS
    RuntimeLogInfo({ kotlin::logging::Tag::kRT }, "[StringZeroCopy] Kotlin_ArkTSConfig_setKotlinToArkEnabled: enable = %d", enable);
    g_arktsStringProxyConfig.enableKotlinToArk.store(enable);
#endif
}

RUNTIME_EXPORT ALWAYS_INLINE KInt Kotlin_ArkTSConfig_getMinLengthForArkString() {
#ifdef KONAN_OHOS
    return g_arktsStringProxyConfig.minLengthForArkString.load();
#else
    return 0;
#endif
}

RUNTIME_EXPORT ALWAYS_INLINE void Kotlin_ArkTSConfig_setMinLengthForArkString(KInt length) {
#ifdef KONAN_OHOS
    RuntimeLogInfo({ kotlin::logging::Tag::kRT }, "[StringZeroCopy] Kotlin_ArkTSConfig_setMinLengthForArkString: length = %d", length);
    g_arktsStringProxyConfig.minLengthForArkString.store(length);
#endif
}

RUNTIME_EXPORT ALWAYS_INLINE KInt Kotlin_ArkTSConfig_getMinLengthForKotlinString() {
#ifdef KONAN_OHOS
    return g_arktsStringProxyConfig.minLengthForKotlinString.load();
#else
    return 0;
#endif
}

RUNTIME_EXPORT ALWAYS_INLINE void Kotlin_ArkTSConfig_setMinLengthForKotlinString(KInt length) {
#ifdef KONAN_OHOS
    RuntimeLogInfo({ kotlin::logging::Tag::kRT }, "[StringZeroCopy] Kotlin_ArkTSConfig_setMinLengthForKotlinString: length = %d", length);
    g_arktsStringProxyConfig.minLengthForKotlinString.store(length);
#endif
}

RUNTIME_EXPORT ALWAYS_INLINE KInt Kotlin_ArkTSConfig_getNapiRefCleanupBatchSize() {
#ifdef KONAN_OHOS
    return g_arktsStringProxyConfig.napiRefCleanupBatchSize.load();
#else
    return 0;
#endif
}

RUNTIME_EXPORT ALWAYS_INLINE void Kotlin_ArkTSConfig_setNapiRefCleanupBatchSize(KInt count) {
#ifdef KONAN_OHOS
    RuntimeLogInfo({ kotlin::logging::Tag::kRT }, "[StringZeroCopy] Kotlin_ArkTSConfig_setNapiRefCleanupBatchSize: count = %d", count);
    g_arktsStringProxyConfig.napiRefCleanupBatchSize.store(count);
#endif
}

RUNTIME_EXPORT ALWAYS_INLINE KInt Kotlin_ArkTSConfig_getNapiRefCleanupIntervalSec() {
#ifdef KONAN_OHOS
    return g_arktsStringProxyConfig.napiRefCleanupIntervalSec.load();
#else
    return 0;
#endif
}

RUNTIME_EXPORT ALWAYS_INLINE void Kotlin_ArkTSConfig_setNapiRefCleanupIntervalSec(KInt seconds) {
#ifdef KONAN_OHOS
    RuntimeLogInfo({ kotlin::logging::Tag::kRT }, "[StringZeroCopy] Kotlin_ArkTSConfig_setNapiRefCleanupIntervalSec: seconds = %d", seconds);
    g_arktsStringProxyConfig.napiRefCleanupIntervalSec.store(seconds);
#endif
}

}