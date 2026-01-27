/*
 * Copyright 2010-2022 JetBrains s.r.o. and Kotlin Programming Language contributors.
 * Use of this source code is governed by the Apache 2.0 license that can be found in the license/LICENSE.txt file.
 */

package org.jetbrains.kotlin.backend.konan

import org.jetbrains.kotlin.backend.common.serialization.FingerprintHash
import org.jetbrains.kotlin.backend.common.serialization.SerializedIrFileFingerprint
import org.jetbrains.kotlin.cli.common.messages.CompilerMessageSeverity
import org.jetbrains.kotlin.config.CacheBuildConfig
import org.jetbrains.kotlin.config.CommonConfigurationKeys
import org.jetbrains.kotlin.konan.file.File
import org.jetbrains.kotlin.konan.target.CompilerOutputKind
import org.jetbrains.kotlin.library.KotlinLibrary
import org.jetbrains.kotlin.library.isNativeStdlib
import org.jetbrains.kotlin.library.metadata.isCInteropLibrary
import org.jetbrains.kotlin.library.metadata.resolver.TopologicalLibraryOrder
import org.jetbrains.kotlin.library.uniqueName
import org.jetbrains.kotlin.library.unresolvedDependencies
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.ExecutorService
import java.util.concurrent.Executors
import java.util.concurrent.TimeUnit

internal fun KotlinLibrary.getAllTransitiveDependencies(allLibraries: Map<String, KotlinLibrary>): List<KotlinLibrary> {
    val allDependencies = mutableSetOf<KotlinLibrary>()

    fun traverseDependencies(library: KotlinLibrary) {
        library.unresolvedDependencies.forEach {
            val dependency = allLibraries[it.path]!!
            if (dependency !in allDependencies) {
                allDependencies += dependency
                traverseDependencies(dependency)
            }
        }
    }

    traverseDependencies(this)
    return allDependencies.toList()
}

// TODO: deleteRecursively might throw an exception!
class CacheBuilder(
        val konanConfig: KonanConfig,
        val compilationSpawner: CompilationSpawner
) {
    private val configuration = konanConfig.configuration
    private val autoCacheableFrom = configuration.get(KonanConfigKeys.AUTO_CACHEABLE_FROM)!!.map { File(it) }
    private val icEnabled = configuration.get(CommonConfigurationKeys.INCREMENTAL_COMPILATION)!!
    private val includedLibraries = configuration.get(KonanConfigKeys.INCLUDED_LIBRARIES).orEmpty().toSet()
    private val generateTestRunner = configuration.getNotNull(KonanConfigKeys.GENERATE_TEST_RUNNER)

    private val parallelBuildEnabled = (configuration.get(KonanConfigKeys.PARALLEL_BUILD_LIBRARY_CACHE)
            ?: true) && CacheBuildConfig.couldBuildInParallel

    fun needToBuild() = konanConfig.isFinalBinary && konanConfig.ignoreCacheReason == null && (autoCacheableFrom.isNotEmpty() || icEnabled)

    private val allLibraries by lazy { konanConfig.resolvedLibraries.getFullList(TopologicalLibraryOrder) }
    private val uniqueNameToLibrary by lazy { allLibraries.associateBy { it.uniqueName } }
    private val uniqueNameToHash = mutableMapOf<String, FingerprintHash>()

    private val caches = ConcurrentHashMap<KotlinLibrary, CachedLibraries.Cache>()
    private val cacheRootDirectories = ConcurrentHashMap<KotlinLibrary, String>()

    // If libA depends on libB, then dependableLibraries[libB] contains libA.
    private val dependableLibraries = ConcurrentHashMap<KotlinLibrary, MutableList<KotlinLibrary>>()

    // Logging and timing infrastructure for parallel builds
    private val libraryBuildTimes = ConcurrentHashMap<String, Long>()

    // Reusable thread pool for parallel cache building
    // Size is based on available processors to avoid over-subscription
    private val parallelBuildExecutor: ExecutorService by lazy {
        // 编译任务是CPU密集型的，使用较少的线程避免过度竞争
        // 允许通过配置项自定义线程数
        val configuredThreads = configuration.get(KonanConfigKeys.PARALLEL_BUILD_LIBRARY_CACHE_THREADS)
        val cpuCount = Runtime.getRuntime().availableProcessors()

        val threadCount = if (configuredThreads != null && configuredThreads > 0) {
            // 使用用户配置的线程数
            configuredThreads.coerceIn(1, cpuCount)
        } else {
            // 自动计算：经验值 2-4个线程通常比CPU核心数更优
            when {
                cpuCount <= 4 -> 2  // 低核心数：使用2个线程
                cpuCount <= 8 -> 3  // 中核心数：使用3个线程
                else -> 4           // 高核心数：使用4个线程
            }.coerceAtLeast(2)
        }

        logMessage("CPU cores: $cpuCount, Using parallel threads: $threadCount" +
                if (configuredThreads != null) " (user configured)" else " (auto)")

        Executors.newFixedThreadPool(threadCount) { runnable ->
            Thread(runnable).apply {
                name = "cache-builder-${this.id}"
                isDaemon = true
                // 使用正常优先级，避免调度开销
                priority = Thread.NORM_PRIORITY
            }
        }
    }

    // Thread-safe logging with timestamp and thread information
    private fun logMessage(message: String) {
        println("[Konan]$message")
    }

    // Log the end of library cache building
    private fun logLibraryBuildEnd(library: KotlinLibrary, success: Boolean, startTime: Long) {
        val duration = System.currentTimeMillis() - startTime
        libraryBuildTimes[library.libraryName] = duration

        val status = if (success) "COMPLETED" else "FAILED"
        logMessage("$status CACHING [${library.libraryName}] in ${duration}ms")
    }

    // Log level build summary
    private fun logLevelBuildSummary(level: Int, libraryCount: Int, totalDuration: Long) {
        logMessage("Level $level completed: $libraryCount libraries in ${totalDuration}ms (parallel)")
    }

    // Log final build summary
    private fun logFinalBuildSummary(totalLibraries: Int, totalDuration: Long) {
        logMessage("")
        logMessage("=== Cache Build Summary ===")
        logMessage("Total libraries cached: $totalLibraries")
        logMessage("Total time: ${totalDuration}ms")

        if (libraryBuildTimes.isNotEmpty()) {
            logMessage("")
            logMessage("Individual library times:")
            libraryBuildTimes.entries
                    .sortedByDescending { it.value }
                    .forEach { (libName, time) ->
                        logMessage("  $libName: ${time}ms")
                    }
        }
    }

    /**
     * Topologically sort libraries into levels.
     * Libraries at the same level can be built in parallel.
     *
     * @return List of levels, where each level contains libraries that can be built in parallel
     */
    private fun topologicalSort(graph: Map<KotlinLibrary, Set<KotlinLibrary>>): List<List<KotlinLibrary>> {
        val levels = mutableListOf<List<KotlinLibrary>>()

        // 计算入度：一个库的入度 = 有多少个库依赖于它所依赖的库（即它有多少个依赖项）
        // graph[library] 表示 library 依赖的库，所以 graph[library].size 就是入度
        val inDegree = graph.keys.associateWith { library ->
            graph[library]?.size ?: 0
        }.toMutableMap()

        // 构建反向图：dependent -> list of libraries that depend on it
        val reversedGraph = mutableMapOf<KotlinLibrary, MutableSet<KotlinLibrary>>()
        graph.forEach { (library, dependencies) ->
            dependencies.forEach { dependency ->
                reversedGraph.getOrPut(dependency) { mutableSetOf() }.add(library)
            }
        }

        val remaining = graph.keys.toMutableSet()

        while (remaining.isNotEmpty()) {
            // Find all libraries with no remaining dependencies (in-degree = 0)
            val currentLevel = remaining.filter { inDegree[it] == 0 }

            if (currentLevel.isEmpty()) {
                // Circular dependency detected
                configuration.report(
                        CompilerMessageSeverity.ERROR,
                        "Circular dependency detected in libraries: ${remaining.joinToString { it.libraryName }}"
                )
                throw IllegalStateException("Circular dependency in library graph")
            }

            levels.add(currentLevel)
            remaining.removeAll(currentLevel.toSet())

            // Update in-degrees for next iteration
            // 当一个库被处理后，所有依赖于它的库的入度应该减1
            currentLevel.forEach { library ->
                reversedGraph[library]?.forEach { dependent ->
                    inDegree[dependent] = (inDegree[dependent] ?: 0) - 1
                }
            }
        }

        return levels
    }

    /**
     * Build dependency graph for the given libraries.
     * Only considers dependencies within the given library set.
     */
    private fun buildDependencyGraph(libraries: List<KotlinLibrary>): Map<KotlinLibrary, Set<KotlinLibrary>> {
        val librariesSet = libraries.toSet()
        return libraries.associateWith { library ->
            library.unresolvedDependencies
                    .mapNotNull { uniqueNameToLibrary[it.path] }
                    .filter { it in librariesSet }
                    .toSet()
        }
    }


    // Build libraries in parallel, respecting topological ordering
    private fun buildLibrariesInParallel(librariesToBuild: List<KotlinLibrary>,
                                         isExternal: Boolean,
                                         filesToCacheMap: Map<KotlinLibrary, List<String>>) {
        logMessage("buildLibrariesInParallel,librariesToBuild.size:${librariesToBuild.size}")
        if (librariesToBuild.isEmpty()) return

        val buildStartTime = System.currentTimeMillis()
        val dependencyGraph = buildDependencyGraph(librariesToBuild)
        val levels = topologicalSort(dependencyGraph)//TODO 会不会是dependencyGraph就已经满足要求了？
        val maxLevel = levels.size

        logMessage("")
        logMessage("=== Starting Parallel Cache Build ===")
        logMessage("Total libraries to build: ${librariesToBuild.size}")
        logMessage("Dependency levels: ${maxLevel + 1}")

        for ((levelIndex, levelLibraries) in levels.withIndex()) {
            if (levelLibraries.isEmpty()) continue

            val levelStartTime = System.currentTimeMillis()
            logMessage("")
            logMessage("Building level $levelIndex with ${levelLibraries.size} libraries...")

            val futures = levelLibraries.map { library ->
                parallelBuildExecutor.submit {
                    val libStartTime = System.currentTimeMillis()
                    val filesToCache = filesToCacheMap[library] ?: emptyList()
                    try {
                        buildLibraryCache(library, isExternal, filesToCache)

                        logMessage("${library.libraryName} costs (${System.currentTimeMillis() - libStartTime}ms)  in thread:[${Thread.currentThread().name}]")
                        library to true
                    } catch (t: Throwable) {
                        library to false
                    }
                }
            }

            // Wait for all tasks in this level to complete
            futures.forEach { it.get() }

            val levelDuration = System.currentTimeMillis() - levelStartTime
            logLevelBuildSummary(levelIndex, levelLibraries.size, levelDuration)
        }

        val totalDuration = System.currentTimeMillis() - buildStartTime
        logFinalBuildSummary(librariesToBuild.size, totalDuration)
    }

    /**
     * Shutdown the thread pool gracefully.
     * This should be called after all parallel build tasks are completed.
     */
    private fun shutdownThreadPool() {
        if (!parallelBuildExecutor.isShutdown) {
            parallelBuildExecutor.shutdown()
            try {
                if (!parallelBuildExecutor.awaitTermination(30, TimeUnit.SECONDS)) {
                    logMessage("Thread pool did not terminate in time, forcing shutdown...")
                    parallelBuildExecutor.shutdownNow()
                }
            } catch (e: InterruptedException) {
                parallelBuildExecutor.shutdownNow()
                Thread.currentThread().interrupt()
            }
        }
    }

    private fun findAllDependable(libraries: List<KotlinLibrary>): Set<KotlinLibrary> {
        val visited = mutableSetOf<KotlinLibrary>()

        fun dfs(library: KotlinLibrary) {
            visited.add(library)
            dependableLibraries[library]?.forEach {
                if (it !in visited) dfs(it)
            }
        }

        libraries.forEach { if (it !in visited) dfs(it) }
        return visited
    }

    private data class LibraryFile(val library: KotlinLibrary, val file: String) {
        override fun toString() = "${library.uniqueName}|$file"
    }

    private val KotlinLibrary.isExternal
        get() = autoCacheableFrom.any { libraryFile.absolutePath.startsWith(it.absolutePath) }

    fun build() {
        logMessage("CacheBuilder.build() in thread ${Thread.currentThread().name}")
        try {
            buildInternal()
        } finally {
            // Shutdown the thread pool after build completes
            shutdownThreadPool()
        }
    }

    private fun buildInternal() {
        logMessage("Library cache building mode: ${if (parallelBuildEnabled) "PARALLEL" else "SERIAL"}")

        val externalLibrariesToCache = mutableListOf<KotlinLibrary>()
        val icedLibraries = mutableListOf<KotlinLibrary>()

        allLibraries.forEach { library ->
            val isSubjectOfIC = !library.isDefault && !library.isExternal && !library.isNativeStdlib
            val cache = konanConfig.cachedLibraries.getLibraryCache(library, allowIncomplete = isSubjectOfIC)
            cache?.let {
                caches[library] = it
                cacheRootDirectories[library] = it.rootDirectory
            }
            if (isSubjectOfIC) {
                icedLibraries += library
            } else {
                if (cache == null) externalLibrariesToCache += library
            }
            library.unresolvedDependencies.forEach {
                val dependency = uniqueNameToLibrary[it.path]!!
                dependableLibraries.getOrPut(dependency) { mutableListOf() }.add(library)
            }
        }

        // Build external libraries
        if (externalLibrariesToCache.isNotEmpty()) {
            if (parallelBuildEnabled) {
                buildLibrariesInParallel(externalLibrariesToCache, true, emptyMap())
            } else {
                // Serial build (legacy behavior)
                externalLibrariesToCache.forEach { buildLibraryCache(it, true, emptyList()) }
            }
        }

        if (!icEnabled) return

        // Every library dependable on one of the changed external libraries needs its cache to be fully rebuilt.
        val needFullRebuild = findAllDependable(externalLibrariesToCache)

        val libraryFilesWithFqNames = mutableMapOf<KotlinLibrary, List<FileWithFqName>>()

        val changedFiles = mutableListOf<LibraryFile>()
        val removedFiles = mutableListOf<LibraryFile>()
        val addedFiles = mutableListOf<LibraryFile>()
        val reversedPerFileDependencies = mutableMapOf<LibraryFile, MutableList<LibraryFile>>()
        val reversedWholeLibraryDependencies = mutableMapOf<KotlinLibrary, MutableList<LibraryFile>>()
        for (library in icedLibraries) {
            if (library in needFullRebuild) continue
            val cache = caches[library] ?: continue
            if (cache !is CachedLibraries.Cache.PerFile) {
                require(library.isCInteropLibrary())
                continue
            }

            val libraryCacheRootDir = File(cache.path)
            val cachedFiles = libraryCacheRootDir.listFiles.map { it.name }

            val actualFilesWithFqNames = library.getFilesWithFqNames()
            libraryFilesWithFqNames[library] = actualFilesWithFqNames
            val actualFiles = actualFilesWithFqNames.withIndex()
                    .associate { CacheSupport.cacheFileId(it.value.fqName, it.value.filePath) to it.index }
                    .toMutableMap()

            for (cachedFile in cachedFiles) {
                val libraryFile = LibraryFile(library, cachedFile)
                val fileIndex = actualFiles[cachedFile]
                if (fileIndex == null) {
                    removedFiles.add(libraryFile)
                } else {
                    actualFiles.remove(cachedFile)
                    val actualContentHash = SerializedIrFileFingerprint(library, fileIndex).fileFingerprint
                    val previousContentHash = FingerprintHash.fromByteArray(cache.getFileHash(cachedFile))
                    if (previousContentHash != actualContentHash)
                        changedFiles.add(libraryFile)

                    val dependencies = cache.getFileDependencies(cachedFile)
                    for (dependency in dependencies) {
                        val dependentLibrary = uniqueNameToLibrary[dependency.libName]
                                ?: error("Unknown dependent library ${dependency.libName}")
                        when (val kind = dependency.kind) {
                            is DependenciesTracker.DependencyKind.WholeModule ->
                                reversedWholeLibraryDependencies.getOrPut(dependentLibrary) { mutableListOf() }.add(libraryFile)
                            is DependenciesTracker.DependencyKind.CertainFiles ->
                                kind.files.forEach {
                                    reversedPerFileDependencies.getOrPut(LibraryFile(dependentLibrary, it)) { mutableListOf() }.add(libraryFile)
                                }
                        }
                    }
                }
            }
            for (newFile in actualFiles.keys)
                addedFiles.add(LibraryFile(library, newFile))
        }

        configuration.report(CompilerMessageSeverity.LOGGING, "IC analysis results")
        configuration.report(CompilerMessageSeverity.LOGGING, "    CACHED:")
        icedLibraries.filter { caches[it] != null }.forEach { configuration.report(CompilerMessageSeverity.LOGGING, "        ${it.libraryName}") }
        configuration.report(CompilerMessageSeverity.LOGGING, "    CLEAN BUILD:")
        icedLibraries.filter { caches[it] == null }.forEach { configuration.report(CompilerMessageSeverity.LOGGING, "        ${it.libraryName}") }
        configuration.report(CompilerMessageSeverity.LOGGING, "    FULL REBUILD:")
        icedLibraries.filter { it in needFullRebuild }.forEach { configuration.report(CompilerMessageSeverity.LOGGING, "        ${it.libraryName}") }
        configuration.report(CompilerMessageSeverity.LOGGING, "    ADDED FILES:")
        addedFiles.forEach { configuration.report(CompilerMessageSeverity.LOGGING, "        $it") }
        configuration.report(CompilerMessageSeverity.LOGGING, "    REMOVED FILES:")
        removedFiles.forEach { configuration.report(CompilerMessageSeverity.LOGGING, "        $it") }
        configuration.report(CompilerMessageSeverity.LOGGING, "    CHANGED FILES:")
        changedFiles.forEach { configuration.report(CompilerMessageSeverity.LOGGING, "        $it") }

        val dirtyFiles = mutableSetOf<LibraryFile>()

        fun dfs(libraryFile: LibraryFile) {
            dirtyFiles += libraryFile
            reversedPerFileDependencies[libraryFile]?.forEach {
                if (it !in dirtyFiles) dfs(it)
            }
        }

        removedFiles.forEach {
            if (it !in dirtyFiles) dfs(it)
        }
        changedFiles.forEach {
            if (it !in dirtyFiles) dfs(it)
        }
        dirtyFiles.addAll(addedFiles)

        removedFiles.forEach {
            dirtyFiles.remove(it)
            File(caches[it.library]!!.rootDirectory).child(it.file).deleteRecursively()
        }

        val groupedDirtyFiles = dirtyFiles.groupBy { it.library }
        configuration.report(CompilerMessageSeverity.LOGGING, "    DIRTY FILES:")
        groupedDirtyFiles.values.flatten().forEach {
            configuration.report(CompilerMessageSeverity.LOGGING, "        $it")
        }

        // Build incremental compilation libraries
        if (parallelBuildEnabled) {
            // Prepare libraries to build with their file lists
            val icLibrariesToBuild = mutableListOf<KotlinLibrary>()
            val filesToCacheMap = mutableMapOf<KotlinLibrary, List<String>>()
            for (library in icedLibraries) {
                val filesToCache = groupedDirtyFiles[library]?.let { libraryFiles ->
                    val filesWithFqNames = libraryFilesWithFqNames[library]!!.associateBy {
                        CacheSupport.cacheFileId(it.fqName, it.filePath)
                    }
                    libraryFiles.map { filesWithFqNames[it.file]!!.filePath }
                }.orEmpty()

                when {
                    library in needFullRebuild -> {
                        icLibrariesToBuild.add(library)
                        filesToCacheMap[library] = emptyList()
                    }
                    caches[library] == null || filesToCache.isNotEmpty() -> {
                        icLibrariesToBuild.add(library)
                        filesToCacheMap[library] = filesToCache
                    }
                }
            }

            if (icLibrariesToBuild.isNotEmpty()) {
                buildLibrariesInParallel(icLibrariesToBuild, false, filesToCacheMap)
            }
        } else {
            // Serial build (legacy behavior)
            for (library in icedLibraries) {
                val filesToCache = groupedDirtyFiles[library]?.let { libraryFiles ->
                    val filesWithFqNames = libraryFilesWithFqNames[library]!!.associateBy {
                        CacheSupport.cacheFileId(it.fqName, it.filePath)
                    }
                    libraryFiles.map { filesWithFqNames[it.file]!!.filePath }
                }.orEmpty()

                when {
                    library in needFullRebuild -> buildLibraryCache(library, false, emptyList())
                    caches[library] == null || filesToCache.isNotEmpty() -> buildLibraryCache(library, false, filesToCache)
                }
            }
        }
    }

    private fun buildLibraryCache(library: KotlinLibrary, isExternal: Boolean, filesToCache: List<String>) {
        logMessage("buildLibraryCache for ${library.libraryName} in thread ${Thread.currentThread().name}")
        val startTime = System.currentTimeMillis()
        val dependencies = library.getAllTransitiveDependencies(uniqueNameToLibrary)
        val dependencyCaches = dependencies.map {
            cacheRootDirectories[it] ?: run {
                configuration.report(CompilerMessageSeverity.LOGGING,
                        "SKIPPING ${library.libraryName} as some of the dependencies aren't cached")
                return
            }
        }

        configuration.report(CompilerMessageSeverity.LOGGING, "CACHING ${library.libraryName}")
        filesToCache.forEach { configuration.report(CompilerMessageSeverity.LOGGING, "    $it") }

        // Produce monolithic caches for external libraries for now.
        val makePerFileCache = !isExternal && !library.isCInteropLibrary()

        val libraryCacheDirectory = when {
            library.isDefault || library.isNativeStdlib -> konanConfig.systemCacheDirectory
            isExternal -> CachedLibraries.computeLibraryCacheDirectory(
                    konanConfig.autoCacheDirectory, library, uniqueNameToLibrary, uniqueNameToHash)
            else -> konanConfig.incrementalCacheDirectory!!
        }
        val libraryCache = libraryCacheDirectory.child(
                if (makePerFileCache)
                    CachedLibraries.getPerFileCachedLibraryName(library)
                else
                    CachedLibraries.getCachedLibraryName(library)
        )
        try {
            // TODO: Run monolithic cache builds in parallel.
            libraryCacheDirectory.mkdirs()
            compilationSpawner.spawn(konanConfig.additionalCacheFlags /* TODO: Some way to put them directly to CompilerConfiguration? */) {
                val libraryPath = library.libraryFile.absolutePath
                val libraries = dependencies.filter { !it.isDefault }.map { it.libraryFile.absolutePath }
                val cachedLibraries = dependencies.zip(dependencyCaches).associate { it.first.libraryFile.absolutePath to it.second }
                configuration.report(CompilerMessageSeverity.LOGGING, "    dependencies:\n        " +
                        libraries.joinToString("\n        "))
                configuration.report(CompilerMessageSeverity.LOGGING, "    caches used:\n        " +
                        cachedLibraries.entries.joinToString("\n        ") { "${it.key}: ${it.value}" })
                configuration.report(CompilerMessageSeverity.LOGGING, "    cache dir: " +
                        libraryCacheDirectory.absolutePath)

                logMessage("    cache dir: " +
                        libraryCacheDirectory.absolutePath)

                setupCommonOptionsForCaches(konanConfig)
                put(KonanConfigKeys.PRODUCE, CompilerOutputKind.STATIC_CACHE)
                // CHECK_DEPENDENCIES is computed based on outputKind, which is overwritten in the line above
                // So we have to change CHECK_DEPENDENCIES accordingly, otherwise they might not be downloaded (see KT-67547)
                put(KonanConfigKeys.CHECK_DEPENDENCIES, true)
                put(KonanConfigKeys.LIBRARY_TO_ADD_TO_CACHE, libraryPath)
                put(KonanConfigKeys.NODEFAULTLIBS, true)
                put(KonanConfigKeys.NOENDORSEDLIBS, true)
                put(KonanConfigKeys.NOSTDLIB, true)
                put(KonanConfigKeys.LIBRARY_FILES, libraries)
                if (generateTestRunner != TestRunnerKind.NONE && libraryPath in includedLibraries) {
                    put(KonanConfigKeys.GENERATE_TEST_RUNNER, generateTestRunner)
                    put(KonanConfigKeys.INCLUDED_LIBRARIES, listOf(libraryPath))
                    configuration.get(KonanConfigKeys.TEST_DUMP_OUTPUT_PATH)?.let { put(KonanConfigKeys.TEST_DUMP_OUTPUT_PATH, it) }
                }
                put(KonanConfigKeys.CACHED_LIBRARIES, cachedLibraries)
                put(KonanConfigKeys.CACHE_DIRECTORIES, listOf(libraryCacheDirectory.absolutePath))
                put(KonanConfigKeys.MAKE_PER_FILE_CACHE, makePerFileCache)
                if (filesToCache.isNotEmpty())
                    put(KonanConfigKeys.FILES_TO_CACHE, filesToCache)
            }
            cacheRootDirectories[library] = libraryCache.absolutePath
            logLibraryBuildEnd(library, success = true, startTime)
        } catch (t: Throwable) {
            logLibraryBuildEnd(library, success = false, startTime)
            configuration.report(CompilerMessageSeverity.LOGGING, "${t.message}\n${t.stackTraceToString()}")
            configuration.report(CompilerMessageSeverity.WARNING,
                    "Failed to build cache: ${t.message}\n${t.stackTraceToString()}\n" +
                            "Falling back to not use cache for ${library.libraryName}")

            libraryCache.deleteRecursively()
        }
    }
}
