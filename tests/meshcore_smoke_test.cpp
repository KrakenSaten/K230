/*
 * protocols/meshcore: two nodes, one in-memory air.
 *
 * Node A and node B are each a full BaseChatMesh over the portable core and
 * the Linux port, joined by test_support/mc_fake_radio.h. Nothing here is
 * mocked except the radio and the clock: the adverts are really signed, the
 * shared secret is a real X25519 agreement, the messages are really
 * AES-128-encrypted and MAC'd, and both nodes really parse what the other
 * one put on the air.
 *
 * What it proves: the protocol core encodes, signs, routes, decrypts and
 * verifies correctly, and the whole of it runs in an ordinary Linux process
 * with no LVGL, no RadioLib, no Arduino runtime and no hardware.
 *
 * What it does NOT prove: anything about radio behaviour. The fake air is
 * lossless, collision-free, instantaneous and has no range. Over-the-air
 * interoperability with real MeshCore hardware is the accepted P0 gate,
 * docs/hardware/MESHCORE_INTEROP_GATE.md, not this file.
 *
 * Built and run by protocols/meshcore/Makefile:
 *   make meshcore-core-test        (from the top of the repository)
 *
 * Copyright (c) 2026 PocketOS authors.
 * SPDX-License-Identifier: Apache-2.0
 */
#include <stdio.h>
#include <string.h>

#include <helpers/BaseChatMesh.h>
#include <helpers/SimpleMeshTables.h>
#include <helpers/StaticPoolPacketManager.h>

#include "mc_fake_radio.h"
#include "mc_port.h"

static int failed;
static int checks;

static void check(const char* name, bool ok) {
  printf("%s %s\n", ok ? "ok  " : "FAIL", name);
  checks++;
  failed += !ok;
}

/* ---- a node -------------------------------------------------------------
 *
 * BaseChatMesh leaves the presentation decisions to its subclass: what to do
 * with a discovered contact, what an ACK means, how long to wait. On a
 * device that subclass is the firmware's UI task. Here it is a recorder -
 * it remembers what happened and decides nothing - which is exactly the
 * boundary this task is establishing. No RIFT UI code is involved.
 */
class TestNode : public BaseChatMesh {
public:
  const char* label;

  int contacts_discovered;
  int messages_received;
  int acks_matched;
  int paths_updated;
  int send_timeouts;

  char last_text[MAX_TEXT_LEN + 1];
  char last_sender[32];
  uint32_t last_msg_timestamp;

  /* What sendMessage() told us to expect back. */
  uint32_t expected_ack;
  bool awaiting_ack;

  int channel_messages;
  char last_channel_text[MAX_TEXT_LEN + 1];
  uint8_t last_channel_secret[PUB_KEY_SIZE];
  uint8_t last_channel_hash;
  uint32_t last_channel_timestamp;

  /* Set only by the crafted-PATH case at the end of this file. */
  bool record_raw_path;
  uint8_t observed_extra_len;
  uint8_t observed_extra_type;
  int raw_paths_seen;

  TestNode(const char* lbl, mesh::Radio& radio, mesh::MillisecondClock& ms, mesh::RNG& rng,
           mesh::RTCClock& rtc, mesh::PacketManager& mgr, mesh::MeshTables& tables)
      : BaseChatMesh(radio, ms, rng, rtc, mgr, tables), label(lbl) {
    contacts_discovered = messages_received = acks_matched = paths_updated = send_timeouts = 0;
    last_text[0] = 0;
    last_sender[0] = 0;
    last_msg_timestamp = 0;
    expected_ack = 0;
    awaiting_ack = false;
    channel_messages = 0;
    last_channel_text[0] = 0;
    memset(last_channel_secret, 0, sizeof(last_channel_secret));
    last_channel_hash = 0;
    last_channel_timestamp = 0;
    record_raw_path = false;
    observed_extra_len = 0;
    observed_extra_type = 0;
    raw_paths_seen = 0;
  }

  /* The found contact is copied into a per-node slot. It must NOT be a
   * function-static: that is one object shared by every node in the process,
   * and node B's lookup would overwrite what node A was just handed. */
  ContactInfo _found;

  ContactInfo* contactByName(const char* name) {
    ContactInfo c;
    ContactsIterator it = startContactsIterator();
    while (it.hasNext(this, c)) {
      if (strcmp(c.name, name) == 0) { _found = c; return &_found; }
    }
    return NULL;
  }

  /* A PATH packet built by hand, for the hardening-debt case at the end of
   * this file. Mesh::createDatagram() refuses PAYLOAD_TYPE_PATH (Mesh.cpp:489
   * accepts only TXT_MSG, REQ and RESPONSE) and Mesh::createPathReturn()
   * builds a self-consistent payload, so neither can produce the malformed
   * inner payload the defect needs. This assembles the same envelope
   * createDatagram() does - dest hash, src hash, then encryptThenMAC with the
   * real shared secret - around a payload the caller chose. The crypto is
   * genuine; only the plaintext is crafted. */
  mesh::Packet* craftPathPacket(const ContactInfo& to, const uint8_t* inner, size_t inner_len) {
    return craftPacket(PAYLOAD_TYPE_PATH, to, inner, inner_len);
  }

  /* The same envelope for any peer-to-peer payload type. */
  mesh::Packet* craftPacket(uint8_t type, const ContactInfo& to, const uint8_t* inner,
                            size_t inner_len) {
    const uint8_t* secret = to.getSharedSecret(self_id);
    mesh::Packet* packet = obtainNewPacket();
    if (packet == NULL) return NULL;

    packet->header = (type << PH_TYPE_SHIFT);
    int len = 0;
    len += to.id.copyHashTo(&packet->payload[len]);
    len += self_id.copyHashTo(&packet->payload[len]);
    len += mesh::Utils::encryptThenMAC(secret, &packet->payload[len], inner, (int) inner_len);
    packet->payload_len = (uint16_t) len;
    return packet;
  }

protected:
  /* ---- discovery ----
   * Every onDiscoveredContact call is counted, not only the ones flagged new.
   * BaseChatMesh::onAdvertRecv declares `bool is_new = false` and never
   * assigns it (vendor/RIFT src/helpers/BaseChatMesh.cpp:154 and 198), so a
   * contact added for the first time is still reported as not new. That is a
   * UI-notification quirk rather than a protocol fault, and it is upstream's
   * to decide; this test therefore does not depend on the flag. Noted in
   * protocols/meshcore/README.md under known debt. */
  void onDiscoveredContact(ContactInfo&, bool, uint8_t, const uint8_t*) override {
    contacts_discovered++;
  }
  void onContactPathUpdated(const ContactInfo&) override { paths_updated++; }

  /* ---- messages ---- */
  void onMessageRecv(const ContactInfo& contact, mesh::Packet*, uint32_t sender_timestamp,
                     const char* text) override {
    messages_received++;
    last_msg_timestamp = sender_timestamp;
    snprintf(last_text, sizeof(last_text), "%s", text);
    snprintf(last_sender, sizeof(last_sender), "%s", contact.name);
  }
  void onCommandDataRecv(const ContactInfo&, mesh::Packet*, uint32_t, const char*) override { }
  void onSignedMessageRecv(const ContactInfo&, mesh::Packet*, uint32_t, const uint8_t*, const char*) override { }
  /* A channel message. Recorded the same way a direct one is, and the
   * channel it opened under is kept: BaseChatMesh hands back the matching
   * GroupChannel, which is how a client knows WHICH of its channels a frame
   * turned out to belong to when several share the one-byte hash. */
  void onChannelMessageRecv(const mesh::GroupChannel& channel, mesh::Packet*, uint32_t timestamp,
                            const char* text) override {
    channel_messages++;
    last_channel_timestamp = timestamp;
    memcpy(last_channel_secret, channel.secret, PUB_KEY_SIZE);
    last_channel_hash = channel.hash[0];
    snprintf(last_channel_text, sizeof(last_channel_text), "%s", text);
  }

  /* ---- acks ----
   * BaseChatMesh hands us four bytes and asks whose ACK it is. A real client
   * looks the value up in its outbox; this one has a single outstanding
   * message. */
  ContactInfo* processAck(const uint8_t* data) override {
    uint32_t crc;
    memcpy(&crc, data, 4);
    if (awaiting_ack && crc == expected_ack) {
      acks_matched++;
      awaiting_ack = false;
      return contactByName(peer_name);
    }
    return NULL;
  }

  /* ---- the PATH hook, used by the hardening-debt case ---- */
  bool onContactPathRecv(ContactInfo& from, uint8_t* in_path, uint8_t in_path_len,
                         uint8_t* out_path, uint8_t out_path_len,
                         uint8_t extra_type, uint8_t* extra, uint8_t extra_len) override {
    if (record_raw_path) {
      /* Record only. Deliberately does NOT read through `extra`, and does not
       * chain to the base implementation, which would copy a 63-hop path
       * this packet does not really carry. */
      raw_paths_seen++;
      observed_extra_type = extra_type;
      observed_extra_len = extra_len;
      return false;
    }
    return BaseChatMesh::onContactPathRecv(from, in_path, in_path_len, out_path, out_path_len,
                                           extra_type, extra, extra_len);
  }

  /* ---- timeouts ----
   * Generous, and in the same shape the firmwares use: a multiple of the
   * airtime plus a fixed allowance. */
  uint32_t calcFloodTimeoutMillisFor(uint32_t pkt_airtime_millis) const override {
    return 5000 + pkt_airtime_millis * 8;
  }
  uint32_t calcDirectTimeoutMillisFor(uint32_t pkt_airtime_millis, uint8_t path_len) const override {
    return 2000 + (pkt_airtime_millis * 2) * (path_len + 1);
  }
  void onSendTimeout() override { send_timeouts++; }

  /* ---- requests, which this node does not serve ---- */
  uint8_t onContactRequest(const ContactInfo&, uint32_t, const uint8_t*, uint8_t, uint8_t*) override {
    return 0;
  }
  void onContactResponse(const ContactInfo&, const uint8_t*, uint8_t) override { }

public:
  /* Set by the test so processAck can name the contact the ACK came from. */
  const char* peer_name = "";
};

/* ---- the world ---------------------------------------------------------- */

struct World {
  mctest::FakeAir air;
  mctest::TestClock clock;          /* one clock: both nodes share the world */
  mctest::TestRTCClock rtc_a;
  mctest::TestRTCClock rtc_b;
  mcport::HostRNG rng;

  mctest::FakeRadio radio_a;
  mctest::FakeRadio radio_b;
  StaticPoolPacketManager mgr_a;
  StaticPoolPacketManager mgr_b;
  SimpleMeshTables tables_a;
  SimpleMeshTables tables_b;

  TestNode a;
  TestNode b;

  /* A third node on the same air, when one exists. It is turned with the
   * other two rather than only during its own test, because what makes it a
   * useful eavesdropper is that it was listening from the beginning - see
   * Stranger below. */
  TestNode* eavesdropper;

  World()
      : rtc_a(1789000000u), rtc_b(1789000000u),
        radio_a(air), radio_b(air),
        mgr_a(32), mgr_b(32),
        a("A", radio_a, clock, rng, rtc_a, mgr_a, tables_a),
        b("B", radio_b, clock, rng, rtc_b, mgr_b, tables_b),
        eavesdropper(NULL) { }

  /* Turn every handle, advancing the shared clock. 25 ms a step is fine
   * grained enough for the 200 ms ACK delay to be observed rather than
   * skipped over. */
  void pump(int steps) {
    for (int i = 0; i < steps; i++) {
      a.loop();
      b.loop();
      if (eavesdropper) eavesdropper->loop();
      clock.advance(25);
    }
  }
};

/* ---- the third node -----------------------------------------------------
 *
 * Node C exists before either of the other two has said anything, so it
 * hears both adverts and ends up holding REAL contact material for A and for
 * B: genuine X25519 agreements, computed by the shipped implementation from
 * the public keys that were actually broadcast. They are simply not the
 * secret A and B share.
 *
 * The ordering is the whole point. Built after the adverts had crossed, as
 * this node used to be, C had an empty contact table - so "node C read
 * nothing" was a statement about its bookkeeping, not about the crypto: the
 * packet was rejected on the destination hash before any key was consulted.
 * Listening from the start, C has everything an eavesdropper on that air
 * could have, and the exclusion has to hold anyway.
 *
 * It never transmits: mesh::Mesh::allowPacketForward() returns false by
 * default (vendor/RIFT/src/Mesh.cpp:14), so a node that is not a repeater
 * hears everything and puts nothing back. That is why C can sit through the
 * two tests before its own without changing what either of them observes.
 */
struct Stranger {
  mctest::FakeRadio radio;
  StaticPoolPacketManager mgr;
  SimpleMeshTables tables;
  mctest::TestRTCClock rtc;
  TestNode node;

  explicit Stranger(World& w)
      : radio(w.air), mgr(16), rtc(1789000000u),
        node("C", radio, w.clock, w.rng, rtc, mgr, tables) {
    node.self_id = mesh::LocalIdentity(&w.rng);
    node.begin();
  }
};

/* ---- 1. the ADVERT exchange -------------------------------------------- */

static void test_advert_exchange(World& w) {
  w.a.self_id = mesh::LocalIdentity(&w.rng);
  w.b.self_id = mesh::LocalIdentity(&w.rng);
  check("the two nodes have different identities",
        memcmp(w.a.self_id.pub_key, w.b.self_id.pub_key, PUB_KEY_SIZE) != 0);

  w.a.peer_name = "K230-B";
  w.b.peer_name = "K230-A";

  w.a.begin();
  w.b.begin();

  mesh::Packet* adv_a = w.a.createSelfAdvert("K230-A");
  mesh::Packet* adv_b = w.b.createSelfAdvert("K230-B");
  check("node A builds a signed self-advert", adv_a != NULL);
  check("node B builds a signed self-advert", adv_b != NULL);
  check("the advert is an ADVERT packet",
        adv_a != NULL && adv_a->getPayloadType() == PAYLOAD_TYPE_ADVERT);

  if (adv_a) w.a.sendFlood(adv_a);
  if (adv_b) w.b.sendFlood(adv_b);

  w.pump(40);

  check("node B heard node A's advert", w.b.contacts_discovered == 1);
  check("node A heard node B's advert", w.a.contacts_discovered == 1);
  check("both frames crossed the air", w.air.framesCarried() == 2);

  ContactInfo* a_sees_b = w.a.contactByName("K230-B");
  ContactInfo* b_sees_a = w.b.contactByName("K230-A");
  check("node A has node B as a named contact", a_sees_b != NULL);
  check("node B has node A as a named contact", b_sees_a != NULL);

  if (a_sees_b) {
    check("the contact carries node B's real public key",
          memcmp(a_sees_b->id.pub_key, w.b.self_id.pub_key, PUB_KEY_SIZE) == 0);
    check("the contact is a chat node", a_sees_b->type == ADV_TYPE_CHAT);
    check("no return path is known yet", a_sees_b->out_path_len == OUT_PATH_UNKNOWN);
    check("the advert's timestamp was recorded", a_sees_b->last_advert_timestamp > 0);
  }

  /* The signature is what made that contact trustworthy. A forged advert -
   * node B's public key, with the signature bytes disturbed - must not
   * produce a contact. This is the real Ed25519 verify saying no. */
  {
    mesh::Packet* forged = w.b.createSelfAdvert("K230-EVIL");
    check("a second advert can be built", forged != NULL);
    if (forged) {
      /* An advert payload is pub_key(32) | timestamp(4) | signature(64) |
       * app_data. Disturb one byte of the signature. */
      forged->payload[32 + 4 + 10] ^= 0x01;
      w.b.sendFlood(forged);
      int before = w.a.contacts_discovered;
      w.pump(40);
      check("node A rejects an advert whose signature does not verify",
            w.a.contacts_discovered == before);
      check("and does not learn the forged name", w.a.contactByName("K230-EVIL") == NULL);
    }
  }
}

/* ---- 2. a directed text message, and the ACK back ----------------------- */

/* The comparison the second ACK is judged by, given a name of its own.
 *
 * It used to be written inline as `ack2 != 0 && ack2 != w.a.expected_ack - 1`
 * - and by the time that line ran, expected_ack had already been assigned
 * ack2, so what it actually asked was `ack2 != ack2 - 1`: true for every
 * value a uint32_t can hold, including the one value it was meant to catch.
 * Pulling it out here is what lets the test below also assert what it
 * REJECTS, so the assertion cannot quietly become a tautology again. */
static bool ackIsDistinctFrom(uint32_t ack, uint32_t previous) {
  return ack != 0 && ack != previous;
}

static void test_text_and_ack(World& w) {
  ContactInfo* b_contact = w.a.contactByName("K230-B");
  check("node A still knows node B", b_contact != NULL);
  if (b_contact == NULL) return;

  const char* text = "hello from the K230";
  uint32_t est_timeout = 0;
  uint32_t ack = 0;

  int rc = w.a.sendMessage(*b_contact, w.rtc_a.getCurrentTime(), 0, text, ack, est_timeout);
  w.a.expected_ack = ack;
  w.a.awaiting_ack = true;

  /* The first message to a contact goes flood, because no return path is
   * known yet - that is what the ACK is about to supply. */
  check("the first message is sent flood", rc == MSG_SEND_SENT_FLOOD);
  check("an expected ACK value was produced", ack != 0);
  check("a timeout was estimated", est_timeout > 0);

  w.pump(60);

  check("node B received the message", w.b.messages_received == 1);
  check("the text arrived intact", strcmp(w.b.last_text, text) == 0);
  check("node B knows who sent it", strcmp(w.b.last_sender, "K230-A") == 0);
  check("the sender's timestamp came through", w.b.last_msg_timestamp == w.rtc_a.getCurrentTime());

  /* B answered a flood message with a PATH packet that carries the ACK. A
   * therefore learns a return path and matches its ACK from the same frame. */
  check("node A matched the ACK", w.a.acks_matched == 1);
  check("node A is no longer waiting", !w.a.awaiting_ack);
  check("node A learned a return path to node B", w.a.paths_updated >= 1);

  b_contact = w.a.contactByName("K230-B");
  check("the contact now has an out path",
        b_contact != NULL && b_contact->out_path_len != OUT_PATH_UNKNOWN);
  check("nothing timed out", w.a.send_timeouts == 0);

  /* ---- and now the directed case ----
   * With a path known, the second message goes direct rather than flood, and
   * the ACK comes back as a bare ACK packet rather than inside a PATH. */
  if (b_contact) {
    const char* second = "and a second one, directed";
    const uint32_t first_ack = ack;   /* what the flood message expected back */
    uint32_t ack2 = 0, timeout2 = 0;
    w.rtc_a.setCurrentTime(w.rtc_a.getCurrentTime() + 1);

    int rc2 = w.a.sendMessage(*b_contact, w.rtc_a.getCurrentTime(), 0, second, ack2, timeout2);
    w.a.expected_ack = ack2;
    w.a.awaiting_ack = true;

    check("the second message is sent DIRECT", rc2 == MSG_SEND_SENT_DIRECT);
    check("its expected ACK is not the first message's",
          ackIsDistinctFrom(ack2, first_ack));

    /* The negative half: the same comparison, given the value it exists to
     * reject. Without these two, an assertion that had silently started
     * comparing a value with itself would keep printing ok for ever. */
    check("and the comparison does reject a repeat of the same ACK",
          !ackIsDistinctFrom(ack2, ack2));
    check("and rejects a zero ACK", !ackIsDistinctFrom(0, first_ack));

    w.pump(60);

    check("node B received the directed message", w.b.messages_received == 2);
    check("the directed text arrived intact", strcmp(w.b.last_text, second) == 0);
    check("node A matched the second ACK", w.a.acks_matched == 2);
    check("node A is not waiting after the second ACK", !w.a.awaiting_ack);
    check("still nothing timed out", w.a.send_timeouts == 0);
  }

  /* Neither node leaked a packet from its pool. */
  check("node A's packet pool is whole", w.mgr_a.getFreeCount() == 32);
  check("node B's packet pool is whole", w.mgr_b.getFreeCount() == 32);
}

/* ---- 3. a third party cannot read or forge ------------------------------
 *
 * Node C has been on the air since before the first advert (see Stranger),
 * so by the time this runs it holds real contact entries for both other
 * nodes and a real X25519 agreement with each. It then hears the directed
 * message A sends to B.
 *
 * Two things are asserted, and the second is the one that matters. The node
 * reads nothing - but that alone could be bookkeeping, since MeshCore
 * rejects a datagram on the destination hash (Mesh.cpp:147) before it
 * consults any key. So the ciphertext that was really on the air is also
 * taken apart by hand and offered to MACThenDecrypt twice: once with the
 * secret node B legitimately holds, which opens it, and once with the
 * genuine secret node C holds for node A, which does not. The positive half
 * is what makes the negative half mean something - it proves the bytes and
 * the offsets are right, so "C cannot open it" is about the key and not
 * about the test looking in the wrong place.
 */
static void test_a_stranger_is_excluded(World& w, Stranger& s) {
  TestNode& c = s.node;
  mctest::FakeRadio& radio_c = s.radio;

  check("three radios are on the air while node C exists", w.air.attachedCount() == 3);
  check("node C was listening before the adverts, and heard both",
        c.contacts_discovered == 2);

  ContactInfo* c_sees_a = c.contactByName("K230-A");
  check("node C has node A in its contact table", c_sees_a != NULL);
  if (c_sees_a == NULL) return;

  check("and it carries node A's real public key",
        memcmp(c_sees_a->id.pub_key, w.a.self_id.pub_key, PUB_KEY_SIZE) == 0);

  /* Taken now, and copied: contactByName() returns a pointer into one
   * per-node slot that the next lookup overwrites. */
  uint8_t c_secret_for_a[PUB_KEY_SIZE];
  memcpy(c_secret_for_a, c_sees_a->getSharedSecret(c.self_id), PUB_KEY_SIZE);

  check("node C has node B in its contact table too", c.contactByName("K230-B") != NULL);

  ContactInfo* b_sees_a = w.b.contactByName("K230-A");
  check("node B still knows node A", b_sees_a != NULL);
  if (b_sees_a == NULL) return;
  uint8_t b_secret_for_a[PUB_KEY_SIZE];
  memcpy(b_secret_for_a, b_sees_a->getSharedSecret(w.b.self_id), PUB_KEY_SIZE);

  bool c_secret_is_set = false;
  for (int i = 0; i < PUB_KEY_SIZE; i++) if (c_secret_for_a[i] != 0) c_secret_is_set = true;
  check("node C's agreement with node A is a real key, not an empty one", c_secret_is_set);
  check("and it is not the secret node A and node B share",
        memcmp(c_secret_for_a, b_secret_for_a, PUB_KEY_SIZE) != 0);

  ContactInfo* b_contact = w.a.contactByName("K230-B");
  if (b_contact == NULL) { check("node A still knows node B", false); return; }

  uint32_t ack = 0, timeout = 0;
  w.rtc_a.setCurrentTime(w.rtc_a.getCurrentTime() + 1);
  w.a.sendMessage(*b_contact, w.rtc_a.getCurrentTime(), 0, "for B only", ack, timeout);
  w.a.expected_ack = ack;
  w.a.awaiting_ack = true;

  /* The first TXT_MSG frame node C's radio hears, kept before node B's reply
   * overwrites it. These are the bytes that were on the air, not a
   * re-encoding of them: what a receiver in range would have captured. */
  uint8_t heard_raw[MAX_TRANS_UNIT];
  int heard_len = 0;
  int b_before = w.b.messages_received;
  radio_c.forgetLastHeard();

  for (int i = 0; i < 60; i++) {
    w.a.loop();
    /* Snapshotted here rather than at the end of the step: node A is the
     * only node that sends a TXT_MSG in this test, and node B's reply would
     * otherwise overwrite the copy before it was taken. */
    if (heard_len == 0 && radio_c.lastHeardLen() > 0) {
      mesh::Packet seen;
      if (seen.readFrom(radio_c.lastHeard(), (uint8_t) radio_c.lastHeardLen())
          && seen.getPayloadType() == PAYLOAD_TYPE_TXT_MSG) {
        heard_len = radio_c.lastHeardLen();
        memcpy(heard_raw, radio_c.lastHeard(), (size_t) heard_len);
      }
    }
    w.b.loop();
    c.loop();
    w.clock.advance(25);
  }

  check("node B read the message", w.b.messages_received == b_before + 1);
  check("node C's radio captured the directed frame off the air", heard_len > 0);
  if (heard_len == 0) return;

  /* dest hash, src hash, then MAC + ciphertext - Mesh::createDatagram(),
   * Mesh.cpp:502-505. */
  mesh::Packet heard;
  check("the captured frame parses as a text-message datagram",
        heard.readFrom(heard_raw, (uint8_t) heard_len)
        && heard.getPayloadType() == PAYLOAD_TYPE_TXT_MSG
        && heard.payload_len > 2 + CIPHER_MAC_SIZE);

  const uint8_t* sealed = &heard.payload[2];
  const int sealed_len = (int) heard.payload_len - 2;
  uint8_t opened[MAX_PACKET_PAYLOAD];

  check("node B's secret opens those exact captured bytes",
        mesh::Utils::MACThenDecrypt(b_secret_for_a, opened, sealed, sealed_len) > 0);
  check("node C's real - but wrong - secret for node A does not",
        mesh::Utils::MACThenDecrypt(c_secret_for_a, opened, sealed, sealed_len) == 0);

  check("node C's node consumed nothing", c.messages_received == 0);
  check("and learned no new contact from traffic it cannot read",
        c.contacts_discovered == 2);
  check("node C's pool is whole", s.mgr.getFreeCount() == 16);
}

/* Node C's radio was built on this function's stack. Once it has returned,
 * the air must no longer hold a pointer to it - otherwise the next broadcast
 * writes into a dead frame, which is what ASan caught here before FakeRadio
 * had a destructor. Checked from the caller's scope, after C is gone. */
static void test_a_departed_node_leaves_the_air(World& w) {
  check("the air is back to two radios once node C has gone",
        w.air.attachedCount() == 2);

  /* And the survivors still talk. */
  ContactInfo* b_contact = w.a.contactByName("K230-B");
  if (b_contact == NULL) { check("node A still knows node B", false); return; }
  int before = w.b.messages_received;
  uint32_t ack = 0, timeout = 0;
  w.rtc_a.setCurrentTime(w.rtc_a.getCurrentTime() + 1);
  w.a.sendMessage(*b_contact, w.rtc_a.getCurrentTime(), 0, "still here", ack, timeout);
  w.a.expected_ack = ack;
  w.a.awaiting_ack = true;
  w.pump(60);
  check("a message still crosses after a node has left the air",
        w.b.messages_received == before + 1);
  check("and it still arrives intact", strcmp(w.b.last_text, "still here") == 0);
}

/* ---- 4. hardening debt: PATH extra_len underflow -----------------------
 *
 * FOLLOW-UP HARDENING WORK, NOT A PASS/FAIL OF CORRECT BEHAVIOUR.
 *
 * vendor/RIFT src/Mesh.cpp, the PAYLOAD_TYPE_PATH branch of onRecvPacket:
 *
 *     uint8_t* path = &data[k]; k += hash_size*hash_count;
 *     uint8_t extra_type = data[k++] & 0x0F;
 *     uint8_t* extra = &data[k];
 *     uint8_t extra_len = len - k;     // line 172
 *
 * `len` is what MACThenDecrypt returned and `k` is driven by the path_len
 * byte inside the decrypted payload. Nothing checks that k <= len. A payload
 * that declares a long path but does not carry one makes `len - k` negative,
 * and the uint8_t truncation turns that into a large positive length handed
 * to onPeerPathRecv() together with a pointer near the end of the buffer.
 *
 * Reaching it needs a valid MAC, so it is not an unauthenticated
 * over-the-air issue: the sender has to be a contact this node has already
 * agreed a key with. That is why it is debt rather than an emergency - but
 * "an authenticated peer can hand a subclass a 200-byte length over a
 * 184-byte buffer" is still worth fixing, and worth a test that says what
 * happens today.
 *
 * Below, node A crafts the inner payload by hand and encrypts it with the
 * real shared secret, so this is the genuine code path and not a simulation
 * of it. The node's handler records the length and does not read through the
 * pointer, so the demonstration does not itself perform the over-read.
 *
 * The bounds check has since been added in the core (upstream #3473,
 * backported), and the checks below assert the fixed behaviour.
 */
static void test_debt_path_extra_len_underflow(World& w) {
  ContactInfo* b_contact = w.a.contactByName("K230-B");
  if (b_contact == NULL) { check("node A still knows node B", false); return; }

  w.b.record_raw_path = true;
  w.b.raw_paths_seen = 0;

  /* A three-byte PATH payload that claims 63 hops of one-byte hashes.
   * After the path_len byte and the 63 path bytes, k is 64; the extra_type
   * byte takes it to 65. MACThenDecrypt will report 16 (one AES block), so
   * line 172 computes 16 - 65. */
  uint8_t crafted[3];
  crafted[0] = 63;      /* path_len: 63 hops, 1-byte hashes - a valid encoding */
  crafted[1] = 0xAA;
  crafted[2] = 0xBB;

  mesh::Packet* pkt = w.a.craftPathPacket(*b_contact, crafted, sizeof(crafted));
  check("the crafted PATH packet is built", pkt != NULL);
  if (pkt == NULL) { w.b.record_raw_path = false; return; }

  w.a.sendZeroHop(pkt);
  w.pump(60);

  /* Fixed in the core by upstream meshcore-dev/MeshCore#3473 (backported to
   * the pinned RIFT tree): a path that does not fit in the decrypted data is
   * refused before extra_type and extra_len are derived from it. */
  check("FIXED the crafted PATH packet is refused although its MAC is valid",
        w.b.raw_paths_seen == 0);
  check("FIXED no extra_len beyond the decrypted payload reaches the subclass",
        w.b.observed_extra_len <= 16);

  /* The well-formed case, for contrast: a PATH payload whose declared path
   * really is there gives a sane extra_len. */
  w.b.raw_paths_seen = 0;
  uint8_t good[8];
  good[0] = 2;             /* two hops of one-byte hashes */
  good[1] = 0x11;
  good[2] = 0x22;
  good[3] = 0;             /* extra_type */
  good[4] = 0xDE;          /* one byte of extra */
  mesh::Packet* ok = w.a.craftPathPacket(*b_contact, good, 5);
  if (ok) {
    w.a.sendZeroHop(ok);
    w.pump(60);
    check("a well-formed PATH gives a sane extra_len",
          w.b.raw_paths_seen == 1 && w.b.observed_extra_len <= 16);
  }

  w.b.record_raw_path = false;
  check("node A's pool is whole after the crafted frames", w.mgr_a.getFreeCount() == 32);
  check("node B's pool is whole after the crafted frames", w.mgr_b.getFreeCount() == 32);
}

/* ---- 6. group channels -------------------------------------------------
 *
 * A MeshCore channel is not an address. It is a pre-shared key: a 16- or
 * 32-byte secret, a name that is purely local and never goes on the air, and
 * a ONE-BYTE hash derived from the secret which the frame carries in the
 * clear so a receiver knows which keys are worth trying
 * (vendor/RIFT/src/Mesh.cpp:227-247). Everything below follows from that, and
 * each of these checks is one of the consequences.
 */

/* Install a channel the way a node would: MeshCore's own setChannel()
 * derives the hash, so this exercises the shipped derivation rather than a
 * reimplementation of it. */
static void install_channel(TestNode& n, int slot, const char* name,
                            const uint8_t* key, int key_len) {
  ChannelDetails ch;
  memset(&ch, 0, sizeof(ch));
  snprintf(ch.name, sizeof(ch.name), "%s", name);
  memcpy(ch.channel.secret, key, (size_t) key_len);
  n.setChannel(slot, ch);
}

/* A subclass carrying the guard services/meshcored applies: only slots that
 * hold a channel are offered to the receive path. The unguarded behaviour is
 * checked first, below, so the two are demonstrated side by side rather than
 * one being asserted and the other assumed. */
class GuardedNode : public TestNode {
public:
  GuardedNode(const char* lbl, mesh::Radio& radio, mesh::MillisecondClock& ms, mesh::RNG& rng,
              mesh::RTCClock& rtc, mesh::PacketManager& mgr, mesh::MeshTables& tables)
      : TestNode(lbl, radio, ms, rng, rtc, mgr, tables) {
    memset(occupied, 0, sizeof(occupied));
  }
  bool occupied[MAX_GROUP_CHANNELS];

protected:
  int searchChannelsByHash(const uint8_t* hash, mesh::GroupChannel dest[],
                           int max_matches) override {
    ChannelDetails ch;
    int n = 0;
    for (int i = 0; i < MAX_GROUP_CHANNELS && n < max_matches; i++) {
      if (!occupied[i]) continue;
      if (!getChannel(i, ch)) continue;
      if (ch.channel.hash[0] == hash[0]) dest[n++] = ch.channel;
    }
    return n;
  }
};

static void test_channels(World& w) {
  uint8_t key1[32];
  uint8_t key2[32];
  ChannelDetails ch1;
  ChannelDetails ch2;

  for (int i = 0; i < 32; i++) key1[i] = (uint8_t) (0x10 + i);
  install_channel(w.a, 0, "SITE", key1, 32);
  install_channel(w.b, 0, "site-b", key1, 32);

  check("both nodes hold the channel", w.a.getChannel(0, ch1) && w.b.getChannel(0, ch2));
  check("the channel hash is derived from the key, not from the name",
        ch1.channel.hash[0] == ch2.channel.hash[0]);
  check("and the name is local: the two never have to agree",
        strcmp(ch1.name, ch2.name) != 0);
  {
    /* The derivation, stated independently of setChannel(). */
    uint8_t expect[1];
    mesh::Utils::sha256(expect, 1, key1, 32);
    check("the hash is the first byte of SHA-256 over the key",
          ch1.channel.hash[0] == expect[0]);
  }

  /* ---- send and receive ---- */
  {
    int before = w.b.channel_messages;
    int air_before = w.air.framesCarried();
    uint32_t ts = w.rtc_a.getCurrentTimeUnique();

    check("node A sends a channel message",
          w.a.sendGroupMessage(ts, ch1.channel, "K230-A", "site check", 10));
    w.pump(40);
    check("node B received it on the channel", w.b.channel_messages == before + 1);
    check("a frame crossed the air", w.air.framesCarried() > air_before);
    /* Upstream puts the sender's name INSIDE the encrypted payload as a
     * "<name>: " prefix (BaseChatMesh.cpp:492). There is no other sender
     * identity in a group frame - nothing signs it - so that string is a
     * claim and not a proof, and anything above this layer has to say so. */
    check("the text arrives with the sender's claimed name prefixed",
          strcmp(w.b.last_channel_text, "K230-A: site check") == 0);
    check("the sender's timestamp came through", w.b.last_channel_timestamp == ts);
    check("and node B is told which of its channels opened it",
          memcmp(w.b.last_channel_secret, key1, 32) == 0);
    check("the channel hash handed back is the derived one",
          w.b.last_channel_hash == ch1.channel.hash[0]);
    check("node A did not receive its own channel message", w.a.channel_messages == 0);
  }

  /* ---- a duplicate of the same frame is suppressed ---- */
  {
    int b_before = w.b.channel_messages;
    mesh::Packet* p1 = w.a.createGroupDatagram(PAYLOAD_TYPE_GRP_TXT, ch1.channel,
                                               (const uint8_t*) "\x01\x02\x03\x04\x00hi", 7);

    check("a group datagram is built by hand", p1 != NULL);
    if (p1) {
      uint8_t raw[MAX_TRANS_UNIT];
      int len = p1->writeTo(raw);

      /* Delivered straight to node B's radio, twice, so the two copies are
       * genuinely the same bytes rather than two sends whose timestamps
       * differ. Mesh marks a packet seen on receipt (Mesh.cpp:233-234), so
       * the second is dropped on the duplicate table before it is ever
       * decrypted - which is what stops one flood delivering N copies. */
      w.radio_b.deliver(raw, len);
      w.radio_b.deliver(raw, len);
      w.pump(30);
      check("the first copy was delivered", w.b.channel_messages == b_before + 1);
      check("and the identical second copy was not",
            w.b.channel_messages == b_before + 1);
      w.a.releasePacket(p1);
    }
  }

  /* ---- a node without the key cannot read it ---- */
  {
    mctest::FakeRadio radio_c(w.air);
    StaticPoolPacketManager mgr_c(16);
    SimpleMeshTables tables_c;
    mctest::TestRTCClock rtc_c(1789000000u);
    TestNode c("C", radio_c, w.clock, w.rng, rtc_c, mgr_c, tables_c);
    uint8_t wrong[32];
    int c_before;
    int b_before;

    c.self_id = mesh::LocalIdentity(&w.rng);
    c.begin();
    w.eavesdropper = &c;

    /* Node C holds a real channel of its own, with a real key: it is not an
     * empty table. It simply is not this channel. */
    for (int i = 0; i < 32; i++) wrong[i] = (uint8_t) (0xA0 + i);
    install_channel(c, 0, "OTHER", wrong, 32);

    c_before = c.channel_messages;
    b_before = w.b.channel_messages;
    check("node A sends again while node C is listening",
          w.a.sendGroupMessage(w.rtc_a.getCurrentTimeUnique(), ch1.channel, "K230-A",
                               "second", 6));
    w.pump(40);
    check("node B read it", w.b.channel_messages == b_before + 1);
    check("node C, on the same air with a real key of its own, did not",
          c.channel_messages == c_before);
    check("node C's pool is whole", mgr_c.getFreeCount() == 16);

    /* ---- a colliding hash: the key decides, not the hash ---- */
    {
      uint8_t h[1];
      int tries = 0;

      for (int i = 0; i < 32; i++) key2[i] = (uint8_t) (0x50 + i);
      /* Walk the key until its derived hash byte equals channel 0's. One
       * byte, so this lands within a few hundred attempts, and it makes the
       * "several channels share a hash" path real rather than hypothetical. */
      for (;;) {
        mesh::Utils::sha256(h, 1, key2, 32);
        if (h[0] == ch1.channel.hash[0]) break;
        key2[31]++;
        if (++tries > 100000) break;
      }
      check("a second key with the SAME one-byte channel hash was found",
            h[0] == ch1.channel.hash[0] && memcmp(key1, key2, 32) != 0);
    }
    install_channel(c, 1, "COLLIDE", key2, 32);
    c_before = c.channel_messages;
    check("node A sends a third time",
          w.a.sendGroupMessage(w.rtc_a.getCurrentTimeUnique(), ch1.channel, "K230-A",
                               "third", 5));
    w.pump(40);
    check("a colliding channel hash does not open the message: the MAC does",
          c.channel_messages == c_before);

    /* And the other way round: node B holds BOTH keys, and the right one is
     * what opens it. searchChannelsByHash offers up to four candidates and
     * the first whose MAC verifies wins (Mesh.cpp:236-246). */
    install_channel(w.b, 1, "COLLIDE", key2, 32);
    b_before = w.b.channel_messages;
    check("node A sends a fourth time",
          w.a.sendGroupMessage(w.rtc_a.getCurrentTimeUnique(), ch1.channel, "K230-A",
                               "fourth", 6));
    w.pump(40);
    check("a node holding both colliding channels still opens it once",
          w.b.channel_messages == b_before + 1);
    check("and under the channel whose key actually decrypted it",
          memcmp(w.b.last_channel_secret, key1, 32) == 0);

    w.eavesdropper = NULL;
  }

  /* ---- the empty slot ------------------------------------------------
   *
   * Formerly debt, and the reason services/meshcored overrides searchChannelsByHash;
   * upstream MeshCore fixed it in the core (b7624204), and the guard stays.
   *
   * BaseChatMesh::searchChannelsByHash walks all MAX_GROUP_CHANNELS slots and
   * compares hash bytes (BaseChatMesh.cpp:367-376). A slot with no channel in
   * it is all zeroes, so its hash byte is 0 and its key is 32 zero bytes -
   * and a frame whose channel-hash byte is 0 therefore matches every free
   * slot and is offered to an all-zero key. Anybody can build such a frame:
   * that key is not a secret.
   *
   * Upstream's own firmware does not meet this, because its slot 0 always
   * holds the public channel and its screens skip empty slots. A service
   * whose table starts empty meets it on the first frame. So the fault is
   * demonstrated here on an unguarded subclass and the fix on a guarded one -
   * the same shape services/meshcored uses. */
  {
    mctest::FakeRadio radio_d(w.air);
    mctest::FakeRadio radio_e(w.air);
    StaticPoolPacketManager mgr_d(16);
    StaticPoolPacketManager mgr_e(16);
    SimpleMeshTables tables_d;
    SimpleMeshTables tables_e;
    mctest::TestRTCClock rtc_d(1789000000u);
    mctest::TestRTCClock rtc_e(1789000000u);
    TestNode unguarded("D", radio_d, w.clock, w.rng, rtc_d, mgr_d, tables_d);
    GuardedNode guarded("E", radio_e, w.clock, w.rng, rtc_e, mgr_e, tables_e);
    mesh::GroupChannel zero;
    uint8_t hash_of_zero[1];

    unguarded.self_id = mesh::LocalIdentity(&w.rng);
    unguarded.begin();
    guarded.self_id = mesh::LocalIdentity(&w.rng);
    guarded.begin();

    /* One real channel each, in slot 3, so seven slots are free. */
    install_channel(unguarded, 3, "REAL", key1, 32);
    install_channel(guarded, 3, "REAL", key1, 32);
    guarded.occupied[3] = true;

    /* The attacker's "channel": an all-zero key, and the hash byte an unused
     * slot carries. This is not a guess about what upstream does - it is
     * exactly the bytes an unused slot holds. */
    memset(&zero, 0, sizeof(zero));
    mesh::Utils::sha256(hash_of_zero, 1, zero.secret, PUB_KEY_SIZE);
    check("an unused slot's hash byte is zero, and is not the hash of its key",
          zero.hash[0] == 0 && hash_of_zero[0] != 0);
    {
      mesh::Packet* p = w.a.createGroupDatagram(PAYLOAD_TYPE_GRP_TXT, zero,
                                                (const uint8_t*) "\x01\x02\x03\x04\x00pwn", 8);

      check("a frame encrypted to the all-zero key is built", p != NULL);
      if (p) {
        uint8_t raw[MAX_TRANS_UNIT];
        int len = p->writeTo(raw);

        radio_d.deliver(raw, len);
        radio_e.deliver(raw, len);
        for (int i = 0; i < 30; i++) {
          unguarded.loop();
          guarded.loop();
          w.clock.advance(25);
        }
        /* Fixed in the core by upstream MeshCore b7624204 (backported to the
         * pinned RIFT tree): an empty slot is skipped, so even a subclass
         * without the meshcored guard refuses the frame. */
        check("FIXED an unguarded node also refuses it: an empty slot is not a channel",
              unguarded.channel_messages == 0);
        check("the guard refuses it: an empty slot is not a channel",
              guarded.channel_messages == 0);
        check("and the guarded node still holds its real channel",
              guarded.getChannel(3, ch2) && ch2.channel.hash[0] == ch1.channel.hash[0]);
        w.a.releasePacket(p);
      }
    }
  }

  /* ---- a 128-bit key ---- */
  {
    uint8_t k16[32];
    ChannelDetails c16;

    memset(k16, 0, sizeof(k16));
    for (int i = 0; i < 16; i++) k16[i] = (uint8_t) (0x70 + i);
    install_channel(w.a, 2, "SHORT", k16, 16);
    install_channel(w.b, 2, "SHORT", k16, 16);
    check("a 128-bit channel installs", w.a.getChannel(2, c16));
    {
      /* setChannel decides the key length by looking at the upper 16 bytes
       * (BaseChatMesh.cpp:896-906): all zero means a 128-bit key, hashed over
       * 16 bytes rather than 32. A 256-bit key whose upper half happens to be
       * zero is therefore indistinguishable from a 128-bit one, and the two
       * derive DIFFERENT hashes - which is why services/meshcored refuses
       * such a key rather than joining a channel its peers hash differently. */
      uint8_t as16[1];
      uint8_t as32[1];

      mesh::Utils::sha256(as16, 1, k16, 16);
      mesh::Utils::sha256(as32, 1, k16, 32);
      check("its hash is taken over 16 bytes, not 32", c16.channel.hash[0] == as16[0]);
      check("and the two derivations genuinely differ", as16[0] != as32[0]);
    }
    {
      int b_before = w.b.channel_messages;

      check("a message crosses on the 128-bit channel",
            w.a.sendGroupMessage(w.rtc_a.getCurrentTimeUnique(), c16.channel, "K230-A",
                                 "short key", 9));
      w.pump(40);
      check("and node B reads it", w.b.channel_messages == b_before + 1);
      check("under the 128-bit channel's key",
            memcmp(w.b.last_channel_secret, k16, 32) == 0);
      /* The cipher key is the first 16 bytes either way (CIPHER_KEY_SIZE is
       * 16); what the key length changes is the hash and the 32-byte HMAC
       * key, which is why the upper half still has to be zero on both ends. */
    }
  }

  check("node A's pool is whole after the channel traffic", w.mgr_a.getFreeCount() == 32);
  check("node B's pool is whole after the channel traffic", w.mgr_b.getFreeCount() == 32);
}

/* ---- 7. direct messages are unchanged ----------------------------------
 *
 * The whole point of enabling channels is that nothing else moves. This runs
 * after all the channel traffic above, on the same two nodes, with their
 * channel tables populated. */
static void test_direct_still_works_after_channels(World& w) {
  ContactInfo* b_contact = w.a.contactByName("K230-B");
  uint32_t ack = 0;
  uint32_t est = 0;
  int before = w.b.messages_received;
  int acks_before = w.a.acks_matched;
  int channels_before = w.b.channel_messages;
  int rc;

  check("node A still knows node B after the channel traffic", b_contact != NULL);
  if (!b_contact) return;

  rc = w.a.sendMessage(*b_contact, w.rtc_a.getCurrentTimeUnique(), 0, "still direct", ack, est);
  w.a.expected_ack = ack;
  w.a.awaiting_ack = true;
  check("a direct message is still accepted", rc != MSG_SEND_FAILED);
  w.pump(60);
  check("node B received it as a direct message", w.b.messages_received == before + 1);
  check("with its text intact and no sender prefix added",
        strcmp(w.b.last_text, "still direct") == 0);
  check("the ACK still came back", w.a.acks_matched == acks_before + 1);
  check("and no channel callback fired for it",
        w.b.channel_messages == channels_before);
}

/* ---- 8. fixes that came with the pinned tree ----------------------------
 *
 * Upstream MeshCore fixes backported to the pinned RIFT tree
 * (KrakenSaten/RIFT#9). The refusals below all failed on the previous pin. */
static bool send_crafted_text(World& w, const ContactInfo& to, const char* text, size_t text_len) {
  uint8_t inner[64];
  uint32_t ts = w.rtc_a.getCurrentTimeUnique();
  if (5 + text_len > sizeof(inner)) return false;
  memcpy(inner, &ts, 4);
  inner[4] = 0;                       /* attempt 0, TXT_TYPE_PLAIN */
  memcpy(&inner[5], text, text_len);
  mesh::Packet* pkt = w.a.craftPacket(PAYLOAD_TYPE_TXT_MSG, to, inner, 5 + text_len);
  if (pkt == NULL) return false;
  w.a.sendZeroHop(pkt);
  w.pump(60);
  return true;
}

static void test_backported_fixes(World& w) {
  ContactInfo* b_contact = w.a.contactByName("K230-B");
  check("node A knows node B before the backport checks", b_contact != NULL);
  if (b_contact == NULL) return;

  /* e4f89eb9: a direct message whose text is not UTF-8 is not delivered. */
  int before = w.b.messages_received;
  check("a crafted non-UTF-8 text is sent",
        send_crafted_text(w, *b_contact, "bad\xFF\xFEtext", 9));
  check("a direct message that is not valid UTF-8 is refused", w.b.messages_received == before);
  check("a crafted control-character text is sent",
        send_crafted_text(w, *b_contact, "bad\x1B[2J", 7));
  check("a direct message with control characters is refused", w.b.messages_received == before);
  static const char good[] = "bl\xC3\xA5" "b\xC3\xA6" "r \xF0\x9F\x98\x80\nline two";
  check("a crafted UTF-8 text is sent", send_crafted_text(w, *b_contact, good, sizeof(good) - 1));
  check("letters outside ASCII, an emoji and a newline still arrive",
        w.b.messages_received == before + 1 && strcmp(w.b.last_text, good) == 0);

  /* 1b2e4404: an advert claiming the reserved type NONE takes no slot. */
  int contacts = w.b.getNumContacts();
  int discovered = w.b.contacts_discovered;
  mesh::LocalIdentity ghost(&w.rng);
  uint8_t app_data[MAX_ADVERT_DATA_SIZE];
  AdvertDataBuilder builder(ADV_TYPE_NONE, "GHOST");
  uint8_t app_len = builder.encodeTo(app_data);
  mesh::Packet* advert = w.a.createAdvert(ghost, app_data, app_len);
  check("the type NONE advert is built", advert != NULL);
  if (advert) {
    w.a.sendZeroHop(advert);
    w.pump(60);
    check("an advert of type NONE adds no contact",
          w.b.getNumContacts() == contacts && w.b.contacts_discovered == discovered);
  }

  /* 033dd4e6: a refused sendFlood() gives the packet back to the pool. */
  int free_before = w.mgr_a.getFreeCount();
  mesh::Packet* refused = w.a.createSelfAdvert("K230-A");
  check("a packet to refuse is built", refused != NULL);
  if (refused) {
    w.a.sendFlood(refused, (uint32_t) 0, 4);     /* 4 is not a path hash size */
    check("sendFlood() returns a packet it refuses to the pool",
          w.mgr_a.getFreeCount() == free_before);
  }
  check("both pools are whole after the backport checks",
        w.mgr_a.getFreeCount() == 32 && w.mgr_b.getFreeCount() == 32);
}

int main(void) {
  World w;

  /* Node C is on the air for the first three tests - from before the adverts
   * cross - and gone for the last two, which is what
   * test_a_departed_node_leaves_the_air checks. */
  {
    Stranger c(w);
    w.eavesdropper = &c.node;

    test_advert_exchange(w);
    test_text_and_ack(w);
    test_a_stranger_is_excluded(w, c);

    w.eavesdropper = NULL;
  }

  test_a_departed_node_leaves_the_air(w);
  test_channels(w);
  test_direct_still_works_after_channels(w);
  test_debt_path_extra_len_underflow(w);
  test_backported_fixes(w);

  printf("meshcore_smoke_test: %d check(s), %d failure(s)\n", checks, failed);
  return failed ? 1 : 0;
}
