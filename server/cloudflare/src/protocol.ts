// spindle's relay packets (src/net/Protocol.hpp and docs/ONLINE.md "Protocol"), byte for byte: the
// game sends the same packets to this relay as to the UDP one, one per binary WebSocket message.
// Little-endian; every decoder checks every length and value and returns null for anything malformed.

export const MAGIC0 = 0x53; // 'S'
export const MAGIC1 = 0x4e; // 'N'
export const PROTOCOL_VERSION = 1;
export const HEADER_SIZE = 4; // magic, version, type
export const HANDSHAKE_SIZE = 32; // CREATE and JOIN are padded to this
export const MAX_DATAGRAM = 512;
export const MAX_PAYLOAD = 480; // peer bytes inside one DATA
export const MAX_PEERS = 4;
export const CODE_LENGTH = 6;
export const CODE_ALPHABET = "BCDFGHJKLMNPQRSTVWXZ";

export const RelayType = {
  Create: 1,
  Created: 2,
  Join: 3,
  Joined: 4,
  Error: 5,
  Data: 6,
  Relayed: 7,
  Ping: 8,
  Pong: 9,
  Leave: 10,
  RoomUpdate: 11,
} as const;
export type RelayType = (typeof RelayType)[keyof typeof RelayType];

export const RelayError = {
  None: 0,
  NoSuchRoom: 1,
  RoomFull: 2,
  RateLimited: 3,
  ServerFull: 4,
  BadVersion: 5,
  BadToken: 6,
} as const;
export type RelayError = (typeof RelayError)[keyof typeof RelayError];

export const RoomClose = { Open: 0, HostLeft: 1, Expired: 2, Shutdown: 3 } as const;
export type RoomClose = (typeof RoomClose)[keyof typeof RoomClose];

export interface RelayPacket {
  type: RelayType;
  nonce: number; // Create, Created, Join, Joined, Error
  code: string; // Created, Join, Joined
  token: bigint; // Created, Joined, Data, Ping, Leave
  index: number; // Created, Joined: your slot; Relayed: the sender's slot
  peers: number; // Created, Joined, Pong, RoomUpdate: one bit per occupied slot
  host: number;
  toMask: number; // Data: one bit per recipient slot
  stamp: number; // Ping, Pong
  error: RelayError;
  closed: RoomClose;
  payload: Uint8Array; // Data, Relayed
}

export function packet(type: RelayType, fields: Partial<RelayPacket> = {}): RelayPacket {
  return {
    type,
    nonce: 0,
    code: "",
    token: 0n,
    index: 0,
    peers: 0,
    host: 0,
    toMask: 0,
    stamp: 0,
    error: RelayError.None,
    closed: RoomClose.Open,
    payload: new Uint8Array(0),
    ...fields,
  };
}

export function validRoomCode(code: string): boolean {
  if (code.length !== CODE_LENGTH) return false;
  for (const c of code) if (!CODE_ALPHABET.includes(c)) return false;
  return true;
}

const U64_MASK = (1n << 64n) - 1n;

class Writer {
  private bytes: number[] = [];
  u8(v: number): void {
    this.bytes.push(v & 0xff);
  }
  u32(v: number): void {
    for (let i = 0; i < 4; i++) this.bytes.push((v >>> (8 * i)) & 0xff);
  }
  u64(v: bigint): void {
    const x = v & U64_MASK;
    for (let i = 0n; i < 8n; i++) this.bytes.push(Number((x >> (8n * i)) & 0xffn));
  }
  raw(b: Uint8Array): void {
    for (const x of b) this.bytes.push(x);
  }
  code(c: string): void {
    for (let i = 0; i < CODE_LENGTH; i++) this.bytes.push(i < c.length ? c.charCodeAt(i) & 0xff : 0x3f /* '?' */);
  }
  padTo(size: number): void {
    while (this.bytes.length < size) this.bytes.push(0);
  }
  take(): Uint8Array {
    return Uint8Array.from(this.bytes);
  }
}

// Like src/net/Wire.hpp's ByteReader: a short read clears ok and later reads return zero.
class Reader {
  private pos = 0;
  ok = true;
  private readonly data: Uint8Array;
  constructor(data: Uint8Array) {
    this.data = data;
  }
  private need(n: number): boolean {
    if (!this.ok || this.data.length - this.pos < n) {
      this.ok = false;
      return false;
    }
    return true;
  }
  u8(): number {
    if (!this.need(1)) return 0;
    return this.data[this.pos++]!;
  }
  u32(): number {
    if (!this.need(4)) return 0;
    let v = 0;
    for (let i = 0; i < 4; i++) v += this.data[this.pos++]! * 2 ** (8 * i);
    return v;
  }
  u64(): bigint {
    if (!this.need(8)) return 0n;
    let v = 0n;
    for (let i = 0n; i < 8n; i++) v |= BigInt(this.data[this.pos++]!) << (8n * i);
    return v;
  }
  code(): string {
    if (!this.need(CODE_LENGTH)) return "";
    const c = String.fromCharCode(...this.data.subarray(this.pos, this.pos + CODE_LENGTH));
    this.pos += CODE_LENGTH;
    if (!validRoomCode(c)) this.ok = false;
    return c;
  }
  rest(): Uint8Array {
    const out = this.data.slice(this.pos);
    this.pos = this.data.length;
    return out;
  }
  done(): boolean {
    return this.ok && this.pos === this.data.length;
  }
}

function header(w: Writer, type: RelayType): void {
  w.u8(MAGIC0);
  w.u8(MAGIC1);
  w.u8(PROTOCOL_VERSION);
  w.u8(type);
}

export function encodeRelay(p: RelayPacket): Uint8Array {
  const w = new Writer();
  header(w, p.type);
  switch (p.type) {
    case RelayType.Create:
      w.u32(p.nonce);
      w.padTo(HANDSHAKE_SIZE);
      break;
    case RelayType.Join:
      w.u32(p.nonce);
      w.code(p.code);
      w.padTo(HANDSHAKE_SIZE);
      break;
    case RelayType.Created:
    case RelayType.Joined:
      w.u32(p.nonce);
      w.code(p.code);
      w.u64(p.token);
      w.u8(p.index);
      w.u8(p.peers);
      w.u8(p.host);
      break;
    case RelayType.Error:
      w.u32(p.nonce);
      w.u8(p.error);
      break;
    case RelayType.Data:
      w.u64(p.token);
      w.u8(p.toMask);
      w.raw(p.payload);
      break;
    case RelayType.Relayed:
      w.u8(p.index);
      w.raw(p.payload);
      break;
    case RelayType.Ping:
      w.u64(p.token);
      w.u32(p.stamp);
      break;
    case RelayType.Pong:
      w.u32(p.stamp);
      w.u8(p.peers);
      w.u8(p.host);
      break;
    case RelayType.Leave:
      w.u64(p.token);
      break;
    case RelayType.RoomUpdate:
      w.u8(p.peers);
      w.u8(p.host);
      w.u8(p.closed);
      break;
  }
  return w.take();
}

export interface RelayHeader {
  version: number;
  type: number;
}

// The header alone (magic checked), so the relay can tell a different spindle to update.
export function peekRelayHeader(data: Uint8Array): RelayHeader | null {
  if (data.length < HEADER_SIZE || data[0] !== MAGIC0 || data[1] !== MAGIC1) return null;
  return { version: data[2]!, type: data[3]! };
}

// A CREATE's or JOIN's nonce in the layout every version keeps (header, then the nonce), so an
// ERROR can answer a request this relay cannot otherwise read.
export function handshakeNonce(data: Uint8Array): number | null {
  const h = peekRelayHeader(data);
  if (!h || (h.type !== RelayType.Create && h.type !== RelayType.Join) || data.length < HEADER_SIZE + 5) return null;
  return (data[4]! | (data[5]! << 8) | (data[6]! << 16) | (data[7]! << 24)) >>> 0;
}

const slotMask = (m: number): boolean => (m & ~0x0f) === 0;

export function decodeRelay(data: Uint8Array): RelayPacket | null {
  const h = peekRelayHeader(data);
  if (!h || h.version !== PROTOCOL_VERSION || data.length > MAX_DATAGRAM) return null;
  const r = new Reader(data.subarray(HEADER_SIZE));
  const p = packet(h.type as RelayType);
  switch (h.type) {
    case RelayType.Create:
      if (data.length < HANDSHAKE_SIZE) return null;
      p.nonce = r.u32();
      r.rest();
      break;
    case RelayType.Join:
      if (data.length < HANDSHAKE_SIZE) return null;
      p.nonce = r.u32();
      p.code = r.code();
      r.rest();
      break;
    case RelayType.Created:
    case RelayType.Joined:
      p.nonce = r.u32();
      p.code = r.code();
      p.token = r.u64();
      p.index = r.u8();
      p.peers = r.u8();
      p.host = r.u8();
      if (p.index >= MAX_PEERS || p.host >= MAX_PEERS || !slotMask(p.peers)) return null;
      break;
    case RelayType.Error: {
      p.nonce = r.u32();
      const e = r.u8();
      if (e > RelayError.BadToken) return null;
      p.error = e as RelayError;
      break;
    }
    case RelayType.Data: {
      p.token = r.u64();
      p.toMask = r.u8();
      const rest = r.rest();
      if (!slotMask(p.toMask) || rest.length === 0 || rest.length > MAX_PAYLOAD) return null;
      p.payload = rest;
      break;
    }
    case RelayType.Relayed: {
      p.index = r.u8();
      const rest = r.rest();
      if (p.index >= MAX_PEERS || rest.length === 0 || rest.length > MAX_PAYLOAD) return null;
      p.payload = rest;
      break;
    }
    case RelayType.Ping:
      p.token = r.u64();
      p.stamp = r.u32();
      break;
    case RelayType.Pong:
      p.stamp = r.u32();
      p.peers = r.u8();
      p.host = r.u8();
      if (!slotMask(p.peers) || p.host >= MAX_PEERS) return null;
      break;
    case RelayType.Leave:
      p.token = r.u64();
      break;
    case RelayType.RoomUpdate: {
      p.peers = r.u8();
      p.host = r.u8();
      const c = r.u8();
      if (!slotMask(p.peers) || p.host >= MAX_PEERS || c > RoomClose.Shutdown) return null;
      p.closed = c as RoomClose;
      break;
    }
    default:
      return null;
  }
  return r.done() ? p : null;
}
