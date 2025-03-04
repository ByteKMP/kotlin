/*
 * Copyright 2010-2017 JetBrains s.r.o.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 * http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed -> in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

package org.jetbrains.kotlin.konan.target

import org.jetbrains.kotlin.konan.properties.*
import org.jetbrains.kotlin.konan.util.ProgressCallback

class GccConfigurablesImpl(target: KonanTarget, properties: Properties, dependenciesRoot: String?, progressCallback: ProgressCallback) : GccConfigurables,
    KonanPropertiesLoader(target, properties, dependenciesRoot, progressCallback = progressCallback), ConfigurablesWithEmulator {
    override val dependencies: List<String>
        get() = super.dependencies + listOfNotNull(emulatorDependency)
}

class AndroidConfigurablesImpl(target: KonanTarget, properties: Properties, dependenciesRoot: String?, progressCallback: ProgressCallback) : AndroidConfigurables,
    KonanPropertiesLoader(target, properties, dependenciesRoot, progressCallback = progressCallback)

class OhOsConfigurablesImpl(target: KonanTarget, properties: Properties, dependenciesRoot: String?, progressCallback: ProgressCallback) : OhOsConfigurables,
    KonanPropertiesLoader(target, properties, dependenciesRoot, progressCallback = progressCallback), ConfigurablesWithEmulator {
//    override val dependencies: List<String>
//        get() = super.dependencies + listOfNotNull(emulatorDependency)
}


// 一个特殊的配置，用于在用宿主的配置参数，但是 llvm / sysroot 使用目标的
// 主要用于编译 Kotlin 编译器本身的一些场景使用
// 比如预编译 llvm cinterop 库时，应该使用 ohos 的 llvm
class ConfigurablesUseSpecificToolChains(configurables: Configurables, private val toolsChainsConfigurables: Configurables) :
    Configurables by configurables {
    override val llvmHome: String?
        get() = toolsChainsConfigurables.llvmHome
    override val absoluteLlvmHome: String
        get() = toolsChainsConfigurables.absoluteLlvmHome
    override val llvmVersion: String?
        get() = toolsChainsConfigurables.llvmVersion
    override val targetSysRoot: String?
        get() = toolsChainsConfigurables.targetSysRoot
    override val absoluteTargetSysRoot: String
        get() = toolsChainsConfigurables.absoluteTargetSysRoot
    override val targetToolchain: String?
        get() = toolsChainsConfigurables.targetToolchain
    override val absoluteTargetToolchain: String
        get() = toolsChainsConfigurables.absoluteTargetToolchain
}

fun configurablesUseSpecificToolChains(hostConfigurables: Configurables, toolsChainsConfigurables: Configurables): Configurables {
    return when(hostConfigurables) {
        is AppleConfigurables -> AppleConfigurablesForTargetToolchain(hostConfigurables, toolsChainsConfigurables)
        is GccConfigurables -> GccConfigurablesForTargetToolchain(hostConfigurables, toolsChainsConfigurables)
        is MingwConfigurablesForTargetToolchain -> MingwConfigurablesForTargetToolchain(hostConfigurables, toolsChainsConfigurables)
        else -> ConfigurablesUseSpecificToolChains(hostConfigurables, toolsChainsConfigurables)
    }
}

fun loadConfigurables(
    target: KonanTarget,
    properties: Properties,
    dependenciesRoot: String?,
    progressCallback: ProgressCallback = { url, currentBytes, totalBytes ->
        print("\n(KonanProperties) Downloading dependency: $url (${currentBytes}/${totalBytes}). ")
    },
): Configurables = when (target.family) {
    Family.LINUX -> GccConfigurablesImpl(target, properties, dependenciesRoot, progressCallback)

    Family.TVOS, Family.WATCHOS, Family.IOS, Family.OSX -> AppleConfigurablesImpl(target, properties, dependenciesRoot, progressCallback)

    Family.ANDROID -> AndroidConfigurablesImpl(target, properties, dependenciesRoot, progressCallback)

    Family.MINGW -> MingwConfigurablesImpl(target, properties, dependenciesRoot, progressCallback)

    Family.OHOS -> OhOsConfigurablesImpl(target, properties, dependenciesRoot, progressCallback)
}
