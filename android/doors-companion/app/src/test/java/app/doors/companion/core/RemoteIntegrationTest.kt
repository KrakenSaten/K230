// Copyright (c) 2026 Doors authors.
// SPDX-License-Identifier: Apache-2.0
package app.doors.companion.core

import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.async
import kotlinx.coroutines.cancelAndJoin
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.runBlocking
import kotlinx.coroutines.withContext
import kotlinx.coroutines.withTimeout
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonArray
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.put
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertTrue
import org.junit.Assume.assumeTrue
import org.junit.Test
import java.io.BufferedReader
import java.io.InputStreamReader
import java.net.InetSocketAddress
import java.net.Socket

/**
 * Remote start (ADR-019 amendment 4) against the real gatewayd in front of the
 * real shell, through the harness (harness/run-gateway.sh with DOORS_SHELL_BIN,
 * DOORS_CAPTURE_HELPER and DOORS_VISION_HELPER): the unit is locked and no
 * finger touches it from the pairing on. Skipped without a harness.
 */
class RemoteIntegrationTest {
    private val ctlAddr = System.getProperty("doors.gateway.ctl").orEmpty()

    private val transport = object : Transport {
        override suspend fun connect(host: String, port: Int, timeoutMs: Int): Socket = withContext(Dispatchers.IO) {
            // The listener opens with the pairing window, and WSL forwards the port a moment later.
            var last: java.io.IOException? = null
            repeat(8) {
                try {
                    return@withContext Socket().apply { connect(InetSocketAddress(host, port), timeoutMs) }
                } catch (e: java.net.ConnectException) {
                    last = e
                    Thread.sleep(400)
                }
            }
            throw last!!
        }

        override suspend fun probe(port: Int): List<String> = emptyList()
        override fun available() = true
    }

    private fun ctl(method: String, params: JsonObject? = null): JsonObject {
        val (h, p) = ctlAddr.split(":")
        Socket(h, p.toInt()).use { s ->
            s.soTimeout = 30_000
            s.getOutputStream().write((buildJsonObject {
                put("method", method)
                if (params != null) put("params", params)
            }.toString() + "\n").toByteArray())
            val out = Json.parseToJsonElement(BufferedReader(InputStreamReader(s.getInputStream())).readLine()) as JsonObject
            if (out["error"] != null) throw AssertionError("$method: $out")
            return out
        }
    }

    private fun unit(method: String): JsonObject = ctl("harness.unit", buildJsonObject { put("method", method) }).obj("result")!!
    private fun front() = unit("shell.info").let { (if (it.obj("lock")?.bool("locked") == true) "locked " else "") + it.string("current") }

    private suspend fun until(what: String, cond: () -> Boolean) {
        val end = System.currentTimeMillis() + 20_000
        while (!cond()) {
            if (System.currentTimeMillis() > end) throw AssertionError("never: $what")
            delay(50)
        }
    }

    @Test
    fun aLockedUnitIsStartedFromThePhone() = runBlocking {
        assumeTrue("no gateway harness named", ctlAddr.isNotEmpty())
        assumeTrue("the harness runs no real shell", try { unit("shell.info"); true } catch (_: AssertionError) { false })
        val scope = CoroutineScope(Dispatchers.Default + Job())
        ctl("gateway.pair_cancel")
        for (c in ctl("gateway.clients").obj("result")!!.array("clients").filterIsInstance<JsonObject>()) {
            ctl("gateway.revoke", buildJsonObject { put("client", c.string("fingerprint")!!) })
        }
        unit("shell.home")

        val capture = GatewayCapture(pollMs = 500)
        val vision = GatewayVision(pollMs = 500)
        val remote = UnitRemote()
        val session = GatewaySession(transport, TestIdentity.create(), "test", features = listOf(capture, vision, remote), backoff = { 300 })
        var waited = false
        val code = PairingUri.parse(ctl("gateway.pair_begin").obj("result")!!.string("uri")!!)
        val pairing = scope.async { session.pair(code, "Remote phone") { waited = true } }
        withTimeout(10_000) { while (!waited) delay(50) }
        delay(400)
        ctl("gateway.pair_decide", buildJsonObject {
            put("allow", true)
            put("scopes", JsonArray(listOf("status", "mesh_read", "capture_view", "capture_control", "vision", "remote_start").map { JsonPrimitive(it) }))
        })
        val paired = (pairing.await() as PairOutcome.Paired).unit
        val loop = scope.launch { session.run(paired) }
        unit("shell.lock")
        assertEquals("locked home", front())

        // ---- PacketShark: started, stopped and started again ----
        capture.watch(true)
        until("closed, and may be started") { capture.view.value.access == CaptureAccess.CLOSED && capture.view.value.canRemote }
        capture.start("synth0", 300)
        assertEquals(null, capture.view.value.notice)
        until("the capture runs") { capture.view.value.status?.state == CaptureState.CAPTURING }
        assertEquals("packetshark", front())
        until("the phone knows it started") { capture.view.value.request == StartRequest.STARTED }
        assertTrue(capture.view.value.status!!.requestedByCompanion)
        until("its figures move") { (capture.view.value.status?.seen ?: 0) > 100 }
        remote.openRift().let { assertTrue(it, it.contains("not interrupted")) }
        capture.stop()
        until("stopped") { capture.view.value.status?.state == CaptureState.STOPPED }
        // The phone shows it stopped as soon as the unit has taken the word; the helper answers a moment later.
        until("the unit has it stopped") { unit("capture.status").string("state") == "stopped" }
        capture.start("synth0", 900)
        until("the next one runs") { capture.view.value.status?.let { it.state == CaptureState.CAPTURING && it.limitS == 900L } == true }
        capture.stop()
        until("stopped again") { capture.view.value.status?.state == CaptureState.STOPPED }
        capture.watch(false)

        // ---- RIFT and Vision, each from behind the lock ----
        unit("shell.lock")
        assertEquals("RIFT is open on the unit.", remote.openRift())
        assertEquals("rift", front())
        unit("shell.lock")
        vision.watch(true)
        until("Vision is closed, and may be opened") { vision.view.value.access == VisionAccess.CLOSED && vision.view.value.canRemote }
        vision.openOnUnit()
        until("Vision is open") { vision.view.value.access == VisionAccess.OPEN }
        assertEquals("vision", front())
        vision.closeOnUnit()
        until("and closed by the phone that opened it") { vision.view.value.access == VisionAccess.CLOSED }
        assertEquals("home", front())
        assertNotNull(paired)
        loop.cancelAndJoin()
    }
}
