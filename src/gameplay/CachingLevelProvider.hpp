#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <vector>

#include "gameplay/LevelDef.hpp"

// Remembers the levels another provider hands out, so asking again for the same round never runs the
// level script again. Online rollback re-simulates rounds that were already prepared (often several
// times a second); the script is deterministic, so a cached level is exactly what it would return.
// Bounded: the oldest entries go first.
namespace spindle::gameplay {

class CachingLevelProvider final : public LevelProvider {
public:
    static constexpr std::size_t kDefaultCapacity = 64;

    explicit CachingLevelProvider(LevelProvider& inner, std::size_t capacity = kDefaultCapacity);

    LevelDef level(int round, std::uint32_t seed, const std::vector<PowerupKind>& powerups) override;
    std::optional<LevelDef> bossLevel(int round, std::uint32_t seed) override;
    bool bossLevelAt(int round) const override { return inner_->bossLevelAt(round); }

    std::size_t size() const { return entries_.size(); }
    std::size_t hits() const { return hits_; }
    std::size_t misses() const { return misses_; }
    void clear() { entries_.clear(); }

private:
    // The key is (round, seed, boss) plus the ring kinds asked for: a sudden-death or boss round asks
    // for none, so the same round number can come back with different rings.
    struct Entry {
        int round = 0;
        std::uint32_t seed = 0;
        bool boss = false;
        std::vector<PowerupKind> powerups;
        std::optional<LevelDef> level; // a boss lookup may have no level
    };
    const Entry* find(int round, std::uint32_t seed, bool boss, const std::vector<PowerupKind>& powerups);
    void insert(Entry e);

    LevelProvider* inner_;
    std::size_t capacity_;
    std::deque<Entry> entries_;
    std::size_t hits_ = 0;
    std::size_t misses_ = 0;
};

} // namespace spindle::gameplay
