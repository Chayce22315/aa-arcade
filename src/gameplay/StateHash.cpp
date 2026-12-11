#include "gameplay/StateHash.hpp"

#include <bit>

namespace spindle::gameplay {

void StateHasher::add(std::uint64_t v) {
    for (int i = 0; i < 8; ++i) {
        h_ ^= (v >> (8 * i)) & 0xffu;
        h_ *= 0x100000001b3ull;
    }
}

void StateHasher::add(double v) { add(std::bit_cast<std::uint64_t>(v)); }

namespace {

void addField(StateHasher& h, const Playfield& f) {
    h.add(static_cast<int>(f.status()));
    h.add(static_cast<int>(f.failReason()));
    h.add(static_cast<std::uint64_t>(f.failTick()));
    h.add(static_cast<std::uint64_t>(f.clearTick()));
    h.add(f.needlesLeft());
    h.add(f.placed());
    h.add(f.launchCount());
    h.add(static_cast<std::uint64_t>(f.attached().size()));
    for (const AttachedNeedle& n : f.attached()) {
        h.add(n.angle);
        h.add(n.preplaced);
        h.add(n.junk);
    }
    h.add(static_cast<std::uint64_t>(f.flying().size()));
    for (const FlyingNeedle& n : f.flying()) {
        h.add(n.distance);
        h.add(n.number);
        h.add(n.fire);
        h.add(n.ghost);
    }
    h.add(static_cast<std::uint64_t>(f.pickups().size()));
    for (const PickupState& p : f.pickups()) {
        h.add(p.pickup.angle);
        h.add(static_cast<int>(p.pickup.kind));
        h.add(p.claimed);
        if (p.pickup.kind == PowerupKind::Present) h.add(static_cast<int>(p.contents)); // Christmas matches only
    }
    h.add(f.ballRadius());
    h.add(f.minSeparation());
    h.add(f.needleSpeed());
    h.add(f.shieldArmed());
    h.add(f.ghostArmed());
    h.add(f.magnetArmed());
    h.add(f.twinArmed());
    h.add(f.slim());
    h.add(f.swift());
    h.add(f.untouchable());
    h.add(f.combo());
    h.add(static_cast<std::uint64_t>(f.fireUntilTick()));
    h.add(static_cast<std::uint64_t>(f.goldUntilTick()));
}

void addParticipant(StateHasher& h, const Participant& p) {
    h.add(p.station);
    h.add(static_cast<int>(p.kind));
    h.add(p.tries);
    h.add(p.eliminated);
    h.add(p.eliminatedRound);
    h.add(static_cast<std::uint64_t>(p.eliminatedTick));
    h.add(p.roundsCleared);
    h.add(p.totalPlaced);
    h.add(p.inRound);
    h.add(static_cast<std::int64_t>(p.score));
    h.add(static_cast<std::int64_t>(p.roundPoints));
    h.add(p.closeCalls);
    h.add(p.crownsWon);
    h.add(p.raceWins);
    h.add(p.crownPoints);
    h.add(static_cast<int>(p.style.rank()));
    h.add(p.style.gauge());
    h.add(static_cast<std::uint64_t>(p.style.spindleTicksLeft()));
}

} // namespace

std::uint64_t stateHash(const Match& match) {
    StateHasher h;
    h.add(static_cast<std::uint64_t>(match.tickCount()));
    h.add(static_cast<int>(match.phase()));
    h.add(match.round());
    h.add(match.suddenDeath());
    h.add(match.bossRound());
    h.add(match.winnerStation());
    h.add(match.crownHolder());
    h.add(static_cast<int>(match.mutator()));
    const RotorState& r = match.rotor().state();
    h.add(r.angle);
    h.add(r.speed);
    h.add(r.accel);
    int forfeits = 0; // a bit per station that left the match
    for (int s = 0; s < kMaxStations; ++s) {
        const auto& p = match.participant(s);
        h.add(p.has_value());
        if (!p) continue;
        addParticipant(h, *p);
        addField(h, match.field(s));
        if (p->forfeited) forfeits |= 1 << s;
    }
    // Forfeits (online) enter the hash only once someone has left, so a match nobody left keeps the
    // fingerprints the determinism gate recorded.
    if (forfeits != 0) {
        h.add(forfeits);
        h.add(match.forfeitEnding());
        h.add(match.forfeitWinner());
    }
    return h.value();
}

} // namespace spindle::gameplay
