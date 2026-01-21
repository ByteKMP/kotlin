import org.jetbrains.kotlin.PlatformInfo
import org.jetbrains.kotlin.konan.target.KonanTarget
import org.jetbrains.kotlin.konan.target.TargetWithSanitizer
import org.jetbrains.kotlin.tools.lib
import kotlin.io.path.writeLines

plugins {
    kotlin("jvm")
    id("native-interop-plugin")
}


kotlinNativeInterop {
    create("llvm") {
//        debuggable(true)'
        val pkgName = "llvm"
        val ohosLlvmDir = targetPlatform(KonanTarget.OHOS_ARM64).absoluteLlvmHome
        dependsOn(":kotlin-native:llvmDebugInfoC:${lib("debugInfo")}")
        dependsOn(":kotlin-native:libllvmext:${lib("llvmext")}")
        defFile("llvm.def")
        pkg(pkgName)
        compilerOpts("-I$ohosLlvmDir/include", "-I${rootProject.project(":kotlin-native:llvmDebugInfoC").projectDir}/src/main/include", "-I${rootProject.project(":kotlin-native:libllvmext").projectDir}/src/main/include")
        if (PlatformInfo.isMac()) {
            // $llvmDir/lib contains libc++.1.dylib too, and it seems to be preferred by the linker
            // over the sysroot-provided one.
            // As a result, libllvmstubs.dylib gets linked with $llvmDir/lib/libc++.1.dylib.
            // It has install_name = @rpath/libc++.1.dylib, which won't work for us, because
            // dynamic loader won't be able to find libc++ when loading libllvmstubs.
            // For some reason, this worked fine before macOS 12.3.
            //
            // To enforce linking with proper libc++, pass the default path explicitly:
            linkerOpts("-L${hostPlatform.absoluteTargetSysRoot}/usr/lib")
            linkerOpts("-Xlinker", "-lto_library", "-Xlinker", "KT-69382")
        }
        linkerOpts("-L$ohosLlvmDir/lib", "-L${rootProject.project(":kotlin-native:llvmDebugInfoC").layout.buildDirectory.get().asFile}",
                "-L${rootProject.project(":kotlin-native:libllvmext").layout.buildDirectory.get().asFile}")

        val soName = name

        genTask.doLast {
            // 鸿蒙没有提供静态链接库，而是提供了动态链接库，因此需要将两个依赖库也 copy 过去
            copy {
                from("$ohosLlvmDir/lib")
                into("${layout.buildDirectory.get().asFile.absolutePath}/nativelibs/${TargetWithSanitizer.host}")
                include("libLLVM.dylib", "libunwind.1.dylib")
            }

            // 修改目标 llvm.kt 文件
            val file = project.layout.buildDirectory
                    .dir("nativeInteropStubs/$soName/kotlin/$pkgName/$pkgName.kt")
                    .get().asFile
            val replacements = "private val loadLibrary = loadKonanLibrary(\"${pkgName}stubs\")"
            val lines = file.readLines()
            val insertPosition = lines.indexOfLast {
                it == replacements
            }
            val newText = lines.toMutableList().apply {
                add(insertPosition, "private val loadLLVMLibrary = loadKonanLibrary(\"LLVM\")")
                add(insertPosition + 1, "private val loadUnwindLibrary = loadKonanLibrary(\"unwind.1\")")
            }
            file.toPath().writeLines(newText)

        }
    }
}

val nativeLibs by configurations.creating {
    isCanBeConsumed = true
    isCanBeResolved = false
    attributes {
        attribute(ArtifactTypeDefinition.ARTIFACT_TYPE_ATTRIBUTE, ArtifactTypeDefinition.DIRECTORY_TYPE)
        attribute(TargetWithSanitizer.TARGET_ATTRIBUTE, TargetWithSanitizer.host)
    }
}

artifacts {
    add(nativeLibs.name, layout.buildDirectory.dir("nativelibs/${TargetWithSanitizer.host}")) {
        builtBy(kotlinNativeInterop["llvm"].genTask)
    }
}