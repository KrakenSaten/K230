// Copyright (c) 2026 Doors authors.
// SPDX-License-Identifier: Apache-2.0
package app.doors.companion.core

import kotlinx.coroutines.TimeoutCancellationException
import kotlinx.coroutines.channels.Channel
import kotlinx.coroutines.flow.collectLatest
import kotlinx.coroutines.withTimeoutOrNull
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.put
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.serialization.json.JsonObject
import java.io.IOException

/** The mesh protocol the unit's radio runs. This app reads messages of MeshCore alone. */
enum class MeshEngine(val wire: String, val word: String) {
    MESHCORE("meshcore", "MeshCore"),
    UMSHNO("umshno", "UMSHNO");

    companion object {
        fun of(wire: String?): MeshEngine? = entries.firstOrNull { it.wire == wire }
    }
}

/** What the unit says of its engine. [canSwitch]: the phone may, and the unit has the other one. */
data class EngineView(val engine: MeshEngine, val switching: Boolean, val failed: Boolean, val canSwitch: Boolean) {
    val other: MeshEngine get() = if (engine == MeshEngine.MESHCORE) MeshEngine.UMSHNO else MeshEngine.MESHCORE
}

/**
 * Remote start (ADR-019 amendment 4): what a phone the unit granted
 * `remote_start` may open there with nobody at it. PacketShark and Vision are
 * opened from their own rooms; RIFT, which this app needs no open screen for,
 * from here.
 */
class UnitRemote(private val pollMs: Long = POLL_MS, private val switchPollMs: Long = SWITCH_POLL_MS) : SessionFeature {
    private val _canOpenRift = MutableStateFlow(false)
    val canOpenRift: StateFlow<Boolean> = _canOpenRift

    private val _engine = MutableStateFlow<EngineView?>(null)

    /** Null while it is not known: no session, no permission to read, or an older Doors. */
    val engine: StateFlow<EngineView?> = _engine
    private val again = Channel<Unit>(Channel.CONFLATED)

    @Volatile
    private var live: GatewayConnection? = null

    override suspend fun run(unit: PairedUnit, conn: GatewayConnection, hello: Hello, scopes: StateFlow<Set<String>>) {
        live = conn
        try {
            scopes.collectLatest {
                val may = SCOPE in it && "mesh_read" in it
                _canOpenRift.value = may
                _engine.value = null
                if ("mesh_read" in it) follow(conn, may)
            }
        } finally {
            live = null
            _engine.value = null
            _canOpenRift.value = false
        }
    }

    private suspend fun follow(conn: GatewayConnection, may: Boolean) {
        while (true) {
            try {
                take(conn.call("mesh_engine.status", timeoutMs = 5_000).result, may)
            } catch (e: GatewayError) {
                if (e.code == GatewayError.UNKNOWN_METHOD) return // an older Doors: not asked again
            } catch (_: TimeoutCancellationException) {
            }
            withTimeoutOrNull(if (_engine.value?.switching == true) switchPollMs else pollMs) { again.receive() }
        }
    }

    private fun take(o: JsonObject, may: Boolean) {
        val engine = MeshEngine.of(o.string("engine")) ?: return
        val available = o.obj("available")
        val v = EngineView(engine, o.string("state") == "running", o.string("state") == "failed", false)
        _engine.value = v.copy(canSwitch = may && available?.bool(v.other.wire) == true)
    }

    /** Asks the unit to run [to]. Null when it has begun, else why not. The unit goes back by itself when the other does not start. */
    suspend fun switchEngine(to: MeshEngine): String? {
        val conn = live ?: return "The unit is not connected."
        return try {
            take(conn.call("mesh_engine.switch", buildJsonObject { put("engine", to.wire) }, 5_000).result, true)
            again.trySend(Unit)
            null
        } catch (e: GatewayError) {
            when (e.code) {
                GatewayError.BUSY -> "The unit is already switching, or its radio is being set up."
                GatewayError.POLICY -> "The unit cannot run ${to.word} now, or already does."
                GatewayError.NOT_PERMITTED -> "The unit has not granted this phone Remote start."
                GatewayError.RATE -> "Too many requests. Wait a little."
                else -> "The unit did not switch."
            }
        } catch (_: TimeoutCancellationException) {
            "The unit did not answer."
        } catch (_: IOException) {
            "The connection was lost."
        }
    }

    /** Shows RIFT on the unit's screen. What came of it, in words. */
    suspend fun openRift(): String {
        val conn = live ?: return "The unit is not connected."
        return try {
            conn.call("rift.open", timeoutMs = 5_000)
            "RIFT is open on the unit."
        } catch (e: GatewayError) {
            when (e.code) {
                GatewayError.POLICY -> "The unit did not open it: an alarm is on its screen."
                GatewayError.BUSY -> "Another app on the unit is recording or capturing, and is not interrupted."
                GatewayError.NOT_PERMITTED -> "The unit has not granted this phone Remote start."
                GatewayError.RATE -> "Too many requests. Wait a little."
                else -> "The unit did not open it."
            }
        } catch (_: TimeoutCancellationException) {
            "The unit did not answer."
        } catch (_: IOException) {
            "The connection was lost."
        }
    }

    companion object {
        const val SCOPE = "remote_start"
        const val POLL_MS = 15_000L
        const val SWITCH_POLL_MS = 1_500L
    }
}
