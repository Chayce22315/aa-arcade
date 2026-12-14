// One room of the Cloudflare relay, with no Cloudflare in it: messages in, actions out, time passed in.
// The rules are server/relay/RelayRooms.cpp's (docs/ONLINE.md "Hosting a relay"):
//  - the host is slot 0 and the room closes when the host leaves;
//  - a player silent for peerTimeoutMs loses the seat, and a room with no DATA for roomIdleMs closes;
//  - each connection may send packetsPerSecond;
//  - a repeated CREATE or JOIN (its reply crossed a reconnect) gets the same answer again.
// What a WebSocket adds: a seat outlives its connection until the peer timeout, and any packet with
// the seat's token, on a new connection to /v1/rejoin/<code>, puts the player back in it.

import { Bucket } from "./limits.ts";
import {
  MAX_DATAGRAM,
  MAX_PEERS,
  PROTOCOL_VERSION,
  RelayError,
  RelayType,
  RoomClose,
  decodeRelay,
  encodeRelay,
  handshakeNonce,
  packet,
  peekRelayHeader,
  type RelayPacket,
} from "./protocol.ts";

export type Intent = "create" | "join" | "rejoin";

// What a connection carries through hibernation (WebSocket.serializeAttachment).
export interface ConnState {
  v: 1;
  code: string;
  intent: Intent;
  slot: number; // -1 until the connection holds a seat
  token: string; // the seat's token, 16 hex digits ("" without a seat)
  nonce: number; // the CREATE or JOIN that got the seat
}

export type Action<C> =
  | { kind: "send"; to: C; data: Uint8Array }
  | { kind: "close"; to: C; code: number; reason: string }
  | { kind: "attach"; to: C; state: ConnState };

export interface RoomLimits {
  packetsPerSecond: number;
  peerTimeoutMs: number;
  roomIdleMs: number;
  handshakeTimeoutMs: number; // a connection that never asks for anything is closed
}

export const DEFAULT_ROOM_LIMITS: RoomLimits = {
  packetsPerSecond: 600,
  peerTimeoutMs: 10_000,
  roomIdleMs: 15 * 60_000,
  handshakeTimeoutMs: 15_000,
};

// The relay is done with the connection (the game does not come back after it).
export const CLOSE_NORMAL = 1000;

export interface RoomStats {
  packetsIn: number;
  malformed: number;
  rateLimited: number;
  forwarded: number;
  roomsCreated: number;
  roomsClosed: number;
  joins: number;
  refused: number;
  rejoins: number;
  timeouts: number;
}

interface Seat<C> {
  token: bigint;
  nonce: number;
  conn: C | null; // null while the player is reconnecting
  lastSeen: number;
}

interface Conn {
  intent: Intent;
  slot: number;
  opened: number;
  packets: Bucket;
}

export const isIntent = (v: unknown): v is Intent => v === "create" || v === "join" || v === "rejoin";

export function isConnState(v: unknown): v is ConnState {
  if (typeof v !== "object" || v === null) return false;
  const s = v as Record<string, unknown>;
  return (
    s.v === 1 &&
    typeof s.code === "string" &&
    isIntent(s.intent) &&
    typeof s.slot === "number" &&
    Number.isInteger(s.slot) &&
    s.slot >= -1 &&
    s.slot < MAX_PEERS &&
    typeof s.token === "string" &&
    /^([0-9a-f]{16})?$/.test(s.token) &&
    typeof s.nonce === "number"
  );
}

const hex16 = (v: bigint): string => v.toString(16).padStart(16, "0");

export class RoomCore<C> {
  code = "";
  readonly stats: RoomStats = {
    packetsIn: 0,
    malformed: 0,
    rateLimited: 0,
    forwarded: 0,
    roomsCreated: 0,
    roomsClosed: 0,
    joins: 0,
    refused: 0,
    rejoins: 0,
    timeouts: 0,
  };
  private seats: (Seat<C> | null)[] = [null, null, null, null];
  private readonly conns = new Map<C, Conn>();
  private lastData = 0;
  private readonly random: () => bigint;
  private readonly limits: RoomLimits;

  constructor(random: () => bigint, limits: RoomLimits = DEFAULT_ROOM_LIMITS) {
    this.random = random;
    this.limits = limits;
  }

  // Someone is in the room or asking to be: a new room cannot take this code.
  busy(): boolean {
    return this.conns.size > 0 || this.seats.some((s) => s !== null);
  }
  knows(conn: C): boolean {
    return this.conns.has(conn);
  }
  get connections(): number {
    return this.conns.size;
  }
  peerMask(): number {
    let m = 0;
    this.seats.forEach((s, i) => {
      if (s) m |= 1 << i;
    });
    return m;
  }

  // A new connection for this room's code.
  open(conn: C, intent: Intent, code: string, now: number): Action<C>[] {
    const out: Action<C>[] = [];
    this.sweep(now, out);
    if (!this.busy()) {
      this.code = code;
      this.lastData = now;
    }
    const c: Conn = { intent, slot: -1, opened: now, packets: new Bucket() };
    this.conns.set(conn, c);
    out.push(this.attach(conn, c));
    return out;
  }

  // A connection that was open before the relay hibernated, from what it carried.
  restore(conn: C, state: ConnState, now: number): void {
    if (!this.busy()) this.lastData = now;
    this.code = state.code;
    const c: Conn = { intent: state.intent, slot: -1, opened: now, packets: new Bucket() };
    this.conns.set(conn, c);
    if (state.slot >= 0 && state.token !== "" && !this.seats[state.slot]) {
      this.seats[state.slot] = { token: BigInt("0x" + state.token), nonce: state.nonce, conn, lastSeen: now };
      c.slot = state.slot;
    }
  }

  // The connection closed or failed. Its seat waits for the player to come back.
  closed(conn: C, now: number): Action<C>[] {
    const out: Action<C>[] = [];
    const c = this.conns.get(conn);
    if (c) {
      this.conns.delete(conn);
      const seat = c.slot >= 0 ? this.seats[c.slot] : null;
      if (seat && seat.conn === conn) seat.conn = null;
    }
    this.sweep(now, out);
    return out;
  }

  // Drops silent players and idle rooms. Runs before everything else (there are no timers).
  sweep(now: number, out: Action<C>[] = []): Action<C>[] {
    for (let i = 0; i < MAX_PEERS; i++) {
      const s = this.seats[i];
      if (s && now - s.lastSeen > this.limits.peerTimeoutMs) {
        this.stats.timeouts++;
        this.removeSeat(i, RoomClose.HostLeft, out);
      }
    }
    if (!this.seats[0] && this.seats.some((s) => s !== null)) this.closeRoom(RoomClose.HostLeft, out);
    if (this.seats[0] && now - this.lastData > this.limits.roomIdleMs) this.closeRoom(RoomClose.Expired, out);
    for (const [conn, c] of [...this.conns]) {
      if (c.slot < 0 && now - c.opened > this.limits.handshakeTimeoutMs) this.drop(conn, "nothing asked", out);
    }
    return out;
  }

  message(conn: C, data: Uint8Array, now: number): Action<C>[] {
    const out: Action<C>[] = [];
    this.stats.packetsIn++;
    this.sweep(now, out);
    const c = this.conns.get(conn);
    if (!c) return out;
    if (data.length > MAX_DATAGRAM) {
      this.stats.malformed++;
      return out;
    }
    if (!c.packets.take(now, 1000 / this.limits.packetsPerSecond, 1000)) {
      this.stats.rateLimited++;
      return out;
    }
    const header = peekRelayHeader(data);
    if (!header) {
      this.stats.malformed++;
      return out;
    }
    if (header.version !== PROTOCOL_VERSION) {
      // A different spindle: tell it, in the frozen header + ERROR layout every version keeps.
      this.stats.malformed++;
      const nonce = handshakeNonce(data);
      if (nonce !== null) this.refuse(conn, nonce, RelayError.BadVersion, out);
      return out;
    }
    const p = decodeRelay(data);
    if (!p) {
      this.stats.malformed++;
      return out;
    }
    switch (p.type) {
      case RelayType.Create:
        if (c.intent === "create") this.create(conn, c, p, now, out);
        break;
      case RelayType.Join:
        if (c.intent === "join") this.join(conn, c, p, now, out);
        break;
      case RelayType.Data:
      case RelayType.Ping:
      case RelayType.Leave:
        this.withToken(conn, c, p, now, out);
        break;
      default:
        this.stats.malformed++; // relay -> game packets are never accepted
    }
    return out;
  }

  // ---------------------------------------------------------------- requests

  private create(conn: C, c: Conn, p: RelayPacket, now: number, out: Action<C>[]): void {
    if (c.slot >= 0) {
      if (c.slot === 0 && this.seats[0]?.nonce === p.nonce) this.sendJoined(0, RelayType.Created, p.nonce, out);
      return;
    }
    if (this.seats.some((s) => s !== null)) return this.refuse(conn, p.nonce, RelayError.ServerFull, out);
    this.seats[0] = { token: this.newToken(), nonce: p.nonce, conn, lastSeen: now };
    c.slot = 0;
    this.lastData = now;
    this.stats.roomsCreated++;
    out.push(this.attach(conn, c));
    this.sendJoined(0, RelayType.Created, p.nonce, out);
  }

  private join(conn: C, c: Conn, p: RelayPacket, now: number, out: Action<C>[]): void {
    if (c.slot >= 0) {
      if (this.seats[c.slot]?.nonce === p.nonce && p.code === this.code) this.sendJoined(c.slot, RelayType.Joined, p.nonce, out);
      return;
    }
    if (p.code !== this.code || !this.seats[0]) return this.refuse(conn, p.nonce, RelayError.NoSuchRoom, out);
    const free = this.seats.indexOf(null);
    if (free < 0) return this.refuse(conn, p.nonce, RelayError.RoomFull, out);
    this.seats[free] = { token: this.newToken(), nonce: p.nonce, conn, lastSeen: now };
    c.slot = free;
    this.stats.joins++;
    out.push(this.attach(conn, c));
    this.sendJoined(free, RelayType.Joined, p.nonce, out);
    this.broadcastUpdate(RoomClose.Open, free, out);
  }

  private withToken(conn: C, c: Conn, p: RelayPacket, now: number, out: Action<C>[]): void {
    const slot = this.seats.findIndex((s) => s !== null && s.token === p.token);
    if (slot < 0) {
      if (p.type !== RelayType.Leave) this.send(conn, packet(RelayType.Error, { error: RelayError.BadToken }), out);
      this.drop(conn, "not in this room", out);
      return;
    }
    const seat = this.seats[slot]!;
    if (seat.conn !== conn) {
      // The player is back on a new connection: the token proves who it is.
      if (seat.conn !== null) this.drop(seat.conn, "replaced", out);
      const held = c.slot >= 0 ? this.seats[c.slot] : null;
      if (held && held !== seat && held.conn === conn) held.conn = null;
      seat.conn = conn;
      c.slot = slot;
      this.stats.rejoins++;
      out.push(this.attach(conn, c));
    }
    seat.lastSeen = now;
    switch (p.type) {
      case RelayType.Data: {
        this.lastData = now;
        const wire = encodeRelay(packet(RelayType.Relayed, { index: slot, payload: p.payload }));
        for (let i = 0; i < MAX_PEERS; i++) {
          const to = this.seats[i];
          if (!(p.toMask & (1 << i)) || i === slot || !to || !to.conn) continue;
          this.send(to.conn, wire, out);
          this.stats.forwarded++;
        }
        break;
      }
      case RelayType.Ping:
        this.send(conn, packet(RelayType.Pong, { stamp: p.stamp, peers: this.peerMask(), host: 0 }), out);
        break;
      case RelayType.Leave:
        this.removeSeat(slot, RoomClose.HostLeft, out);
        break;
    }
  }

  // ---------------------------------------------------------------- the room

  private sendJoined(slot: number, type: RelayType, nonce: number, out: Action<C>[]): void {
    const seat = this.seats[slot];
    if (!seat || !seat.conn) return;
    const p = packet(type, { nonce, code: this.code, token: seat.token, index: slot, peers: this.peerMask(), host: 0 });
    this.send(seat.conn, p, out);
  }

  private broadcastUpdate(closed: RoomClose, except: number, out: Action<C>[]): void {
    const wire = encodeRelay(packet(RelayType.RoomUpdate, { peers: this.peerMask(), host: 0, closed }));
    this.seats.forEach((s, i) => {
      if (s && s.conn && i !== except) this.send(s.conn, wire, out);
    });
  }

  // A player is gone; the room closes (and tells the rest) when it was the host or the last one.
  private removeSeat(slot: number, hostReason: RoomClose, out: Action<C>[]): void {
    const seat = this.seats[slot];
    if (!seat) return;
    this.seats[slot] = null;
    if (seat.conn !== null) this.drop(seat.conn, "left the room", out);
    if (slot === 0 || this.peerMask() === 0) return this.closeRoom(hostReason, out);
    this.broadcastUpdate(RoomClose.Open, -1, out);
  }

  private closeRoom(why: RoomClose, out: Action<C>[]): void {
    if (this.seats.some((s) => s !== null)) this.stats.roomsClosed++;
    this.broadcastUpdate(why, -1, out);
    this.seats = [null, null, null, null];
    for (const conn of [...this.conns.keys()]) this.drop(conn, "the room closed", out);
  }

  // ---------------------------------------------------------------- connections

  private refuse(conn: C, nonce: number, error: RelayError, out: Action<C>[]): void {
    this.stats.refused++;
    this.send(conn, packet(RelayType.Error, { nonce, error }), out);
    this.drop(conn, "refused", out);
  }

  // The relay closes a connection (its seat, if any, stays until removed).
  private drop(conn: C, reason: string, out: Action<C>[]): void {
    const c = this.conns.get(conn);
    if (!c) return;
    this.conns.delete(conn);
    const seat = c.slot >= 0 ? this.seats[c.slot] : null;
    if (seat && seat.conn === conn) seat.conn = null;
    out.push({ kind: "close", to: conn, code: CLOSE_NORMAL, reason });
  }

  private send(conn: C, p: RelayPacket | Uint8Array, out: Action<C>[]): void {
    out.push({ kind: "send", to: conn, data: p instanceof Uint8Array ? p : encodeRelay(p) });
  }

  private attach(conn: C, c: Conn): Action<C> {
    const seat = c.slot >= 0 ? this.seats[c.slot] : null;
    const state: ConnState = {
      v: 1,
      code: this.code,
      intent: c.intent,
      slot: seat ? c.slot : -1,
      token: seat ? hex16(seat.token) : "",
      nonce: seat ? seat.nonce : 0,
    };
    return { kind: "attach", to: conn, state };
  }

  private newToken(): bigint {
    for (;;) {
      const t = this.random() & ((1n << 64n) - 1n);
      if (t !== 0n && !this.seats.some((s) => s?.token === t)) return t;
    }
  }
}
