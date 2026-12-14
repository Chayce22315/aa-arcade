import assert from "node:assert/strict";
import { test } from "node:test";
import { RelayError, RelayType, RoomClose, decodeRelay, encodeRelay, packet, type RelayPacket } from "../src/protocol.ts";
import { CLOSE_NORMAL, RoomCore, isConnState, type Action, type ConnState, type Intent } from "../src/room.ts";

// A fake WebSocket: what the room sent it, whether it closed it, and what it carries.
class Sock {
  readonly name: string;
  inbox: RelayPacket[] = [];
  closedWith: number | null = null;
  state: ConnState | null = null;
  constructor(name: string) {
    this.name = name;
  }
  take(): RelayPacket[] {
    const got = this.inbox;
    this.inbox = [];
    return got;
  }
  last(): RelayPacket {
    const got = this.take();
    assert.ok(got.length > 0, `${this.name} got nothing`);
    return got[got.length - 1]!;
  }
}

class Harness {
  now = 1_000_000;
  private next = 0x1000n;
  readonly room = new RoomCore<Sock>(() => this.next++);
  apply(actions: Action<Sock>[]): void {
    for (const a of actions) {
      if (a.kind === "send") {
        const p = decodeRelay(a.data);
        assert.ok(p, "the room only sends packets it could read back");
        a.to.inbox.push(p);
      } else if (a.kind === "close") {
        a.to.closedWith = a.code;
      } else {
        a.to.state = a.state;
      }
    }
  }
  open(name: string, intent: Intent, code = "BCDFGH"): Sock {
    const s = new Sock(name);
    this.apply(this.room.open(s, intent, code, this.now));
    return s;
  }
  send(s: Sock, p: RelayPacket): void {
    this.apply(this.room.message(s, encodeRelay(p), this.now));
  }
  raw(s: Sock, data: Uint8Array): void {
    this.apply(this.room.message(s, data, this.now));
  }
  close(s: Sock): void {
    this.apply(this.room.closed(s, this.now));
  }
  wait(ms: number): void {
    this.now += ms;
  }
  host(nonce = 1): { sock: Sock; token: bigint } {
    const sock = this.open("host", "create");
    this.send(sock, packet(RelayType.Create, { nonce }));
    const created = sock.last();
    assert.equal(created.type, RelayType.Created);
    return { sock, token: created.token };
  }
  guest(name: string, nonce = 2, code = "BCDFGH"): { sock: Sock; reply: RelayPacket } {
    const sock = this.open(name, "join", code);
    this.send(sock, packet(RelayType.Join, { nonce, code }));
    return { sock, reply: sock.last() };
  }
}

test("a host opens the room and guests join it", () => {
  const h = new Harness();
  const host = h.host(77);
  assert.equal(host.sock.state?.slot, 0);
  assert.ok(h.room.busy());

  const a = h.guest("a", 5);
  assert.equal(a.reply.type, RelayType.Joined);
  assert.equal(a.reply.nonce, 5);
  assert.equal(a.reply.code, "BCDFGH");
  assert.equal(a.reply.index, 1);
  assert.equal(a.reply.peers, 0b11);
  assert.equal(a.reply.host, 0);
  assert.notEqual(a.reply.token, host.token);
  const update = host.sock.last();
  assert.equal(update.type, RelayType.RoomUpdate);
  assert.equal(update.peers, 0b11);
  assert.equal(update.closed, RoomClose.Open);

  const b = h.guest("b", 6);
  const c = h.guest("c", 7);
  assert.equal(b.reply.index, 2);
  assert.equal(c.reply.index, 3);
  const full = h.guest("d", 8);
  assert.equal(full.reply.type, RelayType.Error);
  assert.equal(full.reply.error, RelayError.RoomFull);
  assert.equal(full.reply.nonce, 8);
  assert.equal(full.sock.closedWith, CLOSE_NORMAL);
});

test("a wrong code or an empty room is no such room", () => {
  const h = new Harness();
  const lonely = h.guest("x", 3);
  assert.equal(lonely.reply.type, RelayType.Error);
  assert.equal(lonely.reply.error, RelayError.NoSuchRoom);
  assert.equal(lonely.sock.closedWith, CLOSE_NORMAL);
  assert.ok(!h.room.busy());
});

test("a repeated CREATE or JOIN gets the same answer", () => {
  const h = new Harness();
  const host = h.host(10);
  h.send(host.sock, packet(RelayType.Create, { nonce: 10 }));
  const again = host.sock.last();
  assert.equal(again.type, RelayType.Created);
  assert.equal(again.token, host.token);

  const a = h.guest("a", 11);
  host.sock.take();
  h.send(a.sock, packet(RelayType.Join, { nonce: 11, code: "BCDFGH" }));
  const joinedAgain = a.sock.last();
  assert.equal(joinedAgain.token, a.reply.token);
  assert.equal(host.sock.take().length, 0); // nobody is told twice
});

test("DATA reaches the slots it names, and never the sender", () => {
  const h = new Harness();
  const host = h.host();
  const a = h.guest("a", 2);
  const b = h.guest("b", 3);
  host.sock.take();
  a.sock.take();
  h.send(host.sock, packet(RelayType.Data, { token: host.token, toMask: 0b0111, payload: Uint8Array.of(42) }));
  assert.equal(host.sock.take().length, 0);
  for (const s of [a.sock, b.sock]) {
    const got = s.last();
    assert.equal(got.type, RelayType.Relayed);
    assert.equal(got.index, 0);
    assert.deepEqual([...got.payload], [42]);
  }
  h.send(a.sock, packet(RelayType.Data, { token: a.reply.token, toMask: 0b0001, payload: Uint8Array.of(1, 2) }));
  assert.equal(host.sock.last().index, 1);
  assert.equal(b.sock.take().length, 0);
  assert.equal(h.room.stats.forwarded, 3);
});

test("PING answers with the room as it is", () => {
  const h = new Harness();
  const host = h.host();
  h.guest("a", 2);
  host.sock.take();
  h.send(host.sock, packet(RelayType.Ping, { token: host.token, stamp: 1234 }));
  const pong = host.sock.last();
  assert.equal(pong.type, RelayType.Pong);
  assert.equal(pong.stamp, 1234);
  assert.equal(pong.peers, 0b11);
});

test("a guest leaving tells the rest; the host leaving closes the room", () => {
  const h = new Harness();
  const host = h.host();
  const a = h.guest("a", 2);
  const b = h.guest("b", 3);
  host.sock.take();
  b.sock.take();
  h.send(a.sock, packet(RelayType.Leave, { token: a.reply.token }));
  assert.equal(a.sock.closedWith, CLOSE_NORMAL);
  const update = host.sock.last();
  assert.equal(update.peers, 0b101);
  assert.equal(update.closed, RoomClose.Open);
  assert.equal(b.sock.last().peers, 0b101);

  h.send(host.sock, packet(RelayType.Leave, { token: host.token }));
  const closed = b.sock.last();
  assert.equal(closed.type, RelayType.RoomUpdate);
  assert.equal(closed.closed, RoomClose.HostLeft);
  assert.equal(b.sock.closedWith, CLOSE_NORMAL);
  assert.equal(host.sock.closedWith, CLOSE_NORMAL);
  assert.ok(!h.room.busy());
  assert.equal(h.room.stats.roomsClosed, 1);
  // The code is free for a new room now.
  const again = h.host(9);
  assert.equal(again.sock.state?.slot, 0);
});

test("a dropped connection keeps its seat until the peer timeout", () => {
  const h = new Harness();
  const host = h.host();
  const a = h.guest("a", 2);
  host.sock.take();
  h.close(a.sock);
  h.wait(4000);
  h.send(host.sock, packet(RelayType.Ping, { token: host.token }));
  assert.equal(host.sock.last().peers, 0b11); // still seated

  // Back on a new connection: its first packet carries the token.
  const back = h.open("a again", "rejoin");
  h.send(back, packet(RelayType.Ping, { token: a.reply.token, stamp: 5 }));
  assert.equal(back.last().type, RelayType.Pong);
  assert.equal(back.state?.slot, 1);
  assert.equal(h.room.stats.rejoins, 1);
  h.send(host.sock, packet(RelayType.Data, { token: host.token, toMask: 0b10, payload: Uint8Array.of(7) }));
  assert.equal(back.last().type, RelayType.Relayed);
});

test("a seat whose player never comes back is dropped after ten seconds", () => {
  const h = new Harness();
  const host = h.host();
  const a = h.guest("a", 2);
  host.sock.take();
  h.close(a.sock);
  h.wait(5000);
  h.send(host.sock, packet(RelayType.Ping, { token: host.token }));
  h.wait(5001);
  h.send(host.sock, packet(RelayType.Ping, { token: host.token }));
  const got = host.sock.take();
  assert.equal(got[0]!.type, RelayType.Pong);
  const update = got.find((p) => p.type === RelayType.RoomUpdate);
  assert.ok(update, "the host hears the guest is gone");
  assert.equal(update.peers, 0b01);
  assert.equal(h.room.stats.timeouts, 1);
  // The old token is worthless now.
  const late = h.open("late", "rejoin");
  h.send(late, packet(RelayType.Ping, { token: a.reply.token }));
  assert.equal(late.last().error, RelayError.BadToken);
  assert.equal(late.closedWith, CLOSE_NORMAL);
});

test("a silent host closes the room for everyone", () => {
  const h = new Harness();
  h.host();
  const a = h.guest("a", 2);
  for (let i = 0; i < 11; i++) {
    h.wait(1000);
    h.send(a.sock, packet(RelayType.Ping, { token: a.reply.token }));
  }
  const closed = a.sock.take().find((p) => p.type === RelayType.RoomUpdate);
  assert.equal(closed?.closed, RoomClose.HostLeft);
  assert.equal(a.sock.closedWith, CLOSE_NORMAL);
});

test("a new connection with the token replaces the old one", () => {
  const h = new Harness();
  const host = h.host();
  const back = h.open("host again", "rejoin");
  h.send(back, packet(RelayType.Ping, { token: host.token }));
  assert.equal(host.sock.closedWith, CLOSE_NORMAL);
  assert.equal(back.last().type, RelayType.Pong);
  h.close(host.sock); // the old socket's close arriving late changes nothing
  h.send(back, packet(RelayType.Ping, { token: host.token }));
  assert.equal(back.last().peers, 0b1);
});

test("no DATA for fifteen minutes closes the room", () => {
  const h = new Harness();
  const host = h.host();
  for (let i = 0; i < 15 * 60; i++) {
    h.wait(1000);
    h.send(host.sock, packet(RelayType.Ping, { token: host.token }));
  }
  h.wait(1000);
  h.send(host.sock, packet(RelayType.Ping, { token: host.token }));
  const closed = host.sock.take().find((p) => p.type === RelayType.RoomUpdate);
  assert.equal(closed?.closed, RoomClose.Expired);
});

test("a different protocol version is told so", () => {
  const h = new Harness();
  const s = h.open("old", "create");
  const create = encodeRelay(packet(RelayType.Create, { nonce: 0x55 }));
  create[2] = 2;
  h.raw(s, create);
  const err = s.last();
  assert.equal(err.type, RelayType.Error);
  assert.equal(err.error, RelayError.BadVersion);
  assert.equal(err.nonce, 0x55);
  assert.equal(s.closedWith, CLOSE_NORMAL);
});

test("each connection may send 600 packets a second", () => {
  const h = new Harness();
  const host = h.host();
  host.sock.take();
  for (let i = 0; i < 700; i++) h.send(host.sock, packet(RelayType.Ping, { token: host.token }));
  assert.ok(h.room.stats.rateLimited >= 99);
  assert.ok(host.sock.take().length <= 600);
});

test("the wrong request on a connection is ignored, garbage too", () => {
  const h = new Harness();
  h.host();
  const s = h.open("j", "join");
  h.send(s, packet(RelayType.Create, { nonce: 1 }));
  h.raw(s, Uint8Array.of(1, 2, 3));
  h.send(s, packet(RelayType.Pong));
  assert.equal(s.take().length, 0);
  assert.equal(s.closedWith, null);
  assert.equal(h.room.stats.malformed, 2);
});

test("a connection that never asks is closed", () => {
  const h = new Harness();
  const s = h.open("idle", "join");
  h.wait(16_000);
  h.apply(h.room.sweep(h.now));
  assert.equal(s.closedWith, CLOSE_NORMAL);
  assert.ok(!h.room.busy());
});

test("after hibernation the room is rebuilt from what the sockets carry", () => {
  const h = new Harness();
  const host = h.host();
  const a = h.guest("a", 2);
  assert.ok(isConnState(host.sock.state));
  assert.ok(isConnState(a.sock.state));

  const woken = new RoomCore<Sock>(() => 0x9999n);
  woken.restore(host.sock, host.sock.state!, h.now);
  woken.restore(a.sock, a.sock.state!, h.now);
  assert.equal(woken.code, "BCDFGH");
  assert.equal(woken.peerMask(), 0b11);
  host.sock.take();
  a.sock.take();
  const out = woken.message(a.sock, encodeRelay(packet(RelayType.Data, { token: a.reply.token, toMask: 1, payload: Uint8Array.of(3) })), h.now);
  const sent = out.filter((x) => x.kind === "send");
  assert.equal(sent.length, 1);
  assert.equal(sent[0]!.to, host.sock);
  // A third player can still join the woken room.
  const b = new Sock("b");
  for (const x of woken.open(b, "join", "BCDFGH", h.now)) if (x.kind === "attach") b.state = x.state;
  const joined = woken.message(b, encodeRelay(packet(RelayType.Join, { nonce: 4, code: "BCDFGH" })), h.now);
  const reply = joined.find((x) => x.kind === "send" && x.to === b);
  assert.ok(reply && reply.kind === "send");
  assert.equal(decodeRelay(reply.data)?.index, 2);
});

test("attachments are checked before they are trusted", () => {
  assert.ok(isConnState({ v: 1, code: "BCDFGH", intent: "join", slot: 2, token: "00000000000000ff", nonce: 3 }));
  assert.ok(isConnState({ v: 1, code: "BCDFGH", intent: "create", slot: -1, token: "", nonce: 0 }));
  assert.ok(!isConnState(null));
  assert.ok(!isConnState({ v: 2, code: "BCDFGH", intent: "join", slot: 0, token: "", nonce: 0 }));
  assert.ok(!isConnState({ v: 1, code: "BCDFGH", intent: "spectate", slot: 0, token: "", nonce: 0 }));
  assert.ok(!isConnState({ v: 1, code: "BCDFGH", intent: "join", slot: 4, token: "", nonce: 0 }));
  assert.ok(!isConnState({ v: 1, code: "BCDFGH", intent: "join", slot: 1, token: "xyz", nonce: 0 }));
});
