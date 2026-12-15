import assert from "node:assert/strict";
import { test } from "node:test";
import {
  HANDSHAKE_SIZE,
  MAX_PAYLOAD,
  RelayError,
  RelayType,
  RoomClose,
  decodeRelay,
  encodeRelay,
  handshakeNonce,
  packet,
  peekRelayHeader,
  validRoomCode,
  type RelayPacket,
} from "../src/protocol.ts";

const hex = (b: Uint8Array): string => Buffer.from(b).toString("hex");
const bytes = (h: string): Uint8Array => new Uint8Array(Buffer.from(h.replace(/\s+/g, ""), "hex"));

function roundTrip(p: RelayPacket): RelayPacket {
  const back = decodeRelay(encodeRelay(p));
  assert.ok(back, `type ${p.type} decodes`);
  return back;
}

// Layouts written out by hand from src/net/Protocol.cpp (little-endian), so the two sides cannot
// drift together.
test("packets match the C++ layout byte for byte", () => {
  assert.equal(hex(encodeRelay(packet(RelayType.Create, { nonce: 0x01020304 }))), "534e0101" + "04030201" + "00".repeat(24));
  assert.equal(
    hex(encodeRelay(packet(RelayType.Join, { nonce: 0xa1b2c3d4, code: "BCDFGH" }))),
    "534e0103" + "d4c3b2a1" + "424344464748" + "00".repeat(18),
  );
  assert.equal(
    hex(
      encodeRelay(
        packet(RelayType.Created, { nonce: 0x01020304, code: "BCDFGH", token: 0x1122334455667788n, index: 1, peers: 3, host: 0 }),
      ),
    ),
    "534e0102" + "04030201" + "424344464748" + "8877665544332211" + "01" + "03" + "00",
  );
  assert.equal(hex(encodeRelay(packet(RelayType.Error, { nonce: 7, error: RelayError.RoomFull }))), "534e0105" + "07000000" + "02");
  assert.equal(
    hex(encodeRelay(packet(RelayType.Data, { token: 0xffn, toMask: 0b1010, payload: Uint8Array.of(9, 8) }))),
    "534e0106" + "ff00000000000000" + "0a" + "0908",
  );
  assert.equal(hex(encodeRelay(packet(RelayType.Relayed, { index: 2, payload: Uint8Array.of(1) }))), "534e0107" + "02" + "01");
  assert.equal(hex(encodeRelay(packet(RelayType.Ping, { token: 1n, stamp: 0xdeadbeef }))), "534e0108" + "0100000000000000" + "efbeadde");
  assert.equal(hex(encodeRelay(packet(RelayType.Pong, { stamp: 5, peers: 0b0111, host: 0 }))), "534e0109" + "05000000" + "07" + "00");
  assert.equal(hex(encodeRelay(packet(RelayType.Leave, { token: 2n }))), "534e010a" + "0200000000000000");
  assert.equal(hex(encodeRelay(packet(RelayType.RoomUpdate, { peers: 1, host: 0, closed: RoomClose.Expired }))), "534e010b" + "01" + "00" + "02");
});

test("every packet survives a round trip", () => {
  const big = new Uint8Array(MAX_PAYLOAD).map((_, i) => i & 0xff);
  const cases: RelayPacket[] = [
    packet(RelayType.Create, { nonce: 0xffffffff }),
    packet(RelayType.Join, { nonce: 12, code: "ZXWVTS" }),
    packet(RelayType.Created, { nonce: 1, code: "BBBBBB", token: 0xfedcba9876543210n, index: 0, peers: 1 }),
    packet(RelayType.Joined, { nonce: 2, code: "QQQQQQ", token: 1n, index: 3, peers: 0b1001 }),
    packet(RelayType.Error, { nonce: 3, error: RelayError.BadToken }),
    packet(RelayType.Data, { token: 5n, toMask: 0b1110, payload: big }),
    packet(RelayType.Relayed, { index: 3, payload: big }),
    packet(RelayType.Ping, { token: 6n, stamp: 99 }),
    packet(RelayType.Pong, { stamp: 99, peers: 0b11, host: 0 }),
    packet(RelayType.Leave, { token: 7n }),
    packet(RelayType.RoomUpdate, { peers: 0, host: 0, closed: RoomClose.Shutdown }),
  ];
  for (const p of cases) assert.deepEqual(roundTrip(p), p);
});

test("malformed packets are refused", () => {
  assert.equal(decodeRelay(new Uint8Array(0)), null);
  assert.equal(decodeRelay(bytes("534f0108 0100000000000000 00000000")), null); // magic
  assert.equal(decodeRelay(bytes("534e0208 0100000000000000 00000000")), null); // version
  assert.equal(decodeRelay(bytes("534e0163")), null); // unknown type
  assert.equal(decodeRelay(bytes("534e0108 01000000000000")), null); // short ping
  assert.equal(decodeRelay(bytes("534e0108 0100000000000000 00000000 00")), null); // trailing byte
  assert.equal(decodeRelay(encodeRelay(packet(RelayType.Create)).subarray(0, HANDSHAKE_SIZE - 1)), null); // unpadded
  const join = encodeRelay(packet(RelayType.Join, { code: "BCDFGH" }));
  join[8] = 0x41; // 'A' is not in the alphabet
  assert.equal(decodeRelay(join), null);
  assert.equal(decodeRelay(bytes("534e0106 0100000000000000 01")), null); // DATA with no payload
  assert.equal(decodeRelay(bytes("534e0106 0100000000000000 10 00")), null); // a fifth slot
  assert.equal(decodeRelay(encodeRelay(packet(RelayType.Data, { payload: new Uint8Array(MAX_PAYLOAD + 1) }))), null);
  assert.equal(decodeRelay(bytes("534e0105 00000000 07")), null); // unknown error
  assert.equal(decodeRelay(bytes("534e010b 01 04 00")), null); // host out of range
  assert.equal(decodeRelay(bytes("534e010b 01 00 04")), null); // unknown close reason
  assert.equal(decodeRelay(new Uint8Array(513).fill(0x53)), null);
});

test("the header and a request's nonce read the same in every version", () => {
  assert.deepEqual(peekRelayHeader(bytes("534e0901")), { version: 9, type: 1 });
  assert.equal(peekRelayHeader(bytes("534e01")), null);
  assert.equal(handshakeNonce(bytes("534e0901 78563412 ff")), 0x12345678);
  assert.equal(handshakeNonce(bytes("534e0903 ffffffff 00")), 0xffffffff);
  assert.equal(handshakeNonce(bytes("534e0908 78563412 ff")), null); // a PING has no nonce
  assert.equal(handshakeNonce(bytes("534e0901 78563412")), null); // too short
});

test("room codes use the 20-letter alphabet", () => {
  assert.ok(validRoomCode("BCDFGH"));
  assert.ok(!validRoomCode("BCDFG"));
  assert.ok(!validRoomCode("BCDFGA"));
  assert.ok(!validRoomCode("bcdfgh"));
});
