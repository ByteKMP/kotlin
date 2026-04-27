// KIND: STANDALONE
// DISABLE_NATIVE: gcType=NOOP
// FREE_COMPILER_ARGS: -opt-in=kotlin.native.runtime.NativeRuntimeApi,kotlin.experimental.ExperimentalNativeApi -Xbinary=gc=cmc -Xallocator=crt

// Regression test for #69: GC phase desync after explicit GC.collect() in fastpath mode.

@file:OptIn(kotlin.experimental.ExperimentalNativeApi::class, kotlin.native.runtime.NativeRuntimeApi::class)

import kotlin.test.*
import kotlin.concurrent.AtomicInt
import kotlin.concurrent.AtomicReference
import kotlin.native.runtime.GC
import kotlin.native.concurrent.Worker
import kotlin.native.concurrent.TransferMode

data class TimeZone(val name: String, val offset: Long)

val errors = AtomicInt(0)

const val NUM_WORKERS = 20
const val ITERATIONS = 10_000
const val ALLOC_PER_ITER = 1_000

@Test fun testGcCollectFastpathSync() {
    val workers = Array(NUM_WORKERS) { Worker.start() }

    val futures = workers.map { worker ->
        worker.execute(TransferMode.SAFE, { errors }) { errs ->
            for (iter in 0 until ITERATIONS) {
                val t1 = TimeZone("zone1", 3600L)
                val t2 = t1
                val atr = AtomicReference(t1)

                // Pressure allocation to trigger GC activity
                for (i in 0 until ALLOC_PER_ITER) {
                    TimeZone("garbage", i.toLong())
                }

                // Force GC — phase may change on return
                GC.collect()

                // Barrier operation immediately after GC.collect():
                // Read through AtomicReference (heap read barrier).
                // If mutator barriers are desynced, this may return stale/corrupted data.
                if (atr.value != t2) {
                    errs.incrementAndGet()
                }
            }
            0
        }
    }

    futures.forEach { it.result }
    workers.forEach { it.requestTermination().result }

    assertEquals(0, errors.value, "GC phase desync after GC.collect() caused data corruption")
    println("PASS")
}
