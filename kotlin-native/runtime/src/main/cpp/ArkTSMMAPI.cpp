#ifdef KONAN_OHOS

#include "ArkTSMMAPI.h"
#include "ArkTSStringProxy.h"
#include <napi/native_api.h>

extern "C" ALWAYS_INLINE void Kotlin_ArkTS_releaseAssociatedObject(void* associatedObject) {
    ArkTSStringProxy *proxy = reinterpret_cast<ArkTSStringProxy*>(associatedObject);
    delete proxy;
}

#endif // KONAN_OHOS