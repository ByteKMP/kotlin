#ifdef KONAN_OHOS

#include <deviceinfo.h>
#include <dlfcn.h>
#include <thread>
#include <vector>
#include "KAssert.h"
#include "Logging.hpp"
#include "ArkTSConfig.h"
#include "ArkTSStringProxy.h"
#include "KString.h"
#include "Runtime.h"

// Forward delcare napi_finalize_callback if not available
typedef void (*NapiFinalizeCallback)(void* finalize_data, void* finalize_hint);

typedef napi_status (*OpenScopeFunc)(napi_env env, NapiCriticalScope* scope);
typedef napi_status (*CloseScopeFunc)(napi_env env, NapiCriticalScope scope);
typedef napi_status (*GetBufferStringFunc)(napi_env env, napi_value value, const char16_t** buffer, size_t* length);
typedef napi_status (*CreateExternalUtf16StringFunc)(napi_env env, const char16_t* str, size_t length, NapiFinalizeCallback finalize_callback, void* finalize_hint, napi_value* result);

struct {
  // napi_open_critical_scope.
  OpenScopeFunc openScope;
  // napi_close_critical_scope.
  CloseScopeFunc closeScope;
  // napi_get_buffer_string_utf16_in_critical_scope.
  GetBufferStringFunc getBufferString;
  // napi_create_external_string_utf16.
  CreateExternalUtf16StringFunc createExternalUtf16String;
} g_arkNewApis;

// Indicates whether the napi_get_buffer_string_utf16_in_critical_scope API is available.
static bool g_isGetBufferStringApiAvailable = false;

// Indicates whether the napi_create_external_string_utf16 API is available.
static bool g_isCreateExternalStringApiAvailable = false;

// Main thread id.
const pid_t g_mainThreadId = getpid();

// Threadsafe function of main thread.
napi_threadsafe_function g_mainThreadSafeFunc = nullptr;


extern "C"  void Kotlin_ArkTS_initStringProxy() {
    int version = OH_GetSdkApiVersion();
    RuntimeLogInfo({ kotlin::logging::Tag::kRT }, "[StringZeroCopy] OH_GetSdkApiVersion() = %d", version);
    if (version >= 23) {
        g_arkNewApis.openScope = (OpenScopeFunc)dlsym(RTLD_DEFAULT, "napi_open_critical_scope");
        g_arkNewApis.closeScope = (CloseScopeFunc)dlsym(RTLD_DEFAULT, "napi_close_critical_scope");
        g_arkNewApis.getBufferString = (GetBufferStringFunc)dlsym(RTLD_DEFAULT, "napi_get_buffer_string_utf16_in_critical_scope");
        RuntimeAssert(g_arkNewApis.openScope != nullptr, "napi_open_critical_scope must be found");
        RuntimeAssert(g_arkNewApis.closeScope != nullptr, "napi_close_critical_scope must be found");
        RuntimeAssert(g_arkNewApis.getBufferString != nullptr, "napi_get_buffer_string_utf16_in_critical_scope must be found");
        g_isGetBufferStringApiAvailable = g_arkNewApis.openScope && g_arkNewApis.closeScope && g_arkNewApis.getBufferString;
    }
    if (version >= 22) {
        g_arkNewApis.createExternalUtf16String = (CreateExternalUtf16StringFunc)dlsym(RTLD_DEFAULT, "napi_create_external_string_utf16");
        RuntimeAssert(g_arkNewApis.createExternalUtf16String != nullptr, "napi_create_external_string_utf16 must be found");
        g_isCreateExternalStringApiAvailable = g_arkNewApis.createExternalUtf16String != nullptr;
    }
}

extern "C" bool Kotlin_ArkTS_isGetBufferStringApiAvailable() {
    return g_isGetBufferStringApiAvailable;
}

extern "C" bool Kotlin_ArkTS_isCreateExternalStringApiAvailable() {
    return g_isCreateExternalStringApiAvailable;
}

struct CallbackData {
  std::function<void()> callback;
};

static void CallJS(napi_env env, napi_value noUsed, void* context, void* data) {
    auto callbackData = reinterpret_cast<CallbackData*>(data);
    napi_handle_scope scope;
    napi_open_handle_scope(env, &scope);
    callbackData->callback();
    napi_close_handle_scope(env, scope);
    delete callbackData;
}

static void RegisterThreadSafeFunctionIfNeeded(napi_env env) {
    if (g_mainThreadSafeFunc) {
        return;
    }
    napi_value name = nullptr;
    napi_create_string_utf8(env, "tsfn-worker", NAPI_AUTO_LENGTH, &name);
    napi_create_threadsafe_function(env, nullptr, nullptr, name, 0, 1, nullptr, nullptr, nullptr, CallJS, &g_mainThreadSafeFunc);
    RuntimeLogInfo({ kotlin::logging::Tag::kRT }, "[StringZeroCopy] RegisterThreadSafeFunctionIfNeeded: initialized for env = %p", env);
}

// Submit a task to the ArkTS main thread; return immediately afater the task is enqueued.
// The ArkTS main thread will then fetches and executes the task in the event loop.
void SubmitTaskToArkTSMainThread(std::function<void()> fn) {
    if (gettid() == g_mainThreadId) {
        fn();
    } else {
        auto callbackData = new CallbackData();
        callbackData->callback = fn;
        napi_call_threadsafe_function(g_mainThreadSafeFunc, callbackData, napi_tsfn_blocking);
    }
}

/**
 * NapiScopeGaurd
 */
NapiScopeGuard::NapiScopeGuard(napi_env env) {
    RuntimeAssert(env, "NapiScopeGuard env must be valid");
    env_ = env;
    auto status = g_arkNewApis.openScope(env_, &scope_);
    RuntimeAssert(status == napi_ok, "napi_open_critical_scope failed(%d)", status);
}

ALWAYS_INLINE void NapiScopeGuard::Close() {
    if (scope_) {
        auto status = g_arkNewApis.closeScope(env_, scope_);
        RuntimeAssert(status == napi_ok, "napi_close_critical_scope failed(%d)", status);
        scope_ = nullptr;
    }
}

NapiScopeGuard::~NapiScopeGuard() {
  Close();
}

/**
 * NapiRefCleaner is a singleton class, it is used to batch deleting napi_refs to ensure ArkTS can reclaim those strings.
 * NOTE:
 *   1. Only support napi_refs on the main thread.
 *   2. A clean task is automatically triggered when the number of napi_refs reaches a certain threshold(e.g. 500).
 *   3. If no clean task has been performed within the specified time(e.g. 10 seconds), and there are still pending napi_refs,
 *      a forced clean task will be triggered.
 */
class NapiRefCleaner {
public:
    NapiRefCleaner(const NapiRefCleaner&) = delete;
    NapiRefCleaner& operator=(const NapiRefCleaner&) = delete;

    static NapiRefCleaner& getInstance() {
        static NapiRefCleaner instance;
        return instance;
    }

    void push(napi_env env, napi_ref ref) {
        // Save napi_env of main thread at the first time.
        std::call_once(this->envInitFlag_, [this, env]() { env_ = env; });

        std::vector<napi_ref> temp;
        {
            std::lock_guard<std::mutex> lock(mtx_);
            refList_.push_back(ref);
            // Trigger cleanup task when the number of napi_refs reaches the limit.
            if (refList_.size() >= static_cast<size_t>(Kotlin_ArkTSConfig_getNapiRefCleanupBatchSize())) {
                refList_.swap(temp);
            }
        }

        if (!temp.empty()) {
            clean(temp);
        } else {
            startTimerIfNeeded();
        }
    }

    void clean(std::vector<napi_ref>& list) {
        // Post task to ArkTS main thread.
        SubmitTaskToArkTSMainThread([env = this->env_, list = std::move(list)]() {
            RuntimeLogInfo({ kotlin::logging::Tag::kRT }, "[StringZeroCopy] NapiRefCleaner::clean: batch deleting napi_ref, count = %ld", list.size());
            for (const auto ref : list) {
                auto status = napi_delete_reference(env, ref);
                if (status != napi_ok) {
                    RuntimeLogError({ kotlin::logging::Tag::kRT }, "[StringZeroCopy] NapiRefCleaner: napi_delete_reference failed, status = %d", status);
                }
            }
        });

        // Update last clean time.
        lastCleanTime_.store(std::chrono::steady_clock::now().time_since_epoch().count(), std::memory_order_relaxed);
    }

    ~NapiRefCleaner() {
        clean(refList_);
    }

private:
    NapiRefCleaner()
        : lastCleanTime_(std::chrono::steady_clock::now().time_since_epoch().count())
        , timerRunning_(false) {}

    void startTimerIfNeeded() {
        if (!timerRunning_.exchange(true)) {
            std::thread timerThread([this]() {
                while (true) {
                    // Wake up at specified intervals.
                    std::this_thread::sleep_for(std::chrono::seconds(Kotlin_ArkTSConfig_getNapiRefCleanupIntervalSec()));
                    auto now = std::chrono::steady_clock::now().time_since_epoch().count();
                    auto last = lastCleanTime_.load(std::memory_order_relaxed);
                    auto duration = std::chrono::duration_cast<std::chrono::seconds>(
                        std::chrono::steady_clock::time_point::duration(now - last)
                    );
                    std::lock_guard<std::mutex> lock(mtx_);
                    if (duration.count() >= Kotlin_ArkTSConfig_getNapiRefCleanupIntervalSec() && !refList_.empty()) {
                        std::vector<napi_ref> temp;
                        refList_.swap(temp);
                        clean(temp);
                    }
                }
            });
            timerThread.detach();
        }
    }

    std::once_flag envInitFlag_;
    napi_env env_ {nullptr};
    std::vector<napi_ref> refList_;
    std::mutex mtx_;
    std::atomic<int64_t> lastCleanTime_;
    std::atomic<bool> timerRunning_;
};

/**
 * ArkTSStringProxy related implementation.
 */
ArkTSStringProxy* ArkTSStringProxy::tryCreate(napi_env env, napi_value value) {
    // If api is not available, or current thread is not main thread, will fallback to copy.
    if (!Kotlin_ArkTSConfig_isArkToKotlinEnabled() || !Kotlin_ArkTS_isGetBufferStringApiAvailable() || gettid() != g_mainThreadId) {
        return nullptr;
    }
    const char16_t* buffer = nullptr;
    size_t length = 0;
    {
        NapiScopeGuard guard(env);
        auto status = g_arkNewApis.getBufferString(env, value, &buffer, &length);
        // This operation may fail due to the ArkTS string is not encoded in UTF-16.
        if (status != napi_ok) {
            RuntimeLogWarning({ kotlin::logging::Tag::kRT }, "[StringZeroCopy] ArkTSStringProxy::tryCreate: napi_get_buffer_string_utf16_in_critical_scope failed(%d)", status);
            return nullptr;
        }
    }
    // Copy solution is better than string proxy for small strings.
    if (length < static_cast<size_t>(Kotlin_ArkTSConfig_getMinLengthForArkString())) {
        return nullptr;
    }
    kotlin::ThreadStateGuard guard(kotlin::ThreadState::kNative, true);
    // Initialize the main thread safe function if needed.
    RegisterThreadSafeFunctionIfNeeded(env);
    napi_ref ref = nullptr;
    auto status = napi_create_reference(env, value, 1, &ref);
    RuntimeAssert(status == napi_ok, "ArkTSStringProxy::tryCreate: napi_create_reference failed(%d)", status);
    RuntimeLogDebug({ kotlin::logging::Tag::kRT }, "[StringZeroCopy] share ArkTS string to Kotlin, length = %zu", length);
    return new ArkTSStringProxy(env, ref, length);
}

const char16_t* ArkTSStringProxy::getStringAddressOf(size_t index) {
    if (hasCached_.load(std::memory_order_acquire)) {
        return &cachedString_[index];
    }
    fallbackToCopy();
    return &cachedString_[index];
}

ArkTSStringProxy::~ArkTSStringProxy() {
    napi_ref oldRef = this->ref_.exchange(nullptr, std::memory_order_release);
    if (env_ == nullptr || oldRef == nullptr) {
        return;
    }
    NapiRefCleaner::getInstance().push(env_, oldRef);
}

void ArkTSStringProxy::fallbackToCopy() {
    kotlin::ThreadStateGuard guard(kotlin::ThreadState::kNative, true);
    {
        std::unique_lock<std::mutex> lock(mutex_);
        if (hasCached_.load(std::memory_order_acquire)) {
            return;
        }
        if (isCaching_) {
            cv_.wait(lock, [this]() { return this->hasCached_.load(std::memory_order_acquire); });
            return;
        }
        isCaching_ = true;
    }

    SubmitTaskToArkTSMainThread([this]() {
        RuntimeLogWarning({ kotlin::logging::Tag::kRT }, "[StringZeroCopy] ArkTSStringProxy::getStringView: fallback to string copying");
        napi_value result = nullptr;
        auto status = napi_get_reference_value(this->env_, this->ref_.load(std::memory_order_acquire), &result);
        RuntimeAssert(status == napi_ok, "ArkTSStringProxy: napi_get_reference_value failed, status = %d", status);
        size_t length = 0;
        status = napi_get_value_string_utf16(this->env_, result, nullptr, 0, &length);
        RuntimeAssert(status == napi_ok, "ArkTSStringProxy: napi_get_value_string_utf16 get length failed, status = %d", status);
        std::u16string utf16(length, u'\0');
        status = napi_get_value_string_utf16(this->env_, result, utf16.data(), length + 1, nullptr);
        RuntimeAssert(status == napi_ok, "ArkTSStringProxy: napi_get_value_string_utf16 get data failed, status = %d", status);
        {
            std::lock_guard<std::mutex> lock(mutex_);
            cachedString_ = std::move(utf16);
            hasCached_.store(true, std::memory_order_release);
            isCaching_ = false;
        }
        cv_.notify_all();
        // After copy, we can delete the napi_ref.
        napi_ref oldRef = this->ref_.exchange(nullptr, std::memory_order_release);
        if (oldRef != nullptr) {
            napi_delete_reference(this->env_, oldRef);
        }
    });

    std::unique_lock<std::mutex> lock(mutex_);
    cv_.wait(lock, [this]() { return this->hasCached_.load(std::memory_order_acquire); });
}

std::u16string_view ArkTSStringProxy::getStringView() {
    if (hasCached_.load(std::memory_order_acquire)) {
        return cachedString_;
    }
    if (isSameThread()) {
        const char16_t* buffer = nullptr;
        size_t length = 0;
        RuntimeAssert(value_, "ArkTSStringProxy::getStringView: napi_value must be valid");
        // Must ensure that the scope has been opened before invoking this function.
        auto status = g_arkNewApis.getBufferString(env_, value_, &buffer, &length);
        RuntimeAssert(status == napi_ok, "ArkTSStringProxy::getStringView: napi_get_buffer_string_utf16_in_critical_scope failed(%d)", status);
        RuntimeAssert(buffer, "ArkTSStringProxy::getStringView: napi_get_buffer_string_utf16_in_critical_scope must return valid buffer");
        return std::u16string_view(buffer, length);
    }

    // Accessing this object is another thread requires degradation to string copying.
    fallbackToCopy();
    return cachedString_;
}

static void StringFinalizerUTF16(void *data, void* hint) {
    // Dispose stable pointer when ArkTS string is destroyed.
    if (hint != nullptr) {
        Kotlin_initRuntimeIfNeeded();
        DisposeStablePointer(hint);
    }
}

/**
 * Cannot run with kNative thread state.
 */
napi_value CreateExternalStringUtf16(napi_env env, KConstRef thiz) {
    // Check if the configuration enabled, and if the API is available.
    if (!Kotlin_ArkTSConfig_isKotlinToArkEnabled() || !Kotlin_ArkTS_isCreateExternalStringApiAvailable()) {
      return nullptr;
    }

    // Get the header infomation of the Kotlin string to access its internal data and length.
    auto strHeader = StringHeader::of(thiz);

    // For those strings shorter than the threashold, we will fabakck to copying.
    if (strHeader->size() / sizeof (char16_t) < static_cast<size_t>(Kotlin_ArkTSConfig_getMinLengthForKotlinString())) {
        return nullptr;
    }

    // Create a stable pointer to prevent Kotlin GC from reclaiming the string during ArkTS usage.
    void *stablePtr = CreateStablePointer(const_cast<ObjHeader*>(thiz));

    napi_status status = napi_ok;
    napi_value result = nullptr;
    {
      kotlin::ThreadStateGuard guard(kotlin::ThreadState::kNative, true);
      status = g_arkNewApis.createExternalUtf16String(
        env,
        (char16_t*)(strHeader->data()),
        strHeader->size() / sizeof(char16_t),
        StringFinalizerUTF16,
        stablePtr,
        &result
      );
    }

    if (status != napi_ok) {
        DisposeStablePointer(stablePtr);
        RuntimeLogWarning({ kotlin::logging::Tag::kRT }, "[StringZeroCopy] napi_create_external_string_utf16 failed, status = %d", status);
        return nullptr;
    }

    RuntimeLogDebug({ kotlin::logging::Tag::kRT }, "[StringZeroCopy] share Kotlin string to ArkTS, length = %u", strHeader->size() / sizeof(char16_t));
    return result;
}

#endif // KONAN_OHOS
