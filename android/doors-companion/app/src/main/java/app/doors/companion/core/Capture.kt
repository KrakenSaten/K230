// Copyright (c) 2026 Doors authors.
// SPDX-License-Identifier: Apache-2.0
package app.doors.companion.core

import kotlinx.coroutines.flow.StateFlow
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.longOrNull

/*
 * PacketShark as a paired phone may see it (gateway.md section 9, ADR-016
 * amendment 1, which is PROPOSED): the capture's state and aggregate figures,
 * and nothing that names a host. Everything here is built from counts, rates
 * and sizes. The parser takes the fields it knows by name and keeps nothing
 * else of an answer, so a field that should never have been sent cannot reach
 * a screen or a store through it.
 */

enum class CaptureState(val wire: String) {
    IDLE("idle"), CAPTURING("capturing"), HOLD("hold"), SAVING("saving"), STOPPED("stopped"), ENDED("ended");

    /** A capture exists and can be held or stopped. */
    val running: Boolean get() = this == CAPTURING || this == HOLD

    companion object {
        fun of(wire: String?): CaptureState? = entries.firstOrNull { it.wire == wire }
    }
}

/** The eight classes PacketShark sorts frames into, in its own order. */
enum class TrafficClass(val wire: String, val word: String) {
    TCP("tcp", "TCP"), UDP("udp", "UDP"), DNS("dns", "DNS"), DHCP("dhcp", "DHCP"),
    ARP("arp", "ARP"), ICMP("icmp", "ICMP"), IPV6("ipv6", "IPv6"), OTHER("other", "Other"),
}

/** PacketShark's six findings, in the order `findings[]` carries their totals. */
enum class CaptureSignal(val word: String) {
    RETRANS("Retrans"), TCP_RST("TCP reset"), DNS_FAIL("DNS fail"),
    UNREACH("Unreach"), NO_ANSWER("No answer"), NO_DNS_REPLY("No DNS reply"),
}

/** The DNS and TCP diagnosis: totals since START. A figure the unit did not send is zero. */
data class CaptureDiag(
    val dnsQueries: Long = 0, val dnsRetries: Long = 0, val dnsAnswered: Long = 0, val dnsLate: Long = 0,
    val dnsNoReply: Long = 0, val dnsWaiting: Long = 0,
    val dnsNxdomain: Long = 0, val dnsServfail: Long = 0, val dnsRefused: Long = 0,
    val dnsRttSumUs: Long = 0, val dnsRttMaxUs: Long = 0,
    val tcpAttempts: Long = 0, val tcpConnected: Long = 0, val tcpTimed: Long = 0,
    val tcpHsSumUs: Long = 0, val tcpHsMaxUs: Long = 0,
    val tcpRefused: Long = 0, val tcpAborted: Long = 0,
) {
    /** Mean DNS response time in microseconds, over the answers that were timed; null when there are none. */
    val dnsRttAvgUs: Long? get() = dnsAnswers.takeIf { it > 0 }?.let { dnsRttSumUs / it }
    val tcpHsAvgUs: Long? get() = tcpTimed.takeIf { it > 0 }?.let { tcpHsSumUs / it }

    /** Answers seen, on time or late. */
    val dnsAnswers: Long get() = dnsAnswered + dnsLate

    /**
     * Answers that were errors: SERVFAIL and REFUSED (the unit's other error
     * codes are not sent). A warning on the unit. NXDOMAIN is not one of them:
     * it is a confirmed answer, not a network fault ([dnsNxdomain], a note).
     */
    val dnsErrorAnswers: Long get() = dnsServfail + dnsRefused

    /**
     * Queries with no answer seen within 5 s. Not proof of a DNS failure: the
     * query or its answer may have been lost, or the answer passed another
     * interface. A warning on the unit, never counted as a failure here.
     */
    val dnsUnanswered: Long get() = dnsNoReply
}

/**
 * How the unit grades what it observed (apps/packetshark/psk_model.c dns_sev
 * and tcp_sev; docs/apps/PACKETSHARK.md section 4b): a capture observes, it
 * does not judge, so there is no error grade. [NONE]: nothing to grade yet.
 */
enum class Severity { NONE, OK, NOTE, WARN }

/** One line of what was observed, with the unit's grade for it. */
data class Observation(val text: String, val severity: Severity)

/** One `capture.status` answer or `capture.stats` event. */
data class CaptureStatus(
    /** False when PacketShark is not the app in front on the unit: nothing else is known then. */
    val available: Boolean,
    val state: CaptureState = CaptureState.IDLE,
    val reason: String = "none",
    val iface: String = "",
    val fullBytes: Boolean = false,
    val elapsedMs: Long = 0,
    /** The capture's own time limit in seconds; 0 is none. */
    val limitS: Long = 0,
    val seen: Long = 0,
    val stored: Long = 0,
    val held: Long = 0,
    val kernelDrops: Long = 0,
    val ifaceDrops: Long = 0,
    val shed: Long = 0,
    val bytes: Long = 0,
    val pps: Long = 0,
    val bps: Long = 0,
    val fillPermille: Int = 0,
    /** Frames per class since START, indexed by [TrafficClass.ordinal]. */
    val classes: List<Long> = ZERO_CLASSES,
    /** Findings since START, indexed by [CaptureSignal.ordinal]. */
    val findings: List<Long> = ZERO_SIGNALS,
    val diag: CaptureDiag = CaptureDiag(),
    val requestedByCompanion: Boolean = false,
) {
    val drops: Long get() = kernelDrops + ifaceDrops + shed

    /** SYNs with nothing back within 3 s ([CaptureSignal.NO_ANSWER]): a warning, not proof of a fault. */
    val tcpUnanswered: Long get() = findings.getOrElse(CaptureSignal.NO_ANSWER.ordinal) { 0L }

    /**
     * What the DNS diagnosis observed, as the unit says it: no percentage and
     * no verdict. An error answer (SERVFAIL, REFUSED), a query not answered
     * here and an answer of a second or more are warnings; a name not found
     * (NXDOMAIN), a query asked again and a late answer are notes.
     */
    fun dnsObservation(): Observation {
        val d = diag
        if (d.dnsQueries == 0L && d.dnsAnswers == 0L) return Observation("No queries seen", Severity.NONE)
        val parts = buildList {
            if (d.dnsErrorAnswers > 0) add(count(d.dnsErrorAnswers, "error answer", "error answers"))
            if (d.dnsUnanswered > 0) add("${d.dnsUnanswered} not answered here · not proof")
            if (d.dnsRttMaxUs >= SLOW_DNS_US) add("an answer took 1 s or more")
            if (d.dnsNxdomain > 0) add(count(d.dnsNxdomain, "name not found", "names not found"))
            if (d.dnsRetries > 0) add("${d.dnsRetries} asked again")
        }
        val text = parts.ifEmpty { listOf(if (d.dnsAnswers > 0) "Answers seen" else "Waiting for answers") }
        val sev = when {
            d.dnsErrorAnswers > 0 || d.dnsUnanswered > 0 || d.dnsRttMaxUs >= SLOW_DNS_US -> Severity.WARN
            d.dnsNxdomain > 0 || d.dnsRetries > 0 || d.dnsLate > 0 -> Severity.NOTE
            d.dnsAnswers > 0 -> Severity.OK
            else -> Severity.NONE
        }
        return Observation(text.joinToString("  ·  "), sev)
    }

    /**
     * What the TCP diagnosis observed, as the unit says it. A SYN not answered
     * and a reset of an open connection are warnings; a refused connection is
     * a note: the host answered, so it is reachable - not a network fault.
     * (Retransmissions are not graded here: the unit grades them against
     * segment counts a companion is not sent.)
     */
    fun tcpObservation(): Observation {
        val d = diag
        if (d.tcpAttempts == 0L && d.tcpConnected == 0L && tcpUnanswered == 0L) {
            return Observation("No new connections seen", Severity.NONE)
        }
        val parts = buildList {
            if (tcpUnanswered > 0) add("${count(tcpUnanswered, "SYN", "SYNs")} not answered · not proof")
            if (d.tcpAborted > 0) add("${count(d.tcpAborted, "reset", "resets")} while open")
            if (d.tcpRefused > 0) add("${d.tcpRefused} refused · host reachable")
        }
        val text = parts.ifEmpty { listOf(if (d.tcpConnected > 0) "Connections opened" else "Waiting for a connection") }
        val sev = when {
            tcpUnanswered > 0 || d.tcpAborted > 0 -> Severity.WARN
            d.tcpRefused > 0 -> Severity.NOTE
            d.tcpConnected > 0 -> Severity.OK
            else -> Severity.NONE
        }
        return Observation(text.joinToString("  ·  "), sev)
    }

    companion object {
        /** The unit's own mark for a slow answer (psk_model.c dns_sev). */
        const val SLOW_DNS_US = 1_000_000L

        private fun count(n: Long, one: String, many: String) = "$n ${if (n == 1L) one else many}"

        val ZERO_CLASSES: List<Long> = List(TrafficClass.entries.size) { 0L }
        val ZERO_SIGNALS: List<Long> = List(CaptureSignal.entries.size) { 0L }
        private val REASONS = setOf("none", "user", "left", "limit", "link", "helper_crashed", "helper_hung", "refused", "timeout", "end", "error")
        private val IFACE = Regex("[a-z][a-z0-9]{0,14}")

        /**
         * Reads the fields of gateway.md section 9, by name. A count is never
         * negative, a word is one of the words the contract lists, and an
         * interface name is an interface name: what does not fit is left at
         * its default rather than shown.
         */
        fun parse(o: JsonObject, event: Boolean = false): CaptureStatus {
            // An answer says whether PacketShark is there. A `capture.stats` event is only sent while it is.
            if (o.bool("available") == false || (!event && o.bool("available") != true)) return CaptureStatus(available = false)
            fun n(key: String) = (o.long(key) ?: 0).coerceAtLeast(0)
            val cls = o.obj("classes")
            val d = o.obj("diag")
            fun dn(key: String) = (d?.long(key) ?: 0).coerceAtLeast(0)
            val found = o.array("findings").map { ((it as? JsonPrimitive)?.takeIf { p -> !p.isString }?.longOrNull ?: 0).coerceAtLeast(0) }
            return CaptureStatus(
                available = true,
                state = CaptureState.of(o.string("state")) ?: CaptureState.IDLE,
                reason = o.string("reason")?.takeIf { it in REASONS } ?: "none",
                iface = o.string("iface")?.takeIf { IFACE.matches(it) }.orEmpty(),
                fullBytes = o.string("keep") == "full",
                elapsedMs = n("elapsed_ms"),
                limitS = n("limit_s"),
                seen = n("seen"), stored = n("stored"), held = n("held"),
                kernelDrops = n("kernel_drops"), ifaceDrops = n("iface_drops"), shed = n("shed"),
                bytes = n("bytes"), pps = n("pps"), bps = n("bps"),
                fillPermille = n("fill_permille").coerceAtMost(1000).toInt(),
                classes = TrafficClass.entries.map { (cls?.long(it.wire) ?: 0).coerceAtLeast(0) },
                findings = CaptureSignal.entries.map { found.getOrElse(it.ordinal) { 0L } },
                diag = CaptureDiag(
                    dnsQueries = dn("dns_queries"), dnsRetries = dn("dns_retries"), dnsAnswered = dn("dns_answered"),
                    dnsLate = dn("dns_late"), dnsNoReply = dn("dns_noreply"), dnsWaiting = dn("dns_waiting"),
                    dnsNxdomain = dn("dns_nxdomain"), dnsServfail = dn("dns_servfail"), dnsRefused = dn("dns_refused"),
                    dnsRttSumUs = dn("dns_rtt_sum_us"), dnsRttMaxUs = dn("dns_rtt_max_us"),
                    tcpAttempts = dn("tcp_attempts"), tcpConnected = dn("tcp_connected"), tcpTimed = dn("tcp_timed"),
                    tcpHsSumUs = dn("tcp_hs_sum_us"), tcpHsMaxUs = dn("tcp_hs_max_us"),
                    tcpRefused = dn("tcp_refused"), tcpAborted = dn("tcp_aborted"),
                ),
                requestedByCompanion = o.bool("requested_by_companion") == true,
            )
        }
    }
}

/** One second of the traffic graph, made on the phone from two consecutive readings. */
data class CaptureSample(
    val elapsedMs: Long,
    val pps: Long,
    val bps: Long,
    /** Frames per second per class, indexed by [TrafficClass.ordinal]. */
    val classes: List<Long>,
    val drops: Long,
)

/** Why the figures are, or are not, there. */
enum class CaptureAccess {
    /** No session with the unit. */
    OFFLINE,

    /** The unit's gateway does not serve capture (no `capture` capability). */
    NOT_SERVED,

    /** The unit has not granted this phone `capture_view`. */
    NOT_GRANTED,

    /** Asked; no answer yet. */
    WAITING,

    /** PacketShark is not the app in front on the unit (`available: false`). */
    CLOSED,

    /** The figures are being read. */
    OPEN,
}

/**
 * Where a start stands. [SHOWN]: a request, which starts nothing until a
 * person taps START on the unit. [STARTING]: a start of a phone with Remote
 * start, which the unit has taken.
 */
enum class StartRequest { NONE, SHOWN, STARTING, STARTED, REFUSED, TIMED_OUT }

enum class CaptureCommand { HOLD, RESUME, STOP, REQUEST_START, START, OPEN }

/** What a screen needs, whoever made it. [simulated] is never true for figures read from a unit. */
data class CaptureView(
    val simulated: Boolean = false,
    val access: CaptureAccess = CaptureAccess.OFFLINE,
    /** The unit granted `capture_control` as well. */
    val canControl: Boolean = false,
    /** The unit granted `remote_start`: PacketShark is opened, and with [canControl] a capture started, with nobody at the unit. */
    val canRemote: Boolean = false,
    /** PacketShark is not in front, and a capture goes on behind another screen (ADR-016 amendment 11). */
    val background: Boolean = false,
    val status: CaptureStatus? = null,
    /** The last [CaptureFeed.KEPT] seconds, oldest first. Memory only. */
    val history: List<CaptureSample> = emptyList(),
    val readAtMs: Long = 0,
    /** A command that is waiting for the unit's answer. */
    val busy: CaptureCommand? = null,
    /** Why the last command did nothing, in words for a person; null when it worked or none was given. */
    val notice: String? = null,
    val request: StartRequest = StartRequest.NONE,
    val requestAtMs: Long = 0,
)

/**
 * A source of capture figures and the three things a phone may ask for. The
 * screen is written against this: the gateway reader and the labelled
 * simulation are both one of these.
 */
interface CaptureSource {
    val view: StateFlow<CaptureView>

    /**
     * The figures are on screen, or no longer. They are read only while they
     * are shown: the unit marks a companion that reads them (ADR-016 rule 20),
     * and the mark should be true.
     */
    fun watch(on: Boolean)

    suspend fun hold(on: Boolean)
    suspend fun stop()

    /** Asks the unit to show its start sheet. [limitS] is one of [CaptureLimits]. */
    suspend fun requestStart(iface: String, limitS: Int)

    /** Starts a capture with nobody at the unit. Only with [CaptureView.canRemote]. */
    suspend fun start(iface: String, limitS: Int)

    /** Opens PacketShark on the unit. Only with [CaptureView.canRemote]. */
    suspend fun open()

    fun dismissNotice()
}

/** What a request may ask for, and how often (ADR-016 rule 1a; gateway.md section 9). */
object CaptureLimits {
    val LIMITS_S = listOf(300, 900, 3600)
    const val REQUEST_EVERY_MS = 30_000L
    const val SHEET_MS = 60_000L
    /** What the gateway takes: the kind and number of an interface, as a status may show it. */
    private val IFACE = Regex("(eth|wlan|usb|synth)[0-9]{1,2}")

    fun ifaceOk(name: String) = IFACE.matches(name)
}

/**
 * Turns readings into a view: keeps the newest, and makes the graph's seconds
 * from the difference between two of them. Pure, so the gateway reader, the
 * simulation and the tests share it.
 */
class CaptureFeed {
    private var last: CaptureStatus? = null
    private val samples = ArrayDeque<CaptureSample>()

    fun reset() {
        last = null
        samples.clear()
    }

    val history: List<CaptureSample> get() = samples.toList()

    /** Takes a reading. Returns true when it added a second to the graph. */
    fun take(s: CaptureStatus): Boolean {
        // A reading from while PacketShark was not in front is no baseline: the next one starts afresh.
        val before = last?.takeIf { it.available }
        last = s
        if (!s.available || s.state == CaptureState.IDLE) {
            samples.clear()
            return false
        }
        // Another capture began: the graph begins again with it.
        if (before != null && (s.elapsedMs < before.elapsedMs || s.seen < before.seen)) samples.clear()
        if (s.state != CaptureState.CAPTURING && s.state != CaptureState.HOLD) return false
        val dt = if (before == null) 0 else s.elapsedMs - before.elapsedMs
        // The first reading has nothing to be compared with, and two readings
        // of the same moment (an answer and an event) are one second, not two.
        if (before == null || dt < MIN_STEP_MS) {
            if (before != null && dt in 0 until MIN_STEP_MS) last = before
            return false
        }
        val perClass = s.classes.indices.map { i -> ((s.classes[i] - before.classes[i]).coerceAtLeast(0) * 1000 / dt) }
        samples += CaptureSample(s.elapsedMs, s.pps, s.bps, perClass, (s.drops - before.drops).coerceAtLeast(0))
        while (samples.size > KEPT) samples.removeFirst()
        return true
    }

    companion object {
        const val KEPT = 120
        const val MIN_STEP_MS = 400L
    }
}
