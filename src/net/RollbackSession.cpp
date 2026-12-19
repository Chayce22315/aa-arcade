#include "net/RollbackSession.hpp"

#include <algorithm>

namespace spindle::net {

using gameplay::kMaxStations;

namespace {
constexpr std::size_t kOwnHashesKept = 16;
constexpr std::uint64_t kDropReachAhead = 4 * 240; // a drop this far past everything known is not believed
} // namespace

RollbackSession::RollbackSession(const SessionSetup& setup, gameplay::LevelProvider& levels)
    : setup_(setup), current_(setup.config, setup.participants, levels), ring_(kSnapshotRing) {
    for (const auto& p : setup_.participants) playing_[static_cast<std::size_t>(p.station)] = true;
    for (int s = 0; s < kMaxStations; ++s) {
        const auto i = static_cast<std::size_t>(s);
        if (!playing_[i]) setup_.local[i] = false;
        inputs_[i].reserve(4096);
    }
    // The constructor's own events (the first round's RoundReady) come before any tick.
    for (const auto& e : current_.takeEvents()) {
        presentation_.push_back({0, e});
        confirmed_.push_back({0, e});
    }
}

RollbackSession::Frame* RollbackSession::frame(std::uint64_t tick) {
    auto& f = ring_[static_cast<std::size_t>(tick % kSnapshotRing)];
    return f && f->tick == tick ? &*f : nullptr;
}

const RollbackSession::Frame* RollbackSession::frame(std::uint64_t tick) const {
    const auto& f = ring_[static_cast<std::size_t>(tick % kSnapshotRing)];
    return f && f->tick == tick ? &*f : nullptr;
}

int RollbackSession::inputAt(int station, std::uint64_t tick) const {
    const auto s = static_cast<std::size_t>(station);
    if (!playing_[s] || tick >= dropAt_[s] || tick >= known_[s]) return 0; // unknown remote input: predicted "no press"
    return inputs_[s][static_cast<std::size_t>(tick)];
}

std::uint64_t RollbackSession::effectiveKnown(int station) const {
    const auto s = static_cast<std::size_t>(station);
    if (dropAt_[s] != kNever && known_[s] >= dropAt_[s]) return kNever; // nothing more will ever come, nor is needed
    return known_[s];
}

std::uint8_t RollbackSession::forfeitsAt(std::uint64_t tick) const {
    std::uint8_t m = 0;
    for (int s = 0; s < kMaxStations; ++s)
        if (playing_[static_cast<std::size_t>(s)] && dropAt_[static_cast<std::size_t>(s)] == tick) m = static_cast<std::uint8_t>(m | (1u << s));
    return m;
}

std::uint64_t RollbackSession::confirmedTick() const {
    std::uint64_t f = tick();
    for (int s = 0; s < kMaxStations; ++s)
        if (playing_[static_cast<std::size_t>(s)]) f = std::min(f, effectiveKnown(s));
    return f;
}

std::uint64_t RollbackSession::inputFrontier() const {
    std::uint64_t f = kNever;
    for (int s = 0; s < kMaxStations; ++s)
        if (playing_[static_cast<std::size_t>(s)]) f = std::min(f, effectiveKnown(s));
    return f;
}

bool RollbackSession::canAdvance() const {
    return !desynced_ && !current_.over() && tick() < kMaxSessionTicks && tick() - confirmedTick() < static_cast<std::uint64_t>(kRollbackTicks);
}

std::uint32_t RollbackSession::knownCount(int station) const {
    if (station < 0 || station >= kMaxStations) return 0;
    return known_[static_cast<std::size_t>(station)];
}

void RollbackSession::simulate() {
    const std::uint64_t k = tick();
    auto& slot = ring_[static_cast<std::size_t>(k % kSnapshotRing)];
    slot.emplace(Frame{k, current_, {}, 0, {}});
    Frame& f = *slot;
    f.forfeits = forfeitsAt(k);
    for (int s = 0; s < kMaxStations; ++s)
        if (f.forfeits & (1u << s)) current_.forfeit(s);
    std::array<int, kMaxStations> in{};
    for (int s = 0; s < kMaxStations; ++s) {
        in[static_cast<std::size_t>(s)] = inputAt(s, k);
        f.used[static_cast<std::size_t>(s)] = static_cast<std::uint8_t>(in[static_cast<std::size_t>(s)]);
    }
    current_.tick(in);
    f.events = current_.takeEvents();
}

void RollbackSession::present(std::uint64_t tick, const std::vector<gameplay::MatchEvent>& events, std::uint64_t now) {
    std::vector<std::tuple<int, int, int>> seen; // (type, station, nth) within this tick
    for (const auto& e : events) {
        int nth = 0;
        for (const auto& [t, st, n] : seen)
            if (t == static_cast<int>(e.type) && st == e.station) nth = std::max(nth, n + 1);
        seen.emplace_back(static_cast<int>(e.type), e.station, nth);
        if (!presented_.emplace(tick, static_cast<int>(e.type), e.station, nth).second) continue; // shown already
        if (tick + kLateEventTicks < now) continue;                                              // too late to show
        presentation_.push_back({tick, e});
    }
    while (!presented_.empty() && std::get<0>(*presented_.begin()) + kSnapshotRing < now) presented_.erase(presented_.begin());
}

void RollbackSession::advance(const std::array<int, kMaxStations>& localPresses) {
    reconcile();
    if (!canAdvance()) {
        ++stats_.stalls;
        return;
    }
    const std::uint64_t k = tick();
    for (int s = 0; s < kMaxStations; ++s) {
        const auto i = static_cast<std::size_t>(s);
        if (!setup_.local[i] || k < known_[i]) continue; // already recorded (and sent) when a rollback ended the match early
        inputs_[i].push_back(static_cast<std::uint8_t>(std::clamp(localPresses[i], 0, kMaxPressesPerTick)));
        known_[i] = static_cast<std::uint32_t>(k + 1);
    }
    simulate();
    present(k, frame(k)->events, k + 1);
    confirm();
}

bool RollbackSession::addInput(const StationInput& in) {
    const int s = in.station;
    if (s < 0 || s >= kMaxStations) return false;
    const auto i = static_cast<std::size_t>(s);
    if (!playing_[i] || setup_.local[i]) return true; // not ours to take (a stale or misaddressed packet)
    std::uint64_t end = static_cast<std::uint64_t>(in.start) + in.length;
    end = std::min({end, dropAt_[i], kMaxSessionTicks});
    if (in.start > known_[i] || end <= in.start) return true; // a gap (a later packet repeats it) or nothing new
    std::size_t pi = 0;
    for (std::uint64_t t = in.start; t < end; ++t) {
        while (pi < in.presses.size() && in.start + in.presses[pi].offset < t) ++pi;
        const int c = pi < in.presses.size() && in.start + in.presses[pi].offset == t ? in.presses[pi].count : 0;
        if (t < known_[i]) {
            if (inputs_[i][static_cast<std::size_t>(t)] != c) return false;
        } else {
            inputs_[i].push_back(static_cast<std::uint8_t>(c));
        }
    }
    if (end > known_[i]) {
        dirtyFrom_ = std::min<std::uint64_t>(dirtyFrom_, known_[i]);
        known_[i] = static_cast<std::uint32_t>(end);
    }
    return true;
}

bool RollbackSession::applyDrop(const DropInfo& drop) {
    const int s = drop.station;
    if (s < 0 || s >= kMaxStations) return false;
    const auto i = static_cast<std::size_t>(s);
    if (!playing_[i]) return true;
    if (dropped(s)) return dropAt_[i] == drop.endTick;
    if (setup_.local[i] || known_[i] < drop.base) return false;
    if (drop.endTick > std::max<std::uint64_t>(tick(), known_[i]) + kDropReachAhead) return false;
    const auto countAt = [&drop](std::uint64_t t) {
        const auto it = std::lower_bound(drop.presses.begin(), drop.presses.end(), t, [](const DropPress& p, std::uint64_t v) { return p.tick < v; });
        return it != drop.presses.end() && it->tick == t ? static_cast<int>(it->count) : 0;
    };
    const std::uint64_t overlapEnd = std::min<std::uint64_t>(known_[i], drop.endTick);
    for (std::uint64_t t = drop.base; t < overlapEnd; ++t)
        if (inputs_[i][static_cast<std::size_t>(t)] != countAt(t)) return false;
    std::uint64_t dirty = known_[i];
    if (known_[i] > drop.endTick) {
        inputs_[i].resize(drop.endTick); // what this device had past the end is void: the host never had it
        dirty = drop.endTick;
    } else {
        for (std::uint64_t t = known_[i]; t < drop.endTick; ++t) inputs_[i].push_back(static_cast<std::uint8_t>(countAt(t)));
    }
    known_[i] = drop.endTick;
    dropAt_[i] = drop.endTick;
    ++dropCount_;
    dropLog_.emplace_back(s, drop.endTick);
    dirty = std::min<std::uint64_t>(dirty, drop.endTick);
    dirtyFrom_ = std::min(dirtyFrom_, dirty);
    if (dirty < tick() && !frame(dirty)) {
        markDesynced(); // the change reaches back past the snapshots
        return false;
    }
    return true;
}

void RollbackSession::reconcile() {
    if (dirtyFrom_ != kNever && !desynced_) {
        const std::uint64_t target = tick();
        std::uint64_t r = kNever;
        for (std::uint64_t k = dirtyFrom_; k < target && r == kNever; ++k) {
            const Frame* f = frame(k);
            if (!f || f->forfeits != forfeitsAt(k)) {
                r = k;
                break;
            }
            for (int s = 0; s < kMaxStations; ++s)
                if (f->used[static_cast<std::size_t>(s)] != inputAt(s, k)) r = k;
        }
        if (r != kNever) {
            const Frame* f = frame(r);
            if (!f) {
                markDesynced();
            } else {
                current_ = f->state;
                ++stats_.rollbacks;
                stats_.resimulated += target - r;
                stats_.deepest = std::max(stats_.deepest, target - r);
                while (!ownHashes_.empty() && std::get<0>(ownHashes_.back()) >= r) ownHashes_.pop_back();
                const std::uint64_t firstHash = (r + kHashIntervalTicks - 1) / kHashIntervalTicks * kHashIntervalTicks;
                nextHashTick_ = std::min(nextHashTick_, firstHash);
                while (tick() < target && !current_.over()) {
                    const std::uint64_t k = tick();
                    simulate();
                    present(k, frame(k)->events, target);
                }
            }
        }
    }
    dirtyFrom_ = kNever;
    confirm();
}

void RollbackSession::confirm() {
    const std::uint64_t f = confirmedTick();
    for (; confirmedEmitted_ < f; ++confirmedEmitted_)
        if (const Frame* fr = frame(confirmedEmitted_))
            for (const auto& e : fr->events) confirmed_.push_back({confirmedEmitted_, e});
    while (setup_.hasher && nextHashTick_ <= f) {
        const Frame* fr = nextHashTick_ == tick() ? nullptr : frame(nextHashTick_);
        const gameplay::Match* state = nextHashTick_ == tick() ? &current_ : (fr ? &fr->state : nullptr);
        if (state) {
            ownHashes_.emplace_back(static_cast<std::uint32_t>(nextHashTick_), setup_.hasher(*state), dropCount_);
            if (ownHashes_.size() > kOwnHashesKept) ownHashes_.pop_front();
        }
        nextHashTick_ += kHashIntervalTicks;
    }
    compareHash();
}

void RollbackSession::compareHash() {
    if (!hostHash_ || desynced_) return;
    const auto [t, h, d] = *hostHash_;
    if (d != dropCount_) return; // not comparable until this device has caught up with the host's drops
    for (const auto& [ot, oh, od] : ownHashes_) {
        if (ot != t) continue;
        if (od == d && oh != h) {
            desynced_ = true;
            desyncTick_ = t;
        }
        hostHash_.reset();
        return;
    }
    if (!ownHashes_.empty() && t < std::get<0>(ownHashes_.front())) hostHash_.reset(); // too old to check
}

void RollbackSession::checkHash(std::uint32_t tick, std::uint64_t hash, int drops) {
    hostHash_ = std::make_tuple(tick, hash, drops);
    compareHash();
}

void RollbackSession::markDesynced() {
    if (desynced_) return;
    desynced_ = true;
    desyncTick_ = confirmedTick();
}

std::optional<std::pair<std::uint32_t, std::uint64_t>> RollbackSession::latestHash() const {
    if (ownHashes_.empty()) return std::nullopt;
    return std::make_pair(std::get<0>(ownHashes_.back()), std::get<1>(ownHashes_.back()));
}

std::vector<int> RollbackSession::waitingOn() const {
    std::vector<int> out;
    const std::uint64_t f = confirmedTick();
    if (f >= tick()) return out;
    for (int s = 0; s < kMaxStations; ++s)
        if (playing_[static_cast<std::size_t>(s)] && !setup_.local[static_cast<std::size_t>(s)] && effectiveKnown(s) == f) out.push_back(s);
    return out;
}

StationInput RollbackSession::inputFor(int station, std::uint32_t from, std::size_t maxBytes) const {
    StationInput in;
    in.station = static_cast<std::uint8_t>(std::clamp(station, 0, kMaxStations - 1));
    in.start = from;
    const auto i = static_cast<std::size_t>(in.station);
    if (from >= known_[i] || maxBytes < encodedSize(in)) return in;
    std::uint32_t end = std::min<std::uint32_t>(known_[i], from + kMaxInputSpan);
    std::size_t bytes = encodedSize(in);
    for (std::uint32_t t = from; t < end; ++t) {
        const std::uint8_t c = inputs_[i][t];
        if (c == 0) continue;
        if (bytes + 3 > maxBytes || in.presses.size() >= 255) {
            end = t;
            break;
        }
        in.presses.push_back({static_cast<std::uint16_t>(t - from), c});
        bytes += 3;
    }
    in.length = static_cast<std::uint16_t>(end - from);
    return in;
}

std::vector<DropPress> RollbackSession::pressesBetween(int station, std::uint32_t from, std::uint32_t to) const {
    std::vector<DropPress> out;
    if (station < 0 || station >= kMaxStations) return out;
    const auto i = static_cast<std::size_t>(station);
    to = std::min(to, known_[i]);
    for (std::uint32_t t = from; t < to; ++t)
        if (inputs_[i][t]) out.push_back({t, inputs_[i][t]});
    return out;
}

std::vector<TimedEvent> RollbackSession::takePresentationEvents() {
    std::vector<TimedEvent> out;
    out.swap(presentation_);
    return out;
}

std::vector<TimedEvent> RollbackSession::takeConfirmedEvents() {
    std::vector<TimedEvent> out;
    out.swap(confirmed_);
    return out;
}

std::vector<arcade::ReplayPress> RollbackSession::confirmedPresses() const {
    std::vector<arcade::ReplayPress> out;
    const std::uint64_t f = confirmedTick();
    for (std::uint64_t t = 0; t < f; ++t)
        for (int s = 0; s < kMaxStations; ++s)
            if (const int c = inputAt(s, t)) out.push_back({t, s, c});
    return out;
}

} // namespace spindle::net
