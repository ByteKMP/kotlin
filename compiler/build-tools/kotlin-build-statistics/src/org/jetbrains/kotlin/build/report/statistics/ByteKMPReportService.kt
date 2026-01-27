/*
 * Copyright 2010-2023 JetBrains s.r.o. and Kotlin Programming Language contributors.
 * Use of this source code is governed by the Apache 2.0 license that can be found in the license/LICENSE.txt file.
 */

package org.jetbrains.kotlin.build.report.statistics

import com.google.gson.Gson
import com.google.gson.annotations.SerializedName
import org.jetbrains.kotlin.buildtools.api.KotlinLogger
import java.io.IOException
import java.io.Serializable
import java.net.HttpURLConnection
import java.net.URL
import java.util.*
import kotlin.system.measureTimeMillis

class ByteKMPReportService : Serializable {
    // 上报地址，可以自行设置，默认为空不上报
    private val url: String = ""

    private var invalidUrl = false
    private var requestPreviousFailed = false

    private fun checkResponseAndLog(connection: HttpURLConnection, log: KotlinLogger) {
        val isResponseBad = connection.responseCode !in 200..299
        if (isResponseBad) {
            val message = "Failed to send statistic to ${connection.url} with ${connection.responseCode}: ${connection.responseMessage}"
            if (!requestPreviousFailed) {
                log.warn(message)
            } else {
                log.debug(message)
            }
            requestPreviousFailed = true
        }
    }

    fun sendData(data: Any, log: KotlinLogger) {
        if (url.isBlank()) {
            return
        }
        val elapsedTime = measureTimeMillis {
            if (invalidUrl) {
                return
            }
            val isCI = System.getenv().getOrDefault("JOB_NAME", "").isNotBlank()
            val queryStr = if(isCI) "?scenario=ci" else "?scenario=local"
            val connection = try {
                URL(url + queryStr).openConnection() as HttpURLConnection
            } catch (e: IOException) {
                log.warn("Unable to open connection to ${url}: ${e.message}")
                invalidUrl = true
                return
            }

            try {
                connection.addRequestProperty("Content-Type", "application/json")
                connection.requestMethod = "POST"
                connection.doOutput = true
                connection.outputStream.use {
                    it.write(Gson().toJson(data).toByteArray())
                }
                connection.connect()
                checkResponseAndLog(connection, log)
            } catch (e: Exception) {
                log.warn("Unexpected exception happened ${e.message}: ${e.stackTrace}")
                checkResponseAndLog(connection, log)
            } finally {
                connection.disconnect()
            }
        }
        log.debug("Report statistic by http takes $elapsedTime ms")
    }

    data class ReportData(
        val name: String,
        val duration: Int,
        val status: Int,
        val value: Int,
        val extra: String,
        @SerializedName("extra_data") val extraData: Map<String, String>,
        @SerializedName("extra_value") val extraValue: Map<String, Int>,
        val tags: List<String>,
        @SerializedName("sub_events") val subEvents: List<Any>,
    )
}
