/*
 * Copyright 2010-2026 JetBrains s.r.o. and Kotlin Programming Language contributors.
 * Use of this source code is governed by the Apache 2.0 license that can be found in the license/LICENSE.txt file.
 */
@file:OptIn(ExperimentalForeignApi::class)

package kotlin.native.runtime

import kotlin.native.internal.GCUnsafeCall
import kotlinx.cinterop.*

@GCUnsafeCall("Kotlin_ArkTSConfig_isArkToKotlinEnabled")
private external fun isArkToKotlinEnabled(): Boolean

@GCUnsafeCall("Kotlin_ArkTSConfig_setArkToKotlinEnabled")
private external fun setArkToKotlinEnabled(isEnabled: Boolean)

@GCUnsafeCall("Kotlin_ArkTSConfig_isKotlinToArkEnabled")
private external fun isKotlinToArkEnabled(): Boolean

@GCUnsafeCall("Kotlin_ArkTSConfig_setKotlinToArkEnabled")
private external fun setKotlinToArkEnabled(isEnabled: Boolean)

@GCUnsafeCall("Kotlin_ArkTSConfig_getMinLengthForArkString")
private external fun getMinLengthForArkString(): Int

@GCUnsafeCall("Kotlin_ArkTSConfig_setMinLengthForArkString")
private external fun setMinLengthForArkString(length: Int)

@GCUnsafeCall("Kotlin_ArkTSConfig_getMinLengthForKotlinString")
private external fun getMinLengthForKotlinString(): Int

@GCUnsafeCall("Kotlin_ArkTSConfig_setMinLengthForKotlinString")
private external fun setMinLengthForKotlinString(length: Int)

@GCUnsafeCall("Kotlin_ArkTSConfig_getNapiRefCleanupBatchSize")
private external fun getNapiRefCleanupBatchSize(): Int

@GCUnsafeCall("Kotlin_ArkTSConfig_setNapiRefCleanupBatchSize")
private external fun setNapiRefCleanupBatchSize(count: Int)

@GCUnsafeCall("Kotlin_ArkTSConfig_getNapiRefCleanupIntervalSec")
private external fun getNapiRefCleanupIntervalSec(): Int

@GCUnsafeCall("Kotlin_ArkTSConfig_setNapiRefCleanupIntervalSec")
private external fun setNapiRefCleanupIntervalSec(seconds: Int)

/**
 * ArkTS string proxy related configurations.
 */
public object StringProxyConfig {
    /**
     * Whether to enable string proxy from ArkTS to Kotlin. Default is false.
     *
     * NOTE: Even if this option is true, strings will use the proxy mode only when the following conditions are met:
     *   1. API level of HarmonyOS devices >= 23.
     *   2. Use `StringFromNapiValue` function to convert ArkTS string(napi_value) to Kotlin String.
     *   3. ArkTS string length >= minStringLength.
     */
    public var isArkToKotlinEnabled: Boolean
        get() = isArkToKotlinEnabled()
        set(value) = setArkToKotlinEnabled(value)

    /**
     * Wheter to enable string proxy from Kotlin to ArkTS. Default is false.
     *
     * NOTE: Even if this option is true, strings will use the proxy mode only when the following conditions are met:
     *   1. API level of HarmonyOS devices >= 22.
     *   2. Use `StringToNapiValue` function to convert Kotlin String to ArkTS string(napi_value).
     */
    public var isKotlinToArkEnabled: Boolean
        get() = isKotlinToArkEnabled()
        set(value) = setKotlinToArkEnabled(value)

    /**
     * Minimum length of ArkTS strings to use proxy.
     * Value must > 0, default is 100.
     */
    public var minLengthForArkString: Int
        get() = getMinLengthForArkString()
        set(value) = setMinLengthForArkString(value)

    /**
     * Minimum length of Kotlin String to use proxy.
     * Value must > 0, default is 200.
     */
    public var minLengthForKotlinString: Int
        get() = getMinLengthForKotlinString()
        set(value) = setMinLengthForKotlinString(value)

    /**
     * Number of ArkTS string references (napi_ref) to delete in batches.
     * Value must > 0, default is 500.
     *
     * NOTE: This option may be removed after napi_sendable_ref is supported.
     */
    public var napiRefCleanupBatchSize: Int
        get() = getNapiRefCleanupBatchSize()
        set(value) = setNapiRefCleanupBatchSize(value)

    /**
     * Maximum interval for batch deletion of napi_ref (Unit: second).
     * Value must > 0, default is 7.
     *
     * NOTE: This option may be removed after napi_sendable_ref is supported.
     */
    public var napiRefCleanupIntervalSec: Int
        get() = getNapiRefCleanupIntervalSec()
        set(value) = setNapiRefCleanupIntervalSec(value)
}