// spindle's online relay as a Cloudflare Worker (docs/ONLINE.md "A Cloudflare relay"). The game
// speaks the UDP relay's packets over a WebSocket, one packet per binary message:
//   GET /v1/create              a new room: the Worker picks a free code and hands the socket to it
//   GET /v1/room/<CODE>         join that room
//   GET /v1/rejoin/<CODE>       back to a seat after a lost connection (the token says which)
// Each room is one Durable Object named by its code. It uses the WebSocket Hibernation API, so an
// idle room costs nothing, and keeps no storage: what a connection needs after hibernating rides on
// the socket itself (serializeAttachment).

import { DurableObject } from "cloudflare:workers";
import { RequestLimiter, type RequestKind } from "./limits.ts";
import { CODE_ALPHABET, CODE_LENGTH, RelayError, RelayType, encodeRelay, handshakeNonce, packet, validRoomCode } from "./protocol.ts";
import { RoomCore, isConnState, isIntent, type Action, type Intent } from "./room.ts";

export interface Env {
  ROOMS: DurableObjectNamespace<Room>;
}

const INTENT_HEADER = "X-Spindle-Intent";
const CODE_HEADER = "X-Spindle-Code";
const CREATE_ATTEMPTS = 8; // codes tried before a CREATE gives up (64 million codes: a clash is rare)

function randomToken(): bigint {
  return crypto.getRandomValues(new BigUint64Array(1))[0]!;
}

function randomCode(): string {
  const r = crypto.getRandomValues(new Uint32Array(CODE_LENGTH));
  let code = "";
  for (const v of r) code += CODE_ALPHABET[v % CODE_ALPHABET.length];
  return code;
}

// ---------------------------------------------------------------- one room

export class Room extends DurableObject<Env> {
  private readonly core = new RoomCore<WebSocket>(randomToken);

  constructor(ctx: DurableObjectState, env: Env) {
    super(ctx, env);
    // Waking from hibernation: the connections are still open; rebuild the room from them.
    const now = Date.now();
    for (const ws of ctx.getWebSockets()) {
      const state: unknown = ws.deserializeAttachment();
      if (isConnState(state)) this.core.restore(ws, state, now);
      else close(ws, 1011, "lost its state");
    }
  }

  override async fetch(request: Request): Promise<Response> {
    const intent = request.headers.get(INTENT_HEADER);
    const code = request.headers.get(CODE_HEADER) ?? "";
    if (!isIntent(intent) || !validRoomCode(code)) return new Response("bad request", { status: 400 });
    const now = Date.now();
    this.apply(this.core.sweep(now));
    if (intent === "create" && this.core.busy()) return new Response("taken", { status: 409 });
    const pair = new WebSocketPair();
    const client = pair[0];
    const server = pair[1];
    this.ctx.acceptWebSocket(server);
    this.apply(this.core.open(server, intent, code, now));
    return new Response(null, { status: 101, webSocket: client });
  }

  override async webSocketMessage(ws: WebSocket, message: string | ArrayBuffer): Promise<void> {
    if (!(message instanceof ArrayBuffer)) return; // relay packets are binary
    this.adopt(ws);
    this.apply(this.core.message(ws, new Uint8Array(message), Date.now()));
  }

  override async webSocketClose(ws: WebSocket, code: number): Promise<void> {
    this.apply(this.core.closed(ws, Date.now()));
    close(ws, code === 1005 || code === 1006 ? 1000 : code, "bye");
  }

  override async webSocketError(ws: WebSocket): Promise<void> {
    this.apply(this.core.closed(ws, Date.now()));
  }

  // A socket the room has not seen since it woke (belt and braces: the constructor restores them all).
  private adopt(ws: WebSocket): void {
    if (this.core.knows(ws)) return;
    const state: unknown = ws.deserializeAttachment();
    if (isConnState(state)) this.core.restore(ws, state, Date.now());
  }

  private apply(actions: Action<WebSocket>[]): void {
    for (const a of actions) {
      try {
        if (a.kind === "send") a.to.send(a.data);
        else if (a.kind === "attach") a.to.serializeAttachment(a.state);
        else a.to.close(a.code, a.reason);
      } catch {
        // the socket is already gone: nothing to tell it
      }
    }
  }
}

function close(ws: WebSocket, code: number, reason: string): void {
  try {
    ws.close(code, reason);
  } catch {
    // already closed
  }
}

// ---------------------------------------------------------------- the Worker

const limiter = new RequestLimiter();

interface Route {
  kind: RequestKind;
  code: string; // "" for create
}

function route(pathname: string): Route | null {
  const m = /\/v1\/(create|room\/([A-Z]+)|rejoin\/([A-Z]+))$/.exec(pathname);
  if (!m) return null;
  if (m[1] === "create") return { kind: "create", code: "" };
  const code = m[2] ?? m[3] ?? "";
  if (!validRoomCode(code)) return null;
  return { kind: m[2] !== undefined ? "join" : "rejoin", code };
}

// Answers the socket's CREATE or JOIN with an ERROR, then closes it, so the game can say why.
function refuse(error: RelayError): Response {
  const pair = new WebSocketPair();
  const client = pair[0];
  const server = pair[1];
  server.accept();
  server.addEventListener("message", async (event) => {
    // A Worker's own WebSocket hands binary messages over as a Blob on current compatibility
    // dates (as browsers do); the Durable Object's hibernation handler gets an ArrayBuffer.
    const data: unknown = event.data;
    const bytes =
      data instanceof ArrayBuffer ? new Uint8Array(data) : data instanceof Blob ? new Uint8Array(await data.arrayBuffer()) : null;
    if (!bytes) return;
    const nonce = handshakeNonce(bytes);
    if (nonce === null) return;
    try {
      server.send(encodeRelay(packet(RelayType.Error, { nonce, error })));
      server.close(1000, "refused");
    } catch {
      // the game already went away
    }
  });
  return new Response(null, { status: 101, webSocket: client });
}

function forward(env: Env, request: Request, intent: Intent, code: string): Promise<Response> {
  const headers = new Headers(request.headers);
  headers.set(INTENT_HEADER, intent);
  headers.set(CODE_HEADER, code);
  const stub = env.ROOMS.get(env.ROOMS.idFromName(code));
  return stub.fetch(new Request(request, { headers }));
}

export default {
  async fetch(request: Request, env: Env): Promise<Response> {
    const url = new URL(request.url);
    const r = route(url.pathname);
    if (!r) {
      if (url.pathname === "/" || url.pathname === "") return new Response("spindle relay\n", { headers: { "content-type": "text/plain" } });
      return new Response("not found\n", { status: 404 });
    }
    if (request.headers.get("Upgrade")?.toLowerCase() !== "websocket") return new Response("this is a WebSocket relay\n", { status: 426 });
    const address = request.headers.get("CF-Connecting-IP") ?? "local";
    if (!limiter.allow(address, r.kind, Date.now())) {
      // A rejoin retries by itself; a CREATE or JOIN gets told why.
      return r.kind === "rejoin" ? new Response("slow down\n", { status: 429 }) : refuse(RelayError.RateLimited);
    }
    if (r.kind !== "create") return forward(env, request, r.kind, r.code);
    for (let attempt = 0; attempt < CREATE_ATTEMPTS; attempt++) {
      const response = await forward(env, request, "create", randomCode());
      if (response.status !== 409) return response;
    }
    return refuse(RelayError.ServerFull);
  },
} satisfies ExportedHandler<Env>;
