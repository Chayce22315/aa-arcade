#pragma once

#include <array>
#include <string_view>

namespace spindle::audio {

enum class SoundId {
    NeedleHit,
    Fail,
    Clear,
    Coin,
    Join,
    MenuMove,
    MenuSelect,
    Winner,
    RoundStart,
    Powerup,
    Shield,
    Ignite,
    Burn,
    TallyTick1, // digits landing on the round end screen, rising
    TallyTick2,
    TallyTick3,
    TallyTick4,
    TallyDone,
    Crown,
    LetterShot,
    InitialsDone,
    VoteTick,
    VoteCast,
    WheelTick,
    WheelStop,
    ModeIntro,
    // 1.2
    Needle1, // a needle sticking, climbing with the combo (Needle6 while on fire)
    Needle2,
    Needle3,
    Needle4,
    Needle5,
    Needle6,
    CloseCall,
    Shatter,
    FireWhoosh,
    GhostWoo,
    RingShield, // one per ring kind, in PowerupKind order
    RingSkip,
    RingSlim,
    RingMend,
    RingHeat,
    RingPurge,
    RingSwift,
    RingGold,
    RingGhost,
    Count3,
    Count2,
    Count1,
    CountGo,
    Achievement,
    Drumroll,
    WinnerSting,
    RankUp,
    RankDown,
    Spindle,
    SpindleEnd,
    Count
};
enum class SoundCategory { Sfx, Ui };

struct SoundInfo {
    SoundId id;
    std::string_view file; // embedded path
    SoundCategory category;
    std::string_view label;
};

inline constexpr std::array<SoundInfo, static_cast<std::size_t>(SoundId::Count)> kSounds{{
    {SoundId::NeedleHit, "audio/needle_hit.wav", SoundCategory::Sfx, "needle hit"},
    {SoundId::Fail, "audio/fail.wav", SoundCategory::Sfx, "fail"},
    {SoundId::Clear, "audio/clear.wav", SoundCategory::Sfx, "clear"},
    {SoundId::Coin, "audio/coin.wav", SoundCategory::Ui, "coin"},
    {SoundId::Join, "audio/join.wav", SoundCategory::Ui, "join"},
    {SoundId::MenuMove, "audio/menu_move.wav", SoundCategory::Ui, "menu move"},
    {SoundId::MenuSelect, "audio/menu_select.wav", SoundCategory::Ui, "menu select"},
    {SoundId::Winner, "audio/winner.wav", SoundCategory::Sfx, "winner"},
    {SoundId::RoundStart, "audio/round_start.wav", SoundCategory::Sfx, "round start"},
    {SoundId::Powerup, "audio/powerup.wav", SoundCategory::Sfx, "powerup"},
    {SoundId::Shield, "audio/shield.wav", SoundCategory::Sfx, "shield"},
    {SoundId::Ignite, "audio/ignite.wav", SoundCategory::Sfx, "ignite"},
    {SoundId::Burn, "audio/burn.wav", SoundCategory::Sfx, "burn"},
    {SoundId::TallyTick1, "audio/tally_tick_1.wav", SoundCategory::Ui, "tally tick 1"},
    {SoundId::TallyTick2, "audio/tally_tick_2.wav", SoundCategory::Ui, "tally tick 2"},
    {SoundId::TallyTick3, "audio/tally_tick_3.wav", SoundCategory::Ui, "tally tick 3"},
    {SoundId::TallyTick4, "audio/tally_tick_4.wav", SoundCategory::Ui, "tally tick 4"},
    {SoundId::TallyDone, "audio/tally_done.wav", SoundCategory::Ui, "tally done"},
    {SoundId::Crown, "audio/crown.wav", SoundCategory::Sfx, "crown"},
    {SoundId::LetterShot, "audio/letter_shot.wav", SoundCategory::Ui, "letter shot"},
    {SoundId::InitialsDone, "audio/initials_done.wav", SoundCategory::Ui, "initials saved"},
    {SoundId::VoteTick, "audio/vote_tick.wav", SoundCategory::Ui, "vote tick"},
    {SoundId::VoteCast, "audio/vote_cast.wav", SoundCategory::Ui, "vote cast"},
    {SoundId::WheelTick, "audio/wheel_tick.wav", SoundCategory::Ui, "wheel tick"},
    {SoundId::WheelStop, "audio/wheel_stop.wav", SoundCategory::Ui, "wheel stop"},
    {SoundId::ModeIntro, "audio/mode_intro.wav", SoundCategory::Ui, "mode intro"},
    {SoundId::Needle1, "audio/needle_1.wav", SoundCategory::Sfx, "needle 1"},
    {SoundId::Needle2, "audio/needle_2.wav", SoundCategory::Sfx, "needle 2"},
    {SoundId::Needle3, "audio/needle_3.wav", SoundCategory::Sfx, "needle 3"},
    {SoundId::Needle4, "audio/needle_4.wav", SoundCategory::Sfx, "needle 4"},
    {SoundId::Needle5, "audio/needle_5.wav", SoundCategory::Sfx, "needle 5"},
    {SoundId::Needle6, "audio/needle_6.wav", SoundCategory::Sfx, "needle on fire"},
    {SoundId::CloseCall, "audio/close_call.wav", SoundCategory::Sfx, "close call"},
    {SoundId::Shatter, "audio/shatter.wav", SoundCategory::Sfx, "shatter"},
    {SoundId::FireWhoosh, "audio/fire_whoosh.wav", SoundCategory::Sfx, "fire whoosh"},
    {SoundId::GhostWoo, "audio/ghost_woo.wav", SoundCategory::Sfx, "ghost"},
    {SoundId::RingShield, "audio/ring_shield.wav", SoundCategory::Sfx, "ring: shield"},
    {SoundId::RingSkip, "audio/ring_skip.wav", SoundCategory::Sfx, "ring: skip"},
    {SoundId::RingSlim, "audio/ring_slim.wav", SoundCategory::Sfx, "ring: slim"},
    {SoundId::RingMend, "audio/ring_mend.wav", SoundCategory::Sfx, "ring: mend"},
    {SoundId::RingHeat, "audio/ring_heat.wav", SoundCategory::Sfx, "ring: heat"},
    {SoundId::RingPurge, "audio/ring_purge.wav", SoundCategory::Sfx, "ring: purge"},
    {SoundId::RingSwift, "audio/ring_swift.wav", SoundCategory::Sfx, "ring: swift"},
    {SoundId::RingGold, "audio/ring_gold.wav", SoundCategory::Sfx, "ring: gold"},
    {SoundId::RingGhost, "audio/ring_ghost.wav", SoundCategory::Sfx, "ring: ghost"},
    {SoundId::Count3, "audio/count_3.wav", SoundCategory::Sfx, "count 3"},
    {SoundId::Count2, "audio/count_2.wav", SoundCategory::Sfx, "count 2"},
    {SoundId::Count1, "audio/count_1.wav", SoundCategory::Sfx, "count 1"},
    {SoundId::CountGo, "audio/count_go.wav", SoundCategory::Sfx, "go"},
    {SoundId::Achievement, "audio/achievement.wav", SoundCategory::Ui, "achievement"},
    {SoundId::Drumroll, "audio/drumroll.wav", SoundCategory::Sfx, "sudden death"},
    {SoundId::WinnerSting, "audio/winner_sting.wav", SoundCategory::Sfx, "winner sting"},
    {SoundId::RankUp, "audio/rank_up.wav", SoundCategory::Sfx, "rank up"},
    {SoundId::RankDown, "audio/rank_down.wav", SoundCategory::Sfx, "rank down"},
    {SoundId::Spindle, "audio/spindle.wav", SoundCategory::Sfx, "SPINDLE"},
    {SoundId::SpindleEnd, "audio/spindle_end.wav", SoundCategory::Sfx, "SPINDLE ends"},
}};

} // namespace spindle::audio
