#ifndef RUNTIME_ARKTS_CONFIG_H
#define RUNTIME_ARKTS_CONFIG_H

#include "Common.h"
#include "Types.h"

extern "C" {

RUNTIME_EXPORT ALWAYS_INLINE bool Kotlin_ArkTSConfig_isArkToKotlinEnabled();
RUNTIME_EXPORT ALWAYS_INLINE void Kotlin_ArkTSConfig_setArkToKotlinEnabled(bool enable);

RUNTIME_EXPORT ALWAYS_INLINE bool Kotlin_ArkTSConfig_isKotlinToArkEnabled();
RUNTIME_EXPORT ALWAYS_INLINE void Kotlin_ArkTSConfig_setKotlinToArkEnabled(bool enable);

RUNTIME_EXPORT ALWAYS_INLINE KInt Kotlin_ArkTSConfig_getMinLengthForArkString();
RUNTIME_EXPORT ALWAYS_INLINE void Kotlin_ArkTSConfig_setMinLengthForArkString(KInt length);

RUNTIME_EXPORT ALWAYS_INLINE KInt Kotlin_ArkTSConfig_getMinLengthForKotlinString();
RUNTIME_EXPORT ALWAYS_INLINE void Kotlin_ArkTSConfig_setMinLengthForKotlinString(KInt length);

RUNTIME_EXPORT ALWAYS_INLINE KInt Kotlin_ArkTSConfig_getNapiRefCleanupBatchSize();
RUNTIME_EXPORT ALWAYS_INLINE void Kotlin_ArkTSConfig_setNapiRefCleanupBatchSize(KInt count);

RUNTIME_EXPORT ALWAYS_INLINE KInt Kotlin_ArkTSConfig_getNapiRefCleanupIntervalSec();
RUNTIME_EXPORT ALWAYS_INLINE void Kotlin_ArkTSConfig_setNapiRefCleanupIntervalSec(KInt seconds);

};


#endif // RUNTIME_ARKTS_CONFIG_H