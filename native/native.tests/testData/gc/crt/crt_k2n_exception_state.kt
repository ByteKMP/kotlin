// KIND: STANDALONE
// DISABLE_NATIVE: gcType=NOOP
// FREE_COMPILER_ARGS: -opt-in=kotlin.native.runtime.NativeRuntimeApi,kotlin.experimental.ExperimentalNativeApi -Xbinary=gc=cmc -Xallocator=crt

// Regression test for exception path frame restore under CRT GC.
// When a @GCUnsafeCall stub calls a C++ runtime function that throws,
// the intermediate landing pad must call restoreStackFrameK2RK2X before
// rethrowing, so fpStack_ stays balanced for GC stack scanning.
//
// ImmutableBlob.get() is @GCUnsafeCall("Kotlin_ByteArray_get") which calls
// boundsCheck() -> ThrowArrayIndexOutOfBoundsException() in C++.
// This exercises the @GCUnsafeCall exception unwind path.

import kotlin.test.*
import kotlin.native.runtime.GC
import kotlin.native.ImmutableBlob

class Payload(val id: Int, val data: String) {
    fun verify(): Boolean = data == "p-$id"
}

const val ROUNDS = 50

// Helper: create an ImmutableBlob for testing
val testBlob: ImmutableBlob = immutableBlobOf(1, 2, 3, 4, 5)

// Test 1: ImmutableBlob OOB — throws from C++ via @GCUnsafeCall stub
@Test fun testBlobIndexOutOfBounds() {
    for (r in 0 until ROUNDS) {
        val payload = Payload(r, "p-$r")
        try {
            @Suppress("UNUSED_VARIABLE")
            val v = testBlob[100] // @GCUnsafeCall("Kotlin_ByteArray_get") -> boundsCheck -> throw
            fail("Should have thrown")
        } catch (e: IndexOutOfBoundsException) {
            GC.collect()
            assertTrue(payload.verify(), "T1: payload corrupted at round $r")
        }
    }
}

// Test 2: Nested exception from @GCUnsafeCall — inner catch rethrows
@Test fun testNestedBlobException() {
    for (r in 0 until ROUNDS) {
        val outer = Payload(r, "p-$r")
        try {
            val inner = Payload(r + 1000, "p-${r + 1000}")
            try {
                @Suppress("UNUSED_VARIABLE")
                val v = testBlob[100]
                fail("Should have thrown")
            } catch (e: IndexOutOfBoundsException) {
                GC.collect()
                assertTrue(inner.verify(), "T2: inner payload corrupted at round $r")
                throw e
            }
        } catch (e: IndexOutOfBoundsException) {
            GC.collect()
            assertTrue(outer.verify(), "T2: outer payload corrupted at round $r")
        }
    }
}

// Test 3: Alternating OOB exception / normal access — stress frame stack balance
@Test fun testAlternatingBlobAccess() {
    for (r in 0 until ROUNDS * 2) {
        val payload = Payload(r, "p-$r")
        if (r % 2 == 0) {
            // Normal access
            val v = testBlob[r % testBlob.size]
            assertTrue(v > 0.toByte())
        } else {
            // OOB — throws from @GCUnsafeCall
            try {
                @Suppress("UNUSED_VARIABLE")
                val v = testBlob[100]
            } catch (_: IndexOutOfBoundsException) {}
        }
        GC.collect()
        assertTrue(payload.verify(), "T3: payload corrupted at round $r")
    }
}

@Test fun testK2NExceptionState() {
    println("PASS")
}
