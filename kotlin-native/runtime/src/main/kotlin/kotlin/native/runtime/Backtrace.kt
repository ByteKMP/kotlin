/*
 * Copyright 2010-2025 JetBrains s.r.o. and Kotlin Programming Language contributors.
 * Use of this source code is governed by the Apache 2.0 license that can be found in the license/LICENSE.txt file.
 */

package kotlin.native.runtime

import kotlin.native.internal.GCUnsafeCall

/**
 * __Note__: this API is unstable and may change in any release.
 *
 * This object provides a set of functions and properties that allows to tune backtrace generation.
 */
@NativeRuntimeApi
@SinceKotlin("1.9")
public object Backtrace {
    /**
     *  symbols that are allowed to retrace
     */
    public var backtraceSymbols: Array<String>?
        get() = null
        set(value) = setBacktraceSymbols(value)


    @GCUnsafeCall("Kotlin_native_internal_Backtrace_setBacktraceSymbols")
    public external fun setBacktraceSymbols(value: Array<String>?)
}