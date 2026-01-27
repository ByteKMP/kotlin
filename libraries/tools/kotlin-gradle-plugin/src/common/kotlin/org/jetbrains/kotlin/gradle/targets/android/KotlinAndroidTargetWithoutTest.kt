/*
 * Copyright 2010-2025 JetBrains s.r.o. and Kotlin Programming Language contributors.
 * Use of this source code is governed by the Apache 2.0 license that can be found in the license/LICENSE.txt file.
 */

package org.jetbrains.kotlin.gradle.targets.android

import org.gradle.api.NamedDomainObjectContainer
import org.gradle.api.Project
import org.jetbrains.kotlin.gradle.plugin.mpp.KotlinAndroidTarget
import javax.inject.Inject

abstract class KotlinAndroidTargetWithoutTest @Inject constructor(
    targetName: String,
    project: Project,
    isMultiplatformProject: Boolean,
) : KotlinAndroidTarget(targetName, project, isMultiplatformProject) {
    // sync 阶段会调用 testRuns 获取 test 相关运行 task
    // 且 as 有 bug，如果没有这个字段则会实例化所有 task 后进行查找
    // 这样可以让 sync 时找不到 tasks
    val testRuns: NamedDomainObjectContainer<*>?
        get() {
            return null
        }
}