#ifdef KONAN_OHOS

#include <mutex>
#include "ArkTSInit.h"
#include "ArkTSStringProxy.h"

extern "C" void Kotlin_ArkTS_initialize() {
    static std::once_flag initFlag;
    std::call_once(initFlag, []() {
        Kotlin_ArkTS_initStringProxy();
    });
}

#endif // KONAN_OHOS