# Online play

Up to four devices play one match together over the internet. One player hosts: the relay gives the
room a six-letter code, the host sends it to friends, and they join the host's lobby with it. Every
packet goes through a small UDP relay, so nobody needs to open a port, and the relay never sees
anything but opaque bytes and room bookkeeping.

The netcode is rollback: every device simulates the whole match itself, applies its own presses at
once, predicts the others (no press), and replays from the last agreed tick when their real input
arrives. The match is deterministic (fixed 240 Hz ticks, integer-seeded randomness, Lua bots with a
seeded PCG32), so the same presses give the same match everywhere.

## Pieces

| Piece | Where | What it does |
|---|---|---|
| `spindle_net` (SDL-free library) | `src/net/` | the wire format (`Protocol`), the `Transport` interface with `UdpTransport` (real sockets, DNS on a worker thread) and `SimNetwork` / `MemoryTransport` (an in-memory network with seeded latency, jitter, loss, reordering and duplicates), the `ReliableChannel`, the lobby messages (`Lobby`), the `RollbackSession` and `OnlineClient` (one device's room, lobby and match) |
| `spindle_relay_core` | `server/relay/` | `RelayRooms`, the relay's whole logic without sockets, and `InProcessRelay`, the same logic on a `SimNetwork` (tests and the self-test) |
| `spindle_relay` | `server/relay/main.cpp` | the relay server: `RelayRooms` on a UDP socket |
| `spindle_net_e2e` | `server/relay/NetE2e.cpp` | plays a match between 2-4 players in one process through a running relay on real sockets and checks every device's state hash against an offline replay |
| `net_protocol_fuzz` | `fuzz/net_protocol_fuzz.cpp` | libFuzzer harness for every decoder and the relay's room logic |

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
4. **Match.** Each device sends its stations' presses 60 times a second to every other device (one
   DATA, many recipients), starting from the oldest tick any receiver still lacks, at most 256 ticks
   per station and 480 bytes per packet. The host's CPU seats are its own stations: it runs their
   bots and sends their presses like a player's.
5. **End.** A match is over on a device when it is over in the simulation and every station's input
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

Room codes are 6 letters from `BCDFGHJKLMNPQRSTVWXZ` (no vowels, so no words, and nothing that looks
like a digit): 64 million codes. Typing is forgiving: lower case, spaces and dashes are accepted.

## Hosting a relay

The relay is one small process with no disk state. Rooms live in its memory, so **run exactly one
instance** behind an address: two instances behind one name would split rooms between them.

```
spindle_relay [--port 47100] [--bind ADDRESS] [--max-rooms 4096] [--stats-seconds 60]
```

- `--bind` defaults to `::` (IPv6 and IPv4); if the host has no IPv6 it falls back to IPv4 alone.
  `SPINDLE_RELAY_BIND` in the environment sets the default.
- It stops on SIGINT or SIGTERM and tells every room the relay is going away.
- Bandwidth: in a match each device sends about 60 packets a second, each forwarded to up to three
  others. The e2e check's 4-player match moved 1.2 MB in 22 s, about 55 KB a second for the room;
  rooms in the lobby send almost nothing.

### Port and firewall

Open **UDP 47100** inbound (or the `--port` you chose). Nothing else: the relay makes no outbound
connections and has no TCP port.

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

### Pointing the game at it

- Players: `[Online] server = relay.example.org` (or `host:port`) in `settings.ini`
  (docs/SETTINGS.md). Empty uses the relay built into the game.
- Builds: `-DSPINDLE_RELAY_ADDRESS=relay.example.org` bakes the default in (Android:
  `-Pspindle.relayAddress=relay.example.org`). CI reads it from the GitHub repository variable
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

## Testing

- `spindle_tests`: the wire format (round trips, every truncation, garbage), the relay rules (codes,
  limits, amplification, tokens, rebinding, expiry), the reliable channel, the lobby messages, the
  rollback session (prediction, corrections, stalls, drops, hashes) and `OnlineClient` end to end on
  a `SimNetwork` with an `InProcessRelay`: a lobby and two matches with a CPU seat, latency up to
  100 ms a hop with 20 % loss, reordering and duplicates, a vanished player, time sync, refusals and
  an unreachable relay.
- Real sockets: `spindle_relay --port 47123 --bind 127.0.0.1` and then
  `spindle_net_e2e --relay 127.0.0.1:47123 --players 4`. It prints every device's final tick and hash
  and `PASS` when they all equal the offline replay of the host's confirmed presses.
- Fuzzing (clang): configure with `-DSPINDLE_BUILD_FUZZERS=ON -DSPINDLE_BUILD_GAME=OFF` (docs/BUILDING.md
  "Sanitizers and fuzzing"), build `net_protocol_fuzz` and run `build/fuzz/fuzz/net_protocol_fuzz` with a
  corpus folder, e.g. `-max_total_time=180 -max_len=600`.
