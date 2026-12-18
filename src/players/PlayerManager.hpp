#pragma once

#include <array>
#include <vector>

#include "gameplay/Match.hpp"

namespace spindle::players {

enum class GameMode { Singleplayer, Multiplayer, Demo };

// Remote: a human playing on another device (online). Only Human seats are this device's players.
enum class SeatKind { Empty, Human, Bot, Remote };

struct Lineup {
    GameMode mode = GameMode::Singleplayer;
    std::array<SeatKind, gameplay::kMaxStations> seats{};
    int humans = 0;
    int bots = 0;

    std::vector<gameplay::ParticipantSpec> participants() const;
};

struct BotFill {
    int singleplayerBots = 3; // 0..3
    int multiplayerBots = 0;  // 0..2
    bool fillAll = false;     // teams: bots take every free station so both teams are full
};

// Mode rule: exactly one human = singleplayer, two or more = multiplayer. Bots take the lowest free
// stations, capped so that humans + bots <= 4. Stations keep their physical positions.
Lineup buildLineup(const std::array<bool, gameplay::kMaxStations>& joinedHumans, const BotFill& fill);

// Attract demo: `cpus` bots (2..4), kept to the middle stations when fewer than four play.
Lineup demoLineup(int cpus = gameplay::kMaxStations);

const char* gameModeName(GameMode mode);

} // namespace spindle::players
