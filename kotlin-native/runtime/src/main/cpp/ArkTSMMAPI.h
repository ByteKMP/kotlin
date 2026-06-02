#ifndef RUNTIME_ARKTSMMAPI_H
#define RUNTIME_ARKTSMMAPI_H

#include "Common.h"

#if KONAN_OHOS

extern "C" ALWAYS_INLINE void Kotlin_ArkTS_releaseAssociatedObject(void* associatedObject);

#endif // KONAN_OHOS

#endif // RUNTIME_ARKTSMMAPI_H