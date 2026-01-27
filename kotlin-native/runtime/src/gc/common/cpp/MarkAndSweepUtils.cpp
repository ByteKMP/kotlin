/*
 * Copyright 2010-2021 JetBrains s.r.o. Use of this source code is governed by the Apache 2.0 license
 * that can be found in the LICENSE file.
 */

#include "MarkAndSweepUtils.hpp"

#ifdef KONAN_OHOS
#include "qos/qos.h"
#endif

void kotlin::gc::stopTheWorld(GCHandle gcHandle, const char* reason) noexcept {
#ifdef KONAN_OHOS
    OH_QoS_SetThreadQoS(QOS_USER_INTERACTIVE);
#endif
    mm::RequestThreadsSuspension(reason);
    gcHandle.suspensionRequested();

    mm::WaitForThreadsSuspension();
    gcHandle.threadsAreSuspended();
}

void kotlin::gc::resumeTheWorld(kotlin::gc::GCHandle gcHandle) noexcept {
    mm::ResumeThreads();
    gcHandle.threadsAreResumed();

#ifdef KONAN_OHOS
    OH_QoS_ResetThreadQoS();
#endif
}
