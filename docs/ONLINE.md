# Online play

Up to four devices play one match together over the internet. One player hosts: the relay gives the
room a six-letter code, the host sends it to friends, and they join the host's lobby with it. Every
packet goes through a small relay, so nobody needs to open a port, and the relay never sees anything
but opaque bytes and room bookkeeping. The relay is either `spindle_relay` (UDP, a program you run)
or the same rules as a Cloudflare Worker that the game reaches over a secure WebSocket (`wss://`,
"A Cloudflare relay" below).

The netcode is rollback: every device simulates the whole match itself, applies its own presses at
once, predicts the others (no press), and replays from the last agreed tick when their real input
arrives. The match is deterministic (fixed 240 Hz ticks, integer-seeded randomness, Lua bots with a
seeded PCG32), so the same presses give the same match everywhere.

## Playing online

Online is always free play, whatever the cabinet's coin settings, and every device brings one player.

**Getting there.** From the attract or insert coin screen:

- desktops: `O` (`[Keys.System] online`, docs/SETTINGS.md)
- a gamepad: back (select), except where back is the coin button of a cabinet that takes coins
  (`[Input] gamepad_coin` with free play off)
- phones and tablets: **play online**, the first row of the gear menu

The online menu has *host a room*, *join a room*, *watch a room*, *your name* and *back*. Its music is
the lobby's.

**Your name** is what the others see on your seat and lane: A-Z and 0-9, up to 8. Empty shows your
seat (P1 - P4). It is kept in `[Online] name`.

**Hosting.** *host a room* asks the relay for a room and shows its six-letter code, big. *copy code*
puts it on the clipboard; on a phone *share code* opens the share sheet. The host's seat rows set the
empty seats: open, or a CPU (easy, normal, hard, expert) that the host's device plays.

**Joining.** *join a room*, then the host's code:

- desktops: type it (ctrl+V pastes), or turn the wheel with left / right and press enter on a letter
- phones: a keypad of the 20 letters codes use (`BCDFGHJKLMNPQRSTVWXZ`), with paste and del

With six letters the cursor waits on *join*. Back erases a letter, and on an empty code leaves.

**The lobby** lists the four seats with names, ping bars (3 under 90 ms, 2 under 180 ms, else 1),
a check mark for ready and each player's vote. Every device votes for its own player (*vote*: left /
right picks a mode, select casts it and marks you ready). The modes are the cabinet's enabled ones
except gauntlet (it needs a level pack); teams only with four players. When the host picks *start*
(two players or more; the row counts the votes), the most voted mode plays, a tie going to the host's
random pick.

**In the match** your lane says "you"; the others show their names and a ping dot after "Pn", and CPU
seats show their level. Four emotes, "gg", "nice!", "oof" and ":3", pop over the sender's lane on
every device:

- desktops: between rounds the four show under your lane; left / right choose and `O` says it
- phones: the speech bubble button left of the pause button, at any time

An online match never stops for one device. The pause key, a phone's pause button or Android's back
open the menu over the running match: *back to the game* closes it, *leave room* (it asks first)
leaves the room while the others play on.

**After the match** the results stay up with the room's code. The host picks *rematch* (the same mode
again, a new seed) or *back to the room* (both wait 3 s so nobody skips the results by accident);
everyone can *leave room*. The lobby keeps its code.

**Leaving.** A player who leaves a match is knocked out at the same tick on every device ("P3 left").
When the host leaves, the room closes and everyone goes back to the online menu ("the host left").
There is no host migration and no joining a match already running.

**What counts.** An online match that ends normally updates the cabinet's stats and achievements
(finishing one earns *long distance*) and Game Center, where only this device's player counts. It
never writes the local high score tables or a replay. A match that ends out of sync, or that you
leave, counts for nothing.

**Watching a room.** *watch a room*, then the room's code (typed as for *join*). A watcher takes no seat
and has no stations, votes or emotes: it sees the room's lobby ("watching the room", the host's banner
says "someone is watching") and then the match in the spectator view, the same one the extras' *watch*
uses (docs/RULES.md "Watch"): the lane in focus big, the others small, a live scoreboard and a feed of
lost tries, knockouts, leavers and the winner. Left / right (or a tap on a lane) moves the focus; when
the lane in focus goes out, the focus moves to the best player still in.

- Players plus watchers fit the room's four places: a fifth device gets "that room is full".
- A watcher can open a room whose match is already running: it gets the match from its start and
  catches up at up to 16 ticks a tick (quietly: no sounds while more than 2 s behind), then follows.
- A watcher plays a quarter of a second (60 ticks) behind the room and never guesses, so it never
  rolls back. Nobody waits for a watcher: the players' time sync and drops leave watchers out.
- Nothing counts on a watcher's device: no stats, achievements, high scores or replays.
- A watcher that leaves, or whose connection drops, changes nothing for the players.

**The connection monitor.** In a room and over its match, `N` (`[Keys.System] netinfo`) or, on a
phone, the signal-bars button under the top-right corner shows or hides a panel:

- **connection**: one grade for the room, good, fair or poor: the worst of the slowest device's ping
  (good under 90 ms, fair under 180 ms), the spread of its recent pings (good under 20 ms, fair under
  50 ms) and the rollbacks a second (good under 4, fair under 12). Alone in a room the relay's ping
  counts. A relay that is reconnecting, or silent for 2.5 s, is poor. The limits are named constants
  in `src/net/NetMonitor.hpp`, uncalibrated beyond the lobby's ping bars.
- **relay**: udp, ws or wss (loopback in the self-test), connected or reconnecting, how many times a
  WebSocket came back, its round trip, and the last error, if any.
- **each other device**: its name (or "watcher", and which is the host), ping bars, the ping, and the
  last 10 s of pings as a line (faint lines mark the good and fair limits).
- **in a match**: rollbacks a second (over the last 3 s), the deepest rollback in ticks, and the ticks
  this device skipped to stay in time with the others.

Samples are taken every quarter second of play; the panel is drawn over the lobby or the lanes and
changes nothing in the match.

**What the screen says when it can't:**

| Message | Why |
|---|---|
| online isn't set up in this build | no `[Online] server` and no relay built in (`SPINDLE_RELAY_ADDRESS`) |
| the online server "..." isn't an address | `[Online] server` is not `host`, `host:port` or `[ipv6]:port` |
| can't reach the online server - check the connection | the relay's name did not resolve, no answer to the room request for 5 s, or the relay silent for 10 s |
| no room with that code | a typo, or the room has closed |
| that room is full | four devices already (players and watchers) |
| that room is in a match - try again after it | no joining mid-match |
| that room plays a different version of spindle | the host runs another build |
| too many tries - wait a moment | the relay's join and create limits |
| the online server is full - try again soon | the relay holds its maximum of rooms |
| this version of spindle can't use that server - update it | a newer relay protocol |
| lost the host | nothing from the host for 15 s |
| your connection dropped - you left the match | this device was silent for 10 s and the host dropped it |
| out of sync - this match doesn't count | the devices' states differed (a bug; the match ends there) |

## Pieces

| Piece | Where | What it does |
|---|---|---|
| `spindle_net` (SDL-free library) | `src/net/` | the wire format (`Protocol`), the `Transport` interface with `UdpTransport` (real sockets, DNS on a worker thread) and `SimNetwork` / `MemoryTransport` (an in-memory network with seeded latency, jitter, loss, reordering and duplicates), the `ReliableChannel`, the lobby messages (`Lobby`), the `RollbackSession` and `OnlineClient` (one device's room, lobby and match) |
| `spindle_relay_core` | `server/relay/` | `RelayRooms`, the relay's whole logic without sockets, and `InProcessRelay`, the same logic on a `SimNetwork` (tests and the self-test) |
| `spindle_relay` | `server/relay/main.cpp` | the relay server: `RelayRooms` on a UDP socket |
| `spindle_net_e2e` | `server/relay/NetE2e.cpp` | plays a match between 2-4 players (and up to 2 watchers, 4 devices in all) in one process through a running relay on real sockets and checks every device's state hash, the watchers' included, against an offline replay |
| `net_protocol_fuzz` | `fuzz/net_protocol_fuzz.cpp` | libFuzzer harness for every decoder and the relay's room logic |
| `spindle_online` (SDL-free library) | `src/arcade/OnlinePlay.*`, `src/arcade/OnlineLinks.*` | the game's side: the online pages and their rows, code and name entry, the lobby, running the linked match into `ArcadeMachine`, emotes, results and messages; `UdpLink` to a real relay, `WsLink` to a WebSocket relay and `LoopbackLink` (an `InProcessRelay` and a scripted second device on a `SimNetwork`) |
| WebSocket pieces (in `spindle_net`) | `src/net/WebSocket.*`, `src/net/RelayAddress.*` | pure and tested without a network: `ws://` / `wss://` addresses, SHA-1 and base64 for the upgrade, the upgrade request and the check of its reply, client frames and a frame reader that refuses anything a server may not send; `relayTarget` picks UDP or WebSocket from the setting |
| `spindle_wss` | `src/net/WebSocketTransport.*` | `WebSocketTransport`: a `Transport` whose worker thread owns one TCP connection at a time, with TLS by Mbed TLS 3.6 for `wss://` (certificates checked against the Mozilla roots built in from `data/certs/cacert.pem`) |
| Cloudflare relay | `server/cloudflare/` | the relay as a Worker plus one Durable Object per room, in TypeScript: `protocol.ts` (the packets), `room.ts` (`RelayRooms`' rules, no Cloudflare in it), `limits.ts`, `index.ts` (routing and the Durable Object); tests run with `node --test` |

## How a session runs

1. **Room.** The host sends CREATE to the relay and gets back the code, a random 64-bit token and its
   slot. A guest sends JOIN with the code. After that every packet a device sends carries its token;
   the relay forwards DATA to the slots named in a recipient mask and answers PING with the room's
   occupancy. Lost requests are retried every 0.5 s for 5 s; a repeated request gets the same answer.
2. **Lobby.** Guests talk to the host only, over a reliable channel inside DATA (fragments of at most
   400 bytes, cumulative acks, resend every 200 ms, 32 fragments in flight). A guest says HELLO with
   its build id and name; the host refuses a different build (`BuildMismatch`), a full room or a
   running match. The host keeps the roster (four seats: empty, human or CPU, with name, ready flag
   and mode vote) and sends it to everyone whenever it changes. Names are up to 8 characters A-Z and
   0-9. Players can send four emotes.
3. **Start.** The host builds the match setup (mode, tries, seed, line-up) and sends it as replay text
   (`arcade::Replay`'s format without presses), plus the level pack text when it is not the built-in
   levels. The host itself plays from the text parsed back, so nothing outside the text can differ.
4. **Match.** Each device sends its stations' presses 60 times a second (20 through a WebSocket
   relay, whose free plan counts messages) to every other device (one DATA, many recipients), starting from the oldest tick any receiver still lacks, at most 256 ticks
   per station and 480 bytes per packet. The host's CPU seats are its own stations: it runs their
   bots and sends their presses like a player's.
5. **Watchers.** A watcher joins with the relay's ordinary JOIN and then says WATCH (the HELLO message
   under another type: build id and name) instead of HELLO. The host refuses another build or a full
   room as for a player, else answers WELCOME with no seat (station 255) and sets the watcher's bit in
   the roster, whose RosterSync carries a trailing byte of watcher bits. A watcher that arrives during
   a match gets its START. Only the host sends inputs to watchers (every station's, from tick 0 as
   they ask), and a watcher sends inputs packets with no presses back to the host for its acks and
   ping; players never send to it and never count it in time sync or drops. The host tells a
   watcher about a drop once the watcher has every input up to the drop. The relay, its protocol and
   the Cloudflare Worker are unchanged: a watcher is an ordinary device to them.
6. **End.** A match is over on a device when it is over in the simulation and every station's input
   up to the end is in; a device keeps sending for 5 s after that so the others get the end too. The
   host can then take everyone back to the lobby.

### Rollback

- Up to 72 ticks (300 ms) of prediction. Past that the match waits for the late device (`Stalled`).
- A snapshot of the match every tick in a ring of 160, so a correction can always be replayed.
- Presentation events (sounds, effects) found during a replay are shown once, keyed by tick, type,
  station and order; one found more than 24 ticks (100 ms) late is skipped. Confirmed events (the
  ones below the agreed tick) are reported separately for anything that must never be retracted.
- Time sync: each device estimates how far ahead of the others it runs from their reported ticks
  and round-trip times; one more than 3 ticks ahead skips one tick in 60.
- Desync check: every 240 ticks each device hashes the confirmed state (`gameplay::stateHash`).
  Guests compare with the host's hash at the same tick and the same number of drops; a mismatch
  ends the match on that guest (`Desynced`).

### Drops

The host drops a device that has sent nothing for 10 s during a match, or at once when it leaves. The
drop names the last tick of the dropped stations' known input and carries the presses up to there,
so everyone forfeits those stations at the same tick. A guest that hears nothing from the host for
15 s leaves (`HostSilent`). When the host leaves, the relay closes the room (`HostLeft`).

## Wire format

All integers are little-endian. Every packet starts with `'S' 'N' version type` (version 1).

| Relay packet | Direction | Contents |
|---|---|---|
| CREATE | game to relay | nonce; padded to 32 bytes |
| CREATED | relay to game | nonce, code, token, slot, occupancy, host slot |
| JOIN | game to relay | nonce, code; padded to 32 bytes |
| JOINED | relay to game | nonce, code, token, slot, occupancy, host slot |
| ERROR | relay to game | nonce, reason: no such room, room full, rate limited, server full, bad version, bad token |
| DATA | game to relay | token, recipient mask, payload (at most 480 bytes) |
| RELAYED | relay to game | sender slot, payload |
| PING / PONG | both | token, stamp / stamp, occupancy, host slot |
| LEAVE | game to relay | token |
| ROOM UPDATE | relay to game | occupancy, host slot, closed (host left, expired, shutdown) |

Peer packets (the DATA payload) are RELIABLE (a lobby message fragment), ACK, INPUTS (match epoch,
tick, clock stamp, per-slot echoes for round-trip times, per-station acknowledgements, an optional
state hash with its tick and drop count, and per-station runs of presses), PING and PONG. Lobby
messages are capped at 64 KB; the setup text at 8 KB and a level pack at 48 KB.

Over a WebSocket relay every relay packet above is one binary WebSocket message, byte for byte the
same.

Room codes are 6 letters from `BCDFGHJKLMNPQRSTVWXZ` (no vowels, so no words, and nothing that looks
like a digit): 64 million codes. Typing is forgiving: lower case, spaces and dashes are accepted.

## Hosting a relay

No PC to leave on? "A Cloudflare relay" (below) runs the relay on Cloudflare's free plan instead, with
no card. The rest of this section is `spindle_relay`, the UDP relay you run yourself.

The relay is one small process with no disk state. Rooms live in its memory, so **run exactly one
instance** behind an address: two instances behind one name would split rooms between them.

```
spindle_relay [--port 47100] [--bind ADDRESS] [--max-rooms 4096] [--stats-seconds 60]
```

- `--bind` defaults to `::` (IPv6 and IPv4); if the host has no IPv6 it falls back to IPv4 alone.
  `SPINDLE_RELAY_BIND` in the environment sets the default.
- It stops on SIGINT or SIGTERM (Windows: Ctrl+C, Ctrl+Break, closing its window, signing out or
  shutting down) and tells every room the relay is going away.
- It builds and runs on Linux and Windows. Each release has `spindle-relay-windows-x64.zip`, the
  Windows relay ready to run (below).
- Bandwidth: in a match each device sends about 60 packets a second, each forwarded to up to three
  others. The e2e check's 4-player match moved 1.2 MB in 22 s, about 55 KB a second for the room;
  rooms in the lobby send almost nothing.

### Port and firewall

Open **UDP 47100** inbound (or the `--port` you chose). Nothing else: the relay makes no outbound
connections and has no TCP port.

### Hosting on a Windows PC

No server and no card: the relay runs on a PC you already have, and online play works while that PC
is on and awake. It uses a few MB of memory and very little CPU; your upload speed is the limit, at
about 0.44 Mbit/s (55 KB a second) per 4-player match, so a 10 Mbit/s upload carries about 20 matches
at once.

1. Download `spindle-relay-windows-x64.zip` from the newest release and unzip it anywhere: one
   `spindle_relay.exe` (no installer, no DLLs), two start files, a readme and this guide. The first
   time, Windows may say "Windows protected your PC" because the program is not signed: *More info*,
   then *Run anyway*.
2. Choose how players reach it:
   - **A playit.gg tunnel** (the easiest): no router settings, it works behind CGNAT, and players never
     see your home address. Make a free account on playit.gg, install their Windows app and link it
     to your account. Add a **UDP** tunnel to local address `127.0.0.1`, port `47100`. The tunnel's
     public address (a host name and a port) is the relay's address. Then start
     `start-relay-playit.bat`: it listens on `127.0.0.1` only, so nothing but the playit app can reach
     it. playit.gg's pages and free plan change, so follow their current steps and check that UDP
     tunnels are in the free plan.
   - **Port forwarding**: forward UDP 47100 on your router to this PC and start
     `start-relay-network.bat`. Windows asks once about its firewall: allow private networks, and make
   sure your home network is set to *Private* (Settings, Network & internet, its properties). The
     relay's address is your public IP address, or a free dynamic DNS name (such as DuckDNS) that
     follows it when it changes. This does not work behind **CGNAT**, where your provider shares one
     public address between many homes: if the WAN address on your router's status page differs from
     what a "what is my IP" site shows, or starts with `100.64.` to `100.127.`, use a tunnel.
   - **Friends at your place**: start `start-relay-network.bat`, and each player sets
     `[Online] server = 192.168.1.20` (this PC's IPv4 address from `ipconfig`) in `settings.ini`.
3. Leave the window open. Ctrl+C or closing it stops the relay, after it tells every room. Turn sleep
   off while you host (Settings, System, Power), or the relay sleeps with the PC.
4. Point the game at it ("Pointing the game at it", below).

Behind a tunnel, every player arrives from the tunnel app on `127.0.0.1`, each on its own local
port, so the relay counts its per-address limits per port for loopback sources ("Limits and abuse
rules").

### Docker

From the repository root:

```
docker build -f server/relay/Dockerfile -t spindle-relay .
docker run -d --restart unless-stopped -p 47100:47100/udp spindle-relay
```

The image is two-stage Debian trixie (slim) and runs the relay as a non-root user.

### Fly.io

`server/relay/fly.example.toml` is an example: copy it to the repository root as `fly.toml`, change
the app name and region, then `fly launch --no-deploy --copy-config`, `fly ips allocate-v4` (UDP needs
a dedicated IPv4 address), `fly deploy` and `fly scale count 1`. It binds to `fly-global-services`,
the only address Fly delivers UDP to. Check its keys against Fly's current documentation first.

### A Linux server with systemd

Build `spindle_relay` (`cmake -S . -B build -DSPINDLE_BUILD_GAME=OFF -DSPINDLE_BUILD_TESTS=OFF` then
`cmake --build build --target spindle_relay`), copy it to `/usr/local/bin/`, install
`server/relay/spindle-relay.service` in `/etc/systemd/system/` and
`systemctl enable --now spindle-relay`. The unit runs it with a dynamic user, no capabilities and a
read-only system.

### A Cloudflare relay

`server/cloudflare` is the relay as a Cloudflare Worker: the same packets, rules and limits, reached
over a secure WebSocket. It runs on Cloudflare's **Workers Free** plan (no card), on their machines,
24 hours a day, and costs nothing while nobody plays. Each room is one Durable Object (a small
single-threaded server Cloudflare starts on demand, near the player who opened the room), named by
the room's code; between messages it hibernates.

**Deploying from a Windows PC** (once, and again after relay changes):

1. Install Node.js LTS (22 or newer) from nodejs.org, and get this repository (GitHub's *Code*,
   *Download ZIP*, unzipped; or `git clone`).
2. In a terminal in that folder: `cd server\cloudflare`, then `npm ci`.
3. `npx wrangler login`: a browser page asks you to let Wrangler (Cloudflare's tool) use your
   Cloudflare account; make a free account there if you have none.
4. `npx wrangler deploy`. It prints the relay's address,
   `https://spindle-relay.<your subdomain>.workers.dev`; the game's address is the same with
   `wss://` in front: `wss://spindle-relay.<your subdomain>.workers.dev`.
5. `npm run smoke -- wss://spindle-relay.<your subdomain>.workers.dev` opens a room, joins it, sends
   DATA both ways and leaves; it prints `PASS` when the relay works.
6. Point the game at it (below).

Deploying replaces a Worker named `spindle-relay` that is already on the account. If Wrangler
refuses because that Worker has Durable Objects of its own, delete it (Workers & Pages, the Worker,
Settings, Delete) and deploy again. From GitHub instead: add the repository secrets
`CLOUDFLARE_API_TOKEN` (an API token from the *Edit Cloudflare Workers* template) and
`CLOUDFLARE_ACCOUNT_ID`, then run the **deploy relay** workflow (Actions); it tests, deploys, and
smoke-tests the `SPINDLE_RELAY_ADDRESS` variable when that is a `wss://` address.

**How much the free plan carries.** Checked against Cloudflare's pricing pages in December 2026;
they change, so look again before relying on it. The free plan gives Durable Objects 100,000
requests a day, where 20 incoming WebSocket messages count as one request and outgoing messages are
free, plus 13,000 GB-s of run time a day; both reset at 00:00 UTC. Over WebSocket each player sends
21 messages a second in a match (20 input packets and a ping), so:

| A day's budget | Four players | Two players |
|---|---|---|
| match time, shared by every room | about 6½ hours | about 13 hours |
| matches of 2 minutes | about 200 | about 400 |

The run time (about 28 hours of awake rooms a day) is not the limit. Past the daily budget Cloudflare
refuses new connections and rooms until 00:00 UTC: players see "can't reach the online server", and a
match running then ends for its players. The Workers Paid plan lifts the limits; nothing in the relay
changes.

**Differences from the UDP relay**

- A WebSocket is TCP: one lost packet holds back the ones behind it until it is resent, so on a bad
  connection (busy Wi-Fi, a weak mobile signal) a match hitches where UDP would not; rollback hides
  short delays. Inputs go out 20 times a second instead of 60, which adds up to 33 ms before the
  others see a press (also hidden by rollback).
- The room's Durable Object starts near the player who opened it, so the host's location sets
  everyone's latency.
- A dropped connection comes back by itself: the game reconnects to `/v1/rejoin/<code>` and its token
  puts it back in its seat, which the room keeps for the 10 s a silent player is allowed. A
  Cloudflare restart of the room (close codes 1001 and 1012) is reconnected the same way; a close
  with 1000 (the room closed, a refused request) is final.
- The per-address limits (5 rooms and 10 joins a minute, plus 30 reconnects) are kept by each
  Cloudflare instance the requests land on, so they slow a code guesser down rather than set a hard
  global cap. A refused room or join still gets its error (`RateLimited`), so the game says why.
  Each connection may send 600 packets a second, as on the UDP relay. There is no room cap
  (`ServerFull` only if 8 random codes in a row are taken).

**Routes** (all under the address's path): `GET /v1/create` opens a room, `/v1/room/<CODE>` joins one,
`/v1/rejoin/<CODE>` comes back to a seat; each is a WebSocket upgrade. `GET /` answers
`spindle relay`. The Worker keeps no storage: what a connection needs after the room hibernates
rides on the socket itself (`serializeAttachment`).

**Trust.** The game checks the relay's certificate against the Mozilla root certificates built into
it (`data/certs/cacert.pem`, rebuilt with `python3 tools/update_ca_bundle.py` from the certifi
package pinned by SHA-256, never from a machine's own store) and refuses the connection when it does
not verify. `spindle_net_e2e --ca-file` adds roots for tests.

### Pointing the game at it

- Players: `[Online] server = relay.example.org` (or `host:port`, or
  `wss://spindle-relay.<your subdomain>.workers.dev` for the Cloudflare relay) in `settings.ini`
  (docs/SETTINGS.md). Empty uses the relay built into the game.
- Builds: `-DSPINDLE_RELAY_ADDRESS=relay.example.org` (or a `wss://` address) bakes the default in
  (Android: `-Pspindle.relayAddress=relay.example.org`). CI reads it from the GitHub repository variable
  `SPINDLE_RELAY_ADDRESS` (Settings, Secrets and variables, Actions, Variables) for the Windows, Linux,
  Android and iOS builds, so the release files carry it once the variable is set. Unset, the builds
  ship without a relay.
  It is an address, not a secret. Without either, online play has no relay to use.

### Limits and abuse rules

| Rule | Value |
|---|---|
| rooms per relay | 4096 (`--max-rooms`); more gets `ServerFull` |
| players per room | 4 (the host and three guests) |
| room creations per address | 5 a minute |
| join attempts per address | 10 a minute |
| packets per address | 600 a second; the rest are dropped |
| addresses tracked for the limits | 65536; past that, new addresses are refused until old ones are forgotten (2 minutes) |
| a player silent for | 10 s is removed from its room |
| a room without match traffic for | 15 minutes is closed |
| payload per DATA | 480 bytes; datagrams over 512 bytes are dropped |

- **Loopback sources count per port**: from `127.x.x.x` or `::1` the limits apply per address and
  port. A tunnel app on the relay's machine (playit.gg and the like) forwards every player from
  there, each on its own local port; per address, one busy player would limit everyone. Nothing from
  the internet can arrive from a loopback address.
- **No amplification**: before a device holds a token, the relay never answers with more bytes than
  it was sent (CREATE and JOIN are padded to 32 bytes for this). Packets with a wrong token get a
  short error or nothing.
- A valid token from a new address moves the player to it (a NAT that changed its port).
- A newer protocol version gets a `BadVersion` error in a header layout every version keeps.

### Privacy

The relay keeps rooms in memory only and logs counts, nothing else: no addresses, no room codes, no
names, no payloads. A stats line looks like:

```
spindle_relay: rooms=3 players=9 packets=81234 forwarded=190221 bytes=15120334 malformed=0 limited=0 created=5 closed=2 joins=11 refused=1 timeouts=0
```

Player names and the lobby travel between the players' devices inside DATA; the relay forwards them
without reading them.

The Cloudflare relay logs nothing itself and stores nothing. Cloudflare, like any host, sees the
players' IP addresses, and its dashboard shows the Worker's request counts.

## Testing

- `spindle_tests`: the wire format (round trips, every truncation, garbage), the relay rules (codes,
  limits, amplification, tokens, rebinding, expiry), the reliable channel, the lobby messages, the
  rollback session (prediction, corrections, stalls, drops, hashes) and `OnlineClient` end to end on
  a `SimNetwork` with an `InProcessRelay`: a lobby and two matches with a CPU seat, latency up to
  100 ms a hop with 20 % loss, reordering and duplicates, a vanished player, time sync, refusals and
  an unreachable relay.
- `spindle_tests` also plays the game's side (`tests/TestOnlinePlay.cpp`): the menus, code entry, a
  wrong code, hosting with a CPU seat, the vote, a match and a rematch against a `LoopbackLink` friend
  at 80 ms with 5 % loss (both devices' hashes equal), what it counts, and a guest whose host leaves.
- The game's self-test (`spindle --selftest DIR`) opens the online menu with `O`, sets a name, tries a
  code no room has, hosts a room the loopback friend joins, adds a CPU, votes, plays the match with
  an emote and the live menu, checks both devices' final hashes, and writes `41_online_menu`,
  `42_code_entry`, `43_online_lobby` and `44_online_match` (with phone-shaped copies on desktops).
  Later it hosts again, shows the connection monitor with `N` over a running match (`67_netinfo`)
  and hides it.
- Watchers (`tests/TestOnline.cpp`, `tests/TestOnlinePlay.cpp`): three players and a watcher end on
  the same state (the watcher never rolls back), a watcher who opens a match under way catches up,
  a drop reaches a watcher, players never wait for a watcher who stops, four places in all and a
  watcher of another build refused, the watch buffer, and the game watching a friend's room to the
  same end. `tests/TestNetMonitor.cpp` checks the grades and the histories.
- Real sockets: `spindle_relay --port 47123 --bind 127.0.0.1` and then
  `spindle_net_e2e --relay 127.0.0.1:47123 --players 4`. It prints every device's final tick and hash
  and `PASS` when they all equal the offline replay of the host's confirmed presses. CI runs it on
  Linux and, with the MSVC build players download, on Windows. `--players 3 --watchers 1` adds a
  watcher, whose hash must match too (CI runs it over UDP on Linux and over `ws://` through the Worker).
- WebSocket pieces (`tests/TestWebSocket.cpp`): SHA-1 and base64 against their standard vectors, the
  RFC 6455 accept example, addresses, the upgrade request and reply checks, frames, the frame reader
  byte by byte and everything it must refuse, and `WebSocketTransport` against a small WebSocket
  server inside the test: its routes, ping answers, reconnecting after a 1012 close with the token,
  staying closed after 1000, LEAVE and a clean close, and an unreachable relay.
- The Cloudflare relay (`server/cloudflare`): `npm run typecheck` and `npm test` (the packets byte for
  byte against the C++ layout, every room rule, reconnects, hibernation, limits). End to end:
  `npx wrangler dev` there, then `spindle_net_e2e --relay ws://127.0.0.1:8787 --players 4`; for
  `wss://`, give `wrangler dev` a certificate (`--local-protocol https --https-key-path ...
  --https-cert-path ...`) and pass its authority with `--ca-file`. CI's *Cloudflare relay* job does
  both, plus `npm run smoke`.
- Fuzzing (clang): configure with `-DSPINDLE_BUILD_FUZZERS=ON -DSPINDLE_BUILD_GAME=OFF` (docs/BUILDING.md
  "Sanitizers and fuzzing"), build `net_protocol_fuzz` and run `build/fuzz/fuzz/net_protocol_fuzz` with a
  corpus folder, e.g. `-max_total_time=180 -max_len=600`.
