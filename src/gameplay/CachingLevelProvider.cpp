#include "gameplay/CachingLevelProvider.hpp"

#include <algorithm>
#include <utility>

namespace spindle::gameplay {

CachingLevelProvider::CachingLevelProvider(LevelProvider& inner, std::size_t capacity)
    : inner_(&inner), capacity_(std::max<std::size_t>(1, capacity)) {}

const CachingLevelProvider::Entry* CachingLevelProvider::find(int round, std::uint32_t seed, bool boss, const std::vector<PowerupKind>& powerups) {
    for (const Entry& e : entries_)
        if (e.round == round && e.seed == seed && e.boss == boss && (boss || e.powerups == powerups)) {
            ++hits_;
            return &e;
        }
    ++misses_;
    return nullptr;
}

void CachingLevelProvider::insert(Entry e) {
    while (entries_.size() >= capacity_) entries_.pop_front();
    entries_.push_back(std::move(e));
}

LevelDef CachingLevelProvider::level(int round, std::uint32_t seed, const std::vector<PowerupKind>& powerups) {
    if (const Entry* e = find(round, seed, false, powerups)) return *e->level;
    LevelDef def = inner_->level(round, seed, powerups);
    insert({round, seed, false, powerups, def});
    return def;
}

std::optional<LevelDef> CachingLevelProvider::bossLevel(int round, std::uint32_t seed) {
    static const std::vector<PowerupKind> kNone;
    if (const Entry* e = find(round, seed, true, kNone)) return e->level;
    std::optional<LevelDef> def = inner_->bossLevel(round, seed);
    insert({round, seed, true, {}, def});
    return def;
}

} // namespace spindle::gameplay
