/*
 * Copyright 2010-2018 JetBrains s.r.o.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 * http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#ifndef RUNTIME_MEMORY_H
#define RUNTIME_MEMORY_H

#include <utility>
#include <std_support/Atomic.hpp>

#include "Alignment.hpp"
#include "KAssert.h"
#include "Common.h"
#include "TypeInfo.h"
#include "PointerBits.h"
#include "MemoryManagerSwitch.hpp"
#include "CRTFastpathUtils.hpp"
#include "Utils.hpp"

#if KONAN_NEED_SMALL_BINARY
  // Currently, codegen places a lot of unnecessary calls to MM functions.
  // By forcing NO_INLINE on these functions we keep binaries from growing too big.
  #define CODEGEN_INLINE_POLICY NO_INLINE
#else
  #define CODEGEN_INLINE_POLICY ALWAYS_INLINE
#endif

constexpr uint64_t kImmTypeInfoMask = 0x0000fffffffffffc; // CRT places language and forwarding tags in higher bits
typedef enum : uint64_t {
  // Must match to permTag() in Kotlin.
  OBJECT_TAG_PERMANENT_CONTAINER = 1 << 0,
  OBJECT_TAG_NONTRIVIAL_CONTAINER = 1 << 1,
  KOTLIN_OBJECT_TAG_MASK = (1 << 2) - 1,
  // Keep in sync with immTypeInfoMask in Kotlin.
  OBJECT_TAG_MASK = ~kImmTypeInfoMask
} ObjectTag;

struct ArrayHeader;
struct MetaObjHeader;

// Header of every object.
struct ObjHeader {
  TypeInfo* typeInfoOrMeta_;

  // Returns `nullptr` if it's not a meta object.
  static MetaObjHeader* AsMetaObject(TypeInfo* typeInfo) noexcept {
      auto* typeInfoOrMeta = clearPointerBits(typeInfo, OBJECT_TAG_MASK);
      if (typeInfoOrMeta != typeInfoOrMeta->typeInfo_) {
          return reinterpret_cast<MetaObjHeader*>(typeInfoOrMeta);
      } else {
          return nullptr;
      }
  }

  TypeInfo* typeInfoOrMetaRelaxed() const { return kotlin::std_support::atomic_ref{typeInfoOrMeta_}.load(std::memory_order_relaxed);}
  TypeInfo* typeInfoOrMetaAcquire() const { return kotlin::std_support::atomic_ref{typeInfoOrMeta_}.load(std::memory_order_acquire);}

  /**
   * Formally, this code data races with installing ExtraObject. Even though, we are okey, with reading
   * both typeInfo and meta-object pointer, llvm memory model doesn't guarantee, that if we are able to
   * see metaObject, written by other thread, we would be able to see metaObject->typeInfo.
   *
   * To make this correct with llvm memory model we need to use [LLVMAtomicOrdering.LLVMAtomicOrderingAcquire] here.
   * Unfortunately, this is dramatically harmful for performance on arm architecture. So, we are using
   * [LLVMAtomicOrdering.LLVMAtomicOrderingMonotonic] for both this read and following load of metaObject->typeInfo.
   * At this point, we have no data race, but llvm memory model allows uninitialized value to be read from metaObject->typeInfo.
   *
   * Hardware guaranties on many supported platforms doesn't allow this to happen.
   */
  const TypeInfo* type_info() const {
      auto typeInfoOrMeta = clearPointerBits(typeInfoOrMetaRelaxed(), OBJECT_TAG_MASK);
      auto atomicTypeInfoPtr = kotlin::std_support::atomic_ref{typeInfoOrMeta->typeInfo_};
      const TypeInfo* typeInfo = atomicTypeInfoPtr.load(std::memory_order_relaxed);
      RuntimeAssert(typeInfo != nullptr, "TypeInfo ptr in object %p in null", this);
      RuntimeAssert(!hasPointerBits(typeInfo, OBJECT_TAG_MASK), "TypeInfo ptr %p in object %p has non-zero tags", typeInfo, this);
      return typeInfo;
  }

  bool has_meta_object() const {
      return meta_object_or_null() != nullptr;
  }

  MetaObjHeader* meta_object() {
      if (auto* metaObject = AsMetaObject(typeInfoOrMetaAcquire())) {
          return metaObject;
      }
      return createMetaObject(this);
  }

  MetaObjHeader* meta_object_or_null() const noexcept { return AsMetaObject(typeInfoOrMetaAcquire()); }

  ALWAYS_INLINE ObjHeader* GetWeakCounter();
  ALWAYS_INLINE ObjHeader* GetOrSetWeakCounter(ObjHeader* counter);


#ifdef KONAN_OBJC_INTEROP
  ALWAYS_INLINE void* GetAssociatedObject() const;
  ALWAYS_INLINE void SetAssociatedObject(void* obj);
  ALWAYS_INLINE void* CasAssociatedObject(void* expectedObj, void* obj);
#endif

  inline bool local() const {
    auto bits = getPointerBits(typeInfoOrMetaRelaxed(), OBJECT_TAG_MASK);
    return (bits & (OBJECT_TAG_PERMANENT_CONTAINER | OBJECT_TAG_NONTRIVIAL_CONTAINER)) ==
        (OBJECT_TAG_PERMANENT_CONTAINER | OBJECT_TAG_NONTRIVIAL_CONTAINER);
  }

  // Unsafe cast to ArrayHeader. Use carefully!
  // TODO: RuntimeAssert on type_info()->IsArray()?
  ArrayHeader* array() { return reinterpret_cast<ArrayHeader*>(this); }
  const ArrayHeader* array() const { return reinterpret_cast<const ArrayHeader*>(this); }

  inline bool permanent() const {
    return hasPointerBits(typeInfoOrMetaRelaxed(), OBJECT_TAG_PERMANENT_CONTAINER);
  }

  inline bool heap() const { return getPointerBits(typeInfoOrMetaRelaxed(), KOTLIN_OBJECT_TAG_MASK) == 0; }

  static MetaObjHeader* createMetaObject(ObjHeader* object);
  static void destroyMetaObject(ObjHeader* object);
};
static_assert(alignof(ObjHeader) <= kotlin::kObjectAlignment);

// Header of value type array objects. Keep layout in sync with that of object header.
struct ArrayHeader {
  TypeInfo* typeInfoOrMeta_;

  const TypeInfo* type_info() const {
    return obj()->type_info(); // Array hashCode is identityHashCode so arrays might have ExtraObject installed.
  }

  ObjHeader* obj() { return reinterpret_cast<ObjHeader*>(this); }
  const ObjHeader* obj() const { return reinterpret_cast<const ObjHeader*>(this); }

  // Elements count. Element size is stored in instanceSize_ field of TypeInfo, negated.
  uint32_t count_;
};
static_assert(alignof(ArrayHeader) <= kotlin::kObjectAlignment);

ALWAYS_INLINE bool isPermanentOrFrozen(const ObjHeader* obj);
ALWAYS_INLINE bool isShareable(const ObjHeader* obj);

static inline ObjHeader* const kInitializingSingleton = reinterpret_cast<ObjHeader*>(1);
ALWAYS_INLINE inline bool isNullOrMarker(const ObjHeader* obj) noexcept {
    return reinterpret_cast<uintptr_t>(obj) <= 1;
}

struct FrameOverlay;

// Legacy MM only:
class ForeignRefManager;
typedef ForeignRefManager* ForeignRefContext;

namespace kotlin::mm {
// New MM only:
struct RawSpecialRef;
} // namespace kotlin::mm

#ifdef __cplusplus
extern "C" {
#endif
// Stackmap requires AS1 (address space 1) on pointer types in function signatures
// to correctly identify heap references. However, applying AS1 throughout the runtime would require pervasive type changes.
// We use AS1 when declaring the signatures and in the actual definition uses regular pointer
typedef AS1 ObjHeader * HeapObjPtr;
typedef const AS1 ObjHeader * ConstHeapObjPtr;
typedef AS1 ObjHeader * AS1 * HeapDerivedPtr;

#define OBJ_RESULT __result__
#define OBJ_GETTER0(name) HeapObjPtr name(HeapObjPtr* OBJ_RESULT)
#define OBJ_GETTER(name, ...) HeapObjPtr name(__VA_ARGS__, HeapObjPtr* OBJ_RESULT)
#define RETURN_OBJ(value) { HeapObjPtr __obj = value; \
    UpdateReturnRef(OBJ_RESULT, __obj);               \
    return __obj; }
#define RETURN_RESULT_OF0(name) {       \
    HeapObjPtr __obj = name(OBJ_RESULT);  \
    return __obj;                         \
  }
#define RETURN_RESULT_OF(name, ...) {                   \
    HeapObjPtr __result = name(__VA_ARGS__, OBJ_RESULT);  \
    return __result;                                      \
  }

struct MemoryState;

MemoryState* InitMemory();
void DeinitMemory(MemoryState*, bool destroyRuntime);
void RestoreMemory(MemoryState*);
void ClearMemoryForTests(MemoryState*);

//
// Object allocation.
//
// Allocation can happen in either GLOBAL, FRAME or ARENA scope. Depending on that,
// Alloc* or ArenaAlloc* is called. Regular alloc means allocation happens in the heap,
// and each object gets its individual container. Otherwise, allocator uses aux slot in
// an implementation-defined manner, current behavior is to keep arena pointer there.
// Arena containers are not reference counted, and is explicitly freed when leaving
// its owner frame.
// Escape analysis algorithm is the provider of information for decision on exact aux slot
// selection, and comes from upper bound estimation of object lifetime.
//
OBJ_GETTER(AllocInstance, const TypeInfo* type_info) RUNTIME_NOTHROW;

OBJ_GETTER(AllocArrayInstance, const TypeInfo* type_info, int32_t elements);

// Followings are the APIs used by the compiler, differences from the runtime counterpart, they have the enterFrame operations
OBJ_GETTER(AllocInstanceForCI, const TypeInfo* type_info) RUNTIME_NOTHROW;

OBJ_GETTER(AllocArrayInstanceForCI, const TypeInfo* type_info, int32_t elements);

// `initialValue` may be `nullptr`, which signifies that the appropriate initial value was already
// set by static initialization.
// TODO: When global initialization becomes lazy, this signature won't do.
void InitAndRegisterGlobal(HeapObjPtr* location, ConstHeapObjPtr initialValue) RUNTIME_NOTHROW;

//
// Object reference management.
//
// Reference management scheme we use assumes significant degree of flexibility, so that
// one could implement either pure reference counting scheme, or tracing collector without
// much ado.
// Most important primitive is Update*Ref() API, which modifies location to use new
// object reference. In pure reference counted scheme it will check old value,
// decrement reference, increment counter on the new value, and store it into the field.
// In tracing collector-like scheme, only field updates counts, and all other operations are
// essentially no-ops.
//
// On codegeneration phase we adopt following approaches:
//  - every stack frame has several slots, holding object references (allRefs)
//  - those are known by compiler (and shall be grouped together)
//  - it keeps all locally allocated objects in such slot
//  - all local variables keeping an object also allocate a slot
//  - most manipulations on objects happens in SSA variables and do no affect slots
//  - exception handlers knowns slot locations for every function, and can update references
//    in intermediate frames when throwing
//

// NOTE: Must match `MemoryModel` in `Platform.kt`
enum class MemoryModel {
    kStrict = 0,
    kRelaxed = 1,
    kExperimental = 2,
};

// Controls the current memory model, is compile-time constant.
extern const MemoryModel CurrentMemoryModel;

// Reads heap/static data location.
HeapObjPtr ReadHeapRef(HeapDerivedPtr location, HeapObjPtr thisPtr) RUNTIME_NOTHROW;
// Reads volatile heap/static data location.
HeapObjPtr ReadVolatileHeapRef(HeapDerivedPtr location, HeapObjPtr thisPtr) RUNTIME_NOTHROW;
// Zeroes heap location.
void ZeroHeapRef(HeapDerivedPtr location, HeapObjPtr thisPtr) RUNTIME_NOTHROW;
// Zeroes an array.
void ZeroArrayRefs(HeapObjPtr array) RUNTIME_NOTHROW;
// Zeroes stack location.
void ZeroStackRef(HeapObjPtr* location) RUNTIME_NOTHROW;
// Updates stack location.
void UpdateStackRef(HeapObjPtr* location, ConstHeapObjPtr object) RUNTIME_NOTHROW;
// Updates heap/static data location.
void UpdateHeapRef(HeapDerivedPtr location, ConstHeapObjPtr object, HeapObjPtr thisPtr) RUNTIME_NOTHROW;
// Updates volatile heap/static data location.
void UpdateVolatileHeapRef(HeapDerivedPtr location, ConstHeapObjPtr object, HeapObjPtr thisPtr) RUNTIME_NOTHROW;
OBJ_GETTER(CompareAndSwapVolatileHeapRef, HeapDerivedPtr location, HeapObjPtr expectedValue, HeapObjPtr newValue, HeapObjPtr thisPtr) RUNTIME_NOTHROW;
bool CompareAndSetVolatileHeapRef(HeapDerivedPtr location, HeapObjPtr expectedValue, HeapObjPtr newValue, HeapObjPtr thisPtr) RUNTIME_NOTHROW;
OBJ_GETTER(GetAndSetVolatileHeapRef, HeapDerivedPtr location, HeapObjPtr newValue, HeapObjPtr thisPtr) RUNTIME_NOTHROW;

// Updates heap/static data in one array.
void UpdateHeapRefsInsideOneArray(const ArrayHeader* array, int fromIndex, int toIndex, int count) RUNTIME_NOTHROW;
// Updates location if it is null, atomically.
// Updates reference in return slot.
void UpdateReturnRef(HeapObjPtr* returnSlot, ConstHeapObjPtr object) RUNTIME_NOTHROW;
OBJ_GETTER(ReadHeapRefNoLock, HeapObjPtr object, int32_t index);
// Called on frame enter, if it has object slots.
void EnterFrame(HeapObjPtr* start, int parameters, int count) RUNTIME_NOTHROW;
// Called on frame leave, if it has object slots.
void LeaveFrame(HeapObjPtr* start, int parameters, int count) RUNTIME_NOTHROW;
// Set current frame in case if exception caught.
void SetCurrentFrame(HeapObjPtr* start) RUNTIME_NOTHROW;
FrameOverlay* getCurrentFrame() RUNTIME_NOTHROW;
ALWAYS_INLINE void CheckCurrentFrame(HeapObjPtr* frame) RUNTIME_NOTHROW;

// Clears object subgraph references from memory subsystem, and optionally
// checks if subgraph referenced by given root is disjoint from the rest of
// object graph, i.e. no external references exists.
bool ClearSubgraphReferences(HeapObjPtr root, bool checked) RUNTIME_NOTHROW;
// Creates a stable pointer out of the object.
void* CreateStablePointer(HeapObjPtr obj) RUNTIME_NOTHROW;
// Disposes a stable pointer to the object.
void DisposeStablePointer(void* pointer) RUNTIME_NOTHROW;
// Translate stable pointer to object reference.
OBJ_GETTER(DerefStablePointer, void*) RUNTIME_NOTHROW;
// Move stable pointer ownership.
OBJ_GETTER(AdoptStablePointer, void*) RUNTIME_NOTHROW;
// Check mutability state.
void MutationCheck(HeapObjPtr obj);
void CheckLifetimesConstraint(HeapObjPtr obj, HeapObjPtr pointee) RUNTIME_NOTHROW;
// Freeze object subgraph.
void FreezeSubgraph(HeapObjPtr obj);
// Ensure this object shall block freezing.
void EnsureNeverFrozen(HeapObjPtr obj);
// Add TLS object storage, called by the generated code.
void AddTLSRecord(MemoryState* memory, void** key, int size) RUNTIME_NOTHROW;
// Allocate storage for TLS. `AddTLSRecord` cannot be called after this.
void CommitTLSStorage(MemoryState* memory) RUNTIME_NOTHROW;
// Clear TLS object storage.
void ClearTLS(MemoryState* memory) RUNTIME_NOTHROW;
// Lookup element in TLS object storage.
HeapObjPtr* LookupTLS(void** key, int index) RUNTIME_NOTHROW;

// APIs for the async GC.
void GC_RegisterWorker(void* worker) RUNTIME_NOTHROW;
void GC_UnregisterWorker(void* worker) RUNTIME_NOTHROW;
void GC_CollectorCallback(void* worker) RUNTIME_NOTHROW;

void Kotlin_native_internal_GC_collect(HeapObjPtr);
void Kotlin_native_internal_GC_collectCyclic(HeapObjPtr);
void Kotlin_native_internal_GC_suspend(HeapObjPtr);
void Kotlin_native_internal_GC_resume(HeapObjPtr);
void Kotlin_native_internal_GC_stop(HeapObjPtr);
void Kotlin_native_internal_GC_start(HeapObjPtr);
void Kotlin_native_internal_GC_setThreshold(HeapObjPtr, int32_t value);
int32_t Kotlin_native_internal_GC_getThreshold(HeapObjPtr);
void Kotlin_native_internal_GC_setCollectCyclesThreshold(HeapObjPtr, int64_t value);
int64_t Kotlin_native_internal_GC_getCollectCyclesThreshold(HeapObjPtr);
void Kotlin_native_internal_GC_setThresholdAllocations(HeapObjPtr, int64_t value);
int64_t Kotlin_native_internal_GC_getThresholdAllocations(HeapObjPtr);
void Kotlin_native_internal_GC_setTuneThreshold(HeapObjPtr, bool value);
bool Kotlin_native_internal_GC_getTuneThreshold(HeapObjPtr);
OBJ_GETTER(Kotlin_native_internal_GC_detectCycles, HeapObjPtr);
OBJ_GETTER(Kotlin_native_internal_GC_findCycle, HeapObjPtr, HeapObjPtr root);
bool Kotlin_native_internal_GC_getCyclicCollector(HeapObjPtr gc);
void Kotlin_native_internal_GC_setCyclicCollector(HeapObjPtr gc, bool value);

bool Kotlin_Any_isShareable(HeapObjPtr thiz);
void Kotlin_Any_share(HeapObjPtr thiz);
void PerformFullGC(MemoryState* memory) RUNTIME_NOTHROW;

void CheckGlobalsAccessible();

// Sets state of the current thread to NATIVE (used by the new MM).
CODEGEN_INLINE_POLICY RUNTIME_NOTHROW void Kotlin_mm_switchThreadStateNative();
// Sets state of the current thread to RUNNABLE (used by the new MM).
CODEGEN_INLINE_POLICY RUNTIME_NOTHROW void Kotlin_mm_switchThreadStateRunnable();
// No-inline versions of the functions above are used in debug mode to workaround KT-67567
// by outlining certain CAS instructions from user code:
NO_INLINE RUNTIME_NOTHROW void Kotlin_mm_switchThreadStateNative_debug();
NO_INLINE RUNTIME_NOTHROW void Kotlin_mm_switchThreadStateRunnable_debug();

// Safe point callbacks from Kotlin code generator.
CODEGEN_INLINE_POLICY void Kotlin_mm_safePointFunctionPrologue() RUNTIME_NOTHROW;
CODEGEN_INLINE_POLICY void Kotlin_mm_safePointWhileLoopBody() RUNTIME_NOTHROW;

// Frame overlay kind categorizes stack frame transitions.
// Bit 7 (0x80) indicates whether the PREVIOUS frame is unmanaged Native (user C++) code.
// This determines whether stack traversal should stop (bit 7=1) or continue (bit 7=0).
//
// Frame type definitions:
// - Runtime (R): Kotlin runtime C++ code - managed, trusted
// - Kotlin (K): Kotlin compiled code - managed, trusted
// - Native (N): User-defined C++ code - unmanaged, untrusted
enum class FrameKind : uint8_t {
    // Managed frames (bit 7 = 0) - previous frame is managed (K or R)
    // These frames should be traversed during GC stack walking

    // Helper mask (bit 6 = 1) - current frame is C++ (Runtime or User Native)
    // This bit is set for frames that are NOT pure Kotlin code (i.e., C++ runtime or user native code)
    kCppFrameMask = 0x40,

    // K2R: Kotlin calling Runtime
    kK2X = 1, // Kotlin to External (K2X stub)
    kWeakRef = kCppFrameMask | 2, // Kotlin to Runtime for weak ref
    kSafePoint = 3, // Kotlin to Runtime for GC safepoint

    // K2N: Kotlin calling Native
    kNativeState = 4, // Kotlin to Native state transition

    // R2K: Runtime calling Kotlin
    kRuntimeToKotlin = 5, // Runtime C++ calling @ExportForCppRuntime Kotlin functions
    kInitGlobals = kCppFrameMask | 6, // Runtime C++ calling Kotlin global initializers
    kWorkerJob = kCppFrameMask | 7, // Runtime C++ calling Kotlin worker job functions
    kGlobalInitAdapter = kCppFrameMask | 8, // Runtime C++ adapter for global initialization (Runtime-to-Kotlin)

    // Unmanaged frames (bit 7 = 1) - previous frame is unmanaged Native (user C++)
    // Stack traversal should STOP at these frames (previous frame is untrusted)
    kUnmanagedMask = 0x80,

    // N2K: Native (user C++) calling Kotlin
    kCExport = kUnmanagedMask | kCppFrameMask | 0, // User C++ calling C export functions
    kBoxing = kUnmanagedMask | kCppFrameMask | 1, // User C++ calling boxing API
    kUnboxing = kUnmanagedMask | kCppFrameMask | 2, // User C++ calling unboxing API
    kDisposeStableRef = kUnmanagedMask | kCppFrameMask | 3, // User C++ calling dispose API
    kIsInstance = kUnmanagedMask | kCppFrameMask | 4, // User C++ calling type check API
    kClassInstance = kUnmanagedMask | kCppFrameMask | 5, // User C++ calling class instance API
    kEnumEntry = kUnmanagedMask | kCppFrameMask | 6, // User C++ calling enum entry API
};

// Helper function to check if the previous frame is unmanaged Native code
// Returns true if stack traversal should stop (previous frame is user C++ code)
constexpr inline bool IsPreviousFrameUnmanaged(FrameKind kind) noexcept {
    return (static_cast<uint8_t>(kind) & static_cast<uint8_t>(FrameKind::kUnmanagedMask)) != 0;
}

// Helper function to check if the current frame is native or runtime
constexpr inline bool IsKotlinFrame(FrameKind kind) noexcept {
    return (static_cast<uint8_t>(kind) & static_cast<uint8_t>(FrameKind::kCppFrameMask)) == 0;
}

// Helper to determine if a frame kind represents entering Kotlin (Entry)
constexpr inline bool IsEntryFrame(FrameKind kind) noexcept {
    return kind == FrameKind::kRuntimeToKotlin || kind == FrameKind::kInitGlobals ||
           kind == FrameKind::kWorkerJob || IsPreviousFrameUnmanaged(kind);
}

// Helper to determine if a frame kind represents leaving Kotlin (Exit)
constexpr inline bool IsExitFrame(FrameKind kind) noexcept {
    // Managed frames that are NOT Entry frames are generally exits (Kotlin -> Native/Runtime)
    // exceptions: kNativeState is Kotlin -> Native.
    switch (kind) {
        case FrameKind::kK2X:
        case FrameKind::kWeakRef:
        case FrameKind::kSafePoint:
        case FrameKind::kNativeState:
        case FrameKind::kGlobalInitAdapter:
            return true;
        default:
            return false;
    }
}

RUNTIME_NOTHROW void DisposeRegularWeakReferenceImpl(HeapObjPtr counter);

RUNTIME_NOTHROW void SaveStackFrameR2KExportForCppRuntime();
RUNTIME_NOTHROW void RestoreStackFrameR2KExportForCppRuntime();

RUNTIME_NOTHROW void SaveStackFrameK2RK2X();
RUNTIME_NOTHROW void RestoreStackFrameK2RK2X();

RUNTIME_NOTHROW void SaveStackFrameK2NNativeState();
RUNTIME_NOTHROW void RestoreStackFrameK2NNativeState();

RUNTIME_NOTHROW void SaveStackFrameK2RWeakRef();
RUNTIME_NOTHROW void RestoreStackFrameK2RWeakRef();

RUNTIME_NOTHROW void SaveStackFrameK2RSafePoint();
RUNTIME_NOTHROW void RestoreStackFrameK2RSafePoint();

RUNTIME_NOTHROW void SaveStackFrameR2KInitGlobals();
RUNTIME_NOTHROW void RestoreStackFrameR2KInitGlobals();

RUNTIME_NOTHROW void SaveStackFrameR2KGlobalInitAdapter();
RUNTIME_NOTHROW void RestoreStackFrameR2KGlobalInitAdapter();

RUNTIME_NOTHROW void SaveStackFrameR2KWorkerJob();
RUNTIME_NOTHROW void RestoreStackFrameR2KWorkerJob();

RUNTIME_NOTHROW void SaveStackFrameN2KBoxing();
RUNTIME_NOTHROW void RestoreStackFrameN2KBoxing();

RUNTIME_NOTHROW void SaveStackFrameN2KDisposeStableRef();
RUNTIME_NOTHROW void RestoreStackFrameN2KDisposeStableRef();

RUNTIME_NOTHROW void SaveStackFrameN2KIsInstance();
RUNTIME_NOTHROW void RestoreStackFrameN2KIsInstance();

RUNTIME_NOTHROW void SaveStackFrameN2KUnboxing();
RUNTIME_NOTHROW void RestoreStackFrameN2KUnboxing();

RUNTIME_NOTHROW void SaveStackFrameN2KClassInstance();
RUNTIME_NOTHROW void RestoreStackFrameN2KClassInstance();

RUNTIME_NOTHROW void SaveStackFrameN2KEnumEntry();
RUNTIME_NOTHROW void RestoreStackFrameN2KEnumEntry();

RUNTIME_NOTHROW void SaveStackFrameN2KCExport();
RUNTIME_NOTHROW void RestoreStackFrameN2KCExport();
RUNTIME_NOTHROW void RestoreStackFrameN2KCExportCatch();

RUNTIME_NOTHROW ALWAYS_INLINE void SaveX28();
RUNTIME_NOTHROW ALWAYS_INLINE void RestoreX28();
#ifdef __cplusplus
}
#endif

struct FrameOverlay {
  FrameOverlay* previous;
  // As they go in pair, sizeof(FrameOverlay) % sizeof(void*) == 0 is always held.
  int32_t parameters;
  int32_t count;
};

// Class holding reference to an object, holding object during C++ scope.
// TODO adopt ref accessors
class ObjHolder {
 public:
   ObjHolder() : obj_(nullptr) {
     EnterFrame(frame(), 0, sizeof(*this)/sizeof(void*));
   }

   explicit ObjHolder(ConstHeapObjPtr obj) {
     EnterFrame(frame(), 0, sizeof(*this)/sizeof(void*));
     ::UpdateStackRef(slot(), obj);
   }

   ~ObjHolder() {
     LeaveFrame(frame(), 0, sizeof(*this)/sizeof(void*));
   }

   HeapObjPtr obj() { return obj_; }

   ConstHeapObjPtr obj() const { return obj_; }

   HeapObjPtr* slot() {
     return &obj_;
   }

   void clear() { ::ZeroStackRef(&obj_); }

 private:
   HeapObjPtr* frame() { return reinterpret_cast<HeapObjPtr*>(&frame_); }

   FrameOverlay frame_;
   HeapObjPtr obj_;
};

class ExceptionObjHolder {
public:
    static void Throw(HeapObjPtr exception) RUNTIME_NORETURN;

    HeapObjPtr GetExceptionObject() noexcept;

    // Exceptions are not on a hot path, so having virtual dispatch is fine.
    virtual ~ExceptionObjHolder() = default;
};

namespace kotlin {
namespace mm {

// Returns the MemoryState for the current thread.
// For the new MM, the current thread must be attached to the runtime.
// For the legacy MM, returns nullptr if called on a thread that is not attached to the runtime.
// Try not to use it very often, as (1) thread local access can be slow on some platforms,
// (2) TLS gets deallocated before our thread destruction hooks run.
MemoryState* GetMemoryState() noexcept;


// TODO: Replace with direct access to ThreadRegistry when the legacy MM is gone.
// Checks if the current thread is attached to the runtime.
// This function accesses a TLS variable, so it must not be called from a thread destructor.
bool IsCurrentThreadRegistered() noexcept;

} // namespace mm

enum class ThreadState {
    kRunnable, kNative
};

ThreadState GetThreadState(MemoryState* thread) noexcept;

inline ThreadState GetThreadState() noexcept {
    return GetThreadState(mm::GetMemoryState());
}

// Switches the state of the given thread to `newState` and returns the previous thread state.
ALWAYS_INLINE ThreadState SwitchThreadState(MemoryState* thread, ThreadState newState, bool reentrant = false) noexcept;

// Asserts that the given thread is in the given state.
ALWAYS_INLINE void AssertThreadState(MemoryState* thread, ThreadState expected) noexcept;
ALWAYS_INLINE void AssertThreadState(MemoryState* thread, std::initializer_list<ThreadState> expected) noexcept;

// Asserts that the current thread is in the the given state.
ALWAYS_INLINE inline void AssertThreadState(ThreadState expected) noexcept {
    // Avoid redundant TLS access in GetMemoryState if runtime asserts are disabled.
    if (compiler::runtimeAssertsMode() != compiler::RuntimeAssertsMode::kIgnore) {
        AssertThreadState(mm::GetMemoryState(), expected);
    }
}

ALWAYS_INLINE inline void AssertThreadState(std::initializer_list<ThreadState> expected) noexcept {
    // Avoid redundant TLS access in GetMemoryState if runtime asserts are disabled.
    if (compiler::runtimeAssertsMode() != compiler::RuntimeAssertsMode::kIgnore) {
        AssertThreadState(mm::GetMemoryState(), expected);
    }
}

// Scopely sets the given thread state for the given thread.
class ThreadStateGuard final : private MoveOnly {
public:
    // Do not set any state. Useful to create a variable to move another guard into.
    ThreadStateGuard() : thread_(nullptr), oldState_(ThreadState::kNative), reentrant_(false) {}

    // Set the state for the given thread.
    ThreadStateGuard(MemoryState* thread, ThreadState state, bool reentrant = false) noexcept : thread_(thread), reentrant_(reentrant) {
        oldState_ = SwitchThreadState(thread_, state, reentrant_);
    }

    // Sets the state for the current thread.
    explicit ThreadStateGuard(ThreadState state, bool reentrant = false) noexcept
        : ThreadStateGuard(mm::GetMemoryState(), state, reentrant) {};

    ThreadStateGuard(ThreadStateGuard&& other) noexcept
        : thread_(other.thread_), oldState_(other.oldState_), reentrant_(other.reentrant_) {
        other.thread_ = nullptr;
    }

    ~ThreadStateGuard() noexcept {
        if (thread_ != nullptr) {
            SwitchThreadState(thread_, oldState_, reentrant_);
        }
    }

    ThreadStateGuard& operator=(ThreadStateGuard&& other) noexcept {
        thread_ = other.thread_;
        oldState_ = other.oldState_;
        reentrant_ = other.reentrant_;
        other.thread_ = nullptr;
        return *this;
    }

private:
    MemoryState* thread_;
    ThreadState oldState_;
    bool reentrant_;
};

// Scopely sets the kRunnable thread state for the current thread,
// and initializes runtime if needed for new MM.
// No-op for old GC.
class CalledFromNativeGuard final : private Pinned {
public:
    ALWAYS_INLINE CalledFromNativeGuard(bool reentrant = false) noexcept;

    ~CalledFromNativeGuard() noexcept {
        SwitchThreadState(thread_, oldState_, reentrant_);
    }
private:
    MemoryState* thread_;
    ThreadState oldState_;
    bool reentrant_;
    common::CallToFFixedX28 guard{};
};

class CurrentFrameGuard : Pinned {
public:
    CurrentFrameGuard() : frame_(getCurrentFrame()) {}
    ~CurrentFrameGuard() { SetCurrentFrame(reinterpret_cast<HeapObjPtr*>(frame_)); }
private:
    FrameOverlay* frame_;
};

template <ThreadState state, typename R, typename... Args>
ALWAYS_INLINE inline R CallWithThreadState(R(*function)(Args...), Args... args) {
    ThreadStateGuard guard(state);
    return function(std::forward<Args>(args)...);
}

class NativeOrUnregisteredThreadGuard final : private MoveOnly {
public:
    explicit NativeOrUnregisteredThreadGuard(bool reentrant = false) noexcept {
        // The default ctor of ThreadStateGuard doesn't set the state.
        // So the actual state switching is performed only if the thread is registered.
        if (kotlin::mm::IsCurrentThreadRegistered()) {
            backingGuard_ = kotlin::ThreadStateGuard(kotlin::ThreadState::kNative, reentrant);
        }
    }
    ~NativeOrUnregisteredThreadGuard() noexcept {
    }

private:
    ThreadStateGuard backingGuard_;
};

extern const bool kSupportsMultipleMutators;

void initGlobalMemory() noexcept;

void StartFinalizerThreadIfNeeded() noexcept;
bool FinalizersThreadIsRunning() noexcept;

void OnMemoryAllocation(size_t totalAllocatedBytes) noexcept;

void initObjectPool() noexcept;
void compactObjectPoolInCurrentThread() noexcept;

} // namespace kotlin

RUNTIME_NOTHROW ALWAYS_INLINE extern "C" void Kotlin_processObjectInMark(void* state, HeapObjPtr object);
RUNTIME_NOTHROW ALWAYS_INLINE extern "C" void Kotlin_processArrayInMark(void* state, HeapObjPtr object);
RUNTIME_NOTHROW ALWAYS_INLINE extern "C" void Kotlin_processEmptyObjectInMark(void* state, HeapObjPtr object);

#endif // RUNTIME_MEMORY_H
