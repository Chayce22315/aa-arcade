// Checks a running relay the way the game uses it (docs/ONLINE.md "A Cloudflare relay"):
//   npm run smoke -- wss://spindle-relay.<your subdomain>.workers.dev
// Opens a room, fails to join a wrong code, joins the right one, pings, sends DATA both ways, and
// leaves. Uses 2 creates' and 2 joins' worth of the relay's per-address limits.

import { RelayError, RelayType, decodeRelay, encodeRelay, packet, type RelayPacket } from "../src/protocol.ts";

const base = (process.argv[2] ?? "ws://127.0.0.1:8787").replace(/\/+$/, "");
if (!/^wss?:\/\//.test(base)) {
  console.error("usage: npm run smoke -- wss://your-relay.workers.dev");
  process.exit(2);
}

class Link {
  private readonly ws: WebSocket;
  private readonly queue: RelayPacket[] = [];
  private waiting: ((p: RelayPacket | null) => void) | null = null;
  closed = false;

  private constructor(ws: WebSocket) {
    this.ws = ws;
    ws.binaryType = "arraybuffer";
    ws.addEventListener("message", (e) => {
      if (typeof e.data === "string") return;
      const p = decodeRelay(new Uint8Array(e.data as ArrayBuffer));
      if (!p) return;
      if (this.waiting) {
        const w = this.waiting;
        this.waiting = null;
        w(p);
      } else {
        this.queue.push(p);
      }
    });
    ws.addEventListener("close", () => {
      this.closed = true;
      this.waiting?.(null);
      this.waiting = null;
    });
  }

  static open(route: string): Promise<Link> {
    return new Promise((resolve, reject) => {
      const ws = new WebSocket(base + route);
      const link = new Link(ws);
      ws.addEventListener("open", () => resolve(link), { once: true });
      ws.addEventListener("error", () => reject(new Error(`cannot open ${base + route}`)), { once: true });
    });
  }

  send(p: RelayPacket): void {
    this.ws.send(encodeRelay(p));
  }

  next(ms = 5000): Promise<RelayPacket | null> {
    const queued = this.queue.shift();
    if (queued) return Promise.resolve(queued);
    if (this.closed) return Promise.resolve(null);
    return new Promise((resolve) => {
      const timer = setTimeout(() => {
        this.waiting = null;
        resolve(null);
      }, ms);
      this.waiting = (p) => {
        clearTimeout(timer);
        resolve(p);
      };
    });
  }

  // The next packet of this type (room updates and the like in between are skipped).
  async expect(type: RelayType, what: string): Promise<RelayPacket> {
    for (;;) {
      const p = await this.next();
      if (!p) throw new Error(`${what}: no answer`);
      if (p.type === type) return p;
      if (p.type === RelayType.Error) throw new Error(`${what}: error ${p.error}`);
    }
  }

  close(): void {
    this.ws.close(1000);
  }
}

function check(ok: boolean, what: string): void {
  if (!ok) throw new Error(what);
  console.log(`ok   ${what}`);
}

async function main(): Promise<void> {
  const health = base.replace(/^ws/, "http");
  const page = await fetch(health + "/").then((r) => r.text(), () => "");
  check(page.startsWith("spindle relay"), `${health}/ answers "spindle relay"`);

  const host = await Link.open("/v1/create");
  host.send(packet(RelayType.Create, { nonce: 1 }));
  const created = await host.expect(RelayType.Created, "create");
  check(created.nonce === 1 && created.index === 0 && created.code.length === 6, `opened room ${created.code}`);

  const wrongCode = created.code === "BBBBBB" ? "CCCCCC" : "BBBBBB";
  const lost = await Link.open(`/v1/room/${wrongCode}`);
  lost.send(packet(RelayType.Join, { nonce: 2, code: wrongCode }));
  const refused = await lost.next();
  check(refused?.type === RelayType.Error && refused.error === RelayError.NoSuchRoom && refused.nonce === 2, "a wrong code is no such room");

  const guest = await Link.open(`/v1/room/${created.code}`);
  guest.send(packet(RelayType.Join, { nonce: 3, code: created.code }));
  const joined = await guest.expect(RelayType.Joined, "join");
  check(joined.index === 1 && joined.peers === 0b11, "joined as player 2");
  const update = await host.expect(RelayType.RoomUpdate, "room update");
  check(update.peers === 0b11, "the host heard about it");

  guest.send(packet(RelayType.Ping, { token: joined.token, stamp: 42 }));
  const pong = await guest.expect(RelayType.Pong, "ping");
  check(pong.stamp === 42 && pong.peers === 0b11, "ping answered");

  host.send(packet(RelayType.Data, { token: created.token, toMask: 0b10, payload: Uint8Array.of(1, 2, 3) }));
  const relayed = await guest.expect(RelayType.Relayed, "data to the guest");
  check(relayed.index === 0 && relayed.payload.join() === "1,2,3", "DATA reached the guest");
  guest.send(packet(RelayType.Data, { token: joined.token, toMask: 0b01, payload: Uint8Array.of(9) }));
  const back = await host.expect(RelayType.Relayed, "data to the host");
  check(back.index === 1 && back.payload.join() === "9", "DATA reached the host");

  host.send(packet(RelayType.Leave, { token: created.token }));
  const closed = await guest.expect(RelayType.RoomUpdate, "room closing");
  check(closed.closed === 1, "the host leaving closed the room");
  guest.close();
  host.close();
  console.log("PASS");
}

main().catch((e: unknown) => {
  console.error(`FAIL ${e instanceof Error ? e.message : String(e)}`);
  process.exit(1);
});
