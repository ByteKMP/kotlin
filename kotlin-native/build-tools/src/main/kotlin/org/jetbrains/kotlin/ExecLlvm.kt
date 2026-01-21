/*
 * Copyright 2010-2021 JetBrains s.r.o. and Kotlin Programming Language contributors.
 * Use of this source code is governed by the Apache 2.0 license that can be found in the license/LICENSE.txt file.
 */

package org.jetbrains.kotlin

import org.gradle.api.Action
import org.gradle.process.ExecOperations
import org.gradle.process.ExecResult
import org.gradle.process.ExecSpec
import org.jetbrains.kotlin.konan.target.PlatformManager

fun PlatformManager.resolveLlvmUtility(targetName: String, utility: String): String {
    val target = targetManager(targetName).target
    val platform = platform(target)
    return "${platform.absoluteLlvmHome}/bin/$utility"
}

fun ExecOperations.execLlvmUtility(platformManager: PlatformManager, targetName: String, utility: String, action: Action<in ExecSpec>): ExecResult {
    return exec {
        action.execute(this)
        executable = platformManager.resolveLlvmUtility(targetName, utility)
    }
}