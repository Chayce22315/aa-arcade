#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include "gameplay/LevelDef.hpp"
#include "gameplay/Powerups.hpp"
#include "gameplay/Scoring.hpp"

namespace spindle::gameplay {

enum class FieldStatus { Idle, Playing, Cleared, Failed };
// Clock: the blitz match clock ran out mid-round (not a failure: no try, no penalty, no clear bonus).
enum class FailReason { None, Collision, Timeout, Clock };

struct FieldConfig {
    double needleLength = 0.0;
    double ballRadius = 0.0;
    double launchDistance = 0.0;
    double needleSpeed = 0.0;      // field units per second
    double minSeparation = 0.0;    // radians
    int minFireIntervalTicks = 1;  // so balls in flight can never overlap each other

    // Fire meter (docs/RULES.md). Off unless the match turns it on.
    bool fireEnabled = false;
    int fireCombo = 8;          // combo points that set the station on fire
    int fireTicks = 360;        // how long the station burns (1.5 s)
    int chainWindowTicks = 240; // a placement this soon after the previous one keeps the chain (1 s)
};

// Builds the field configuration from the fixed geometry and the operator speed scale.
FieldConfig makeFieldConfig(double needleSpeedScale);

// A needle landing closer than this multiple of the minimum gap to its nearest neighbour is a close
// call and counts double on the fire meter.
inline constexpr double kCloseCallFactor = 1.4;

struct AttachedNeedle {
    double angle = 0.0; // relative to the rotor
    bool preplaced = false;
    bool junk = false;       // sabotage: sent by a rival
    std::uint64_t tick = 0;  // when it stuck (0 for pre-placed needles); blind rounds hide it after a moment
};

struct FlyingNeedle {
    double distance = 0.0; // below the circle centre
    int number = 0;        // the countdown number it carried in the queue
    bool fire = false;     // launched while the station was on fire: burns through other needles
    bool ghost = false;    // launched with a ghost ring armed: touches nothing, sticks wherever it lands
};

struct PickupState {
    Pickup pickup;
    bool claimed = false;
    PowerupKind contents = PowerupKind::Shield; // a present: the ring it opens into (the match fills it in)
};

// A needle burnt away (by a fire needle or a purge), kept briefly for the burst effect.
struct BurnMark {
    double angle = 0.0; // relative to the rotor
    std::uint64_t tick = 0;
};

// The latest close call: the needle that just stuck and the neighbour it nearly touched (for the arc
// drawn between them).
struct CloseCallMark {
    std::uint64_t tick = 0; // 0 = none this round
    double angle = 0.0;     // the new needle, relative to the rotor
    double neighbour = 0.0; // the needle it landed next to
};

// Timed powers frozen at the end of a station's round and resumed when its next round starts (the
// round-end safe, docs/RULES.md). Whole-round powers (slim, swift) do not carry, and fire carries over
// only once: fire still burning from the round before ends with this round.
struct PowerCarry {
    std::uint32_t goldTicks = 0;  // gold left
    std::uint32_t fireTicks = 0;  // on fire left
    std::uint32_t chainTicks = 0; // combo chain window left
    bool shield = false;          // armed, not yet used
    bool ghost = false;           // armed, not yet fired
    bool magnet = false;          // armed, no needle landed yet
    bool twin = false;            // armed, no needle landed yet
    bool operator==(const PowerCarry&) const = default;
};

// One station's circle: its own needle placements, needles in flight, collision checks, powerups and
// fire meter. It never owns rotation; each tick it is handed the shared rotor's motion.
class Playfield {
public:
    void reset();
    void begin(const LevelDef& level, const FieldConfig& config);

    // Launches the next queued needle if the field is playing, a needle is left and the fire interval
    // has elapsed since the previous launch. Returns whether a needle was launched.
    bool fire(std::uint64_t tick);

    // Advances needles by one tick. angleBefore is the rotor angle at the start of the tick and
    // angleDelta the (signed, unwrapped) rotation during it.
    void step(std::uint64_t tick, double dt, double angleBefore, double angleDelta);

    void failTimeout(std::uint64_t tick);
    // Blitz: the match clock ran out while this station was still playing.
    void stopForClock(std::uint64_t tick);

    FieldStatus status() const { return status_; }
    FailReason failReason() const { return failReason_; }
    std::uint64_t failTick() const { return failTick_; }
    std::uint64_t clearTick() const { return clearTick_; }
    int placed() const { return placed_; }          // needles this player placed this round
    int needlesLeft() const { return queue_; }      // not yet launched
    int inFlight() const { return static_cast<int>(flying_.size()); }
    int launchCount() const { return launchCount_; }
    bool canFireAt(std::uint64_t tick) const;
    // Whether a normal needle landing at rel (radians, relative to the rotor) would touch a needle already
    // stuck: the same check a landing makes, including where an armed magnet slides it and the spot
    // opposite for an armed twin. Ignores ghost, fire, shields and the SPINDLE bounce (the practice aim guide).
    bool wouldCollide(double rel) const;
    const std::vector<AttachedNeedle>& attached() const { return attached_; }
    const std::vector<double>& attachedAngles() const { return angles_; }
    const std::vector<FlyingNeedle>& flying() const { return flying_; }
    const FieldConfig& config() const { return config_; }
    // Indices of the two balls that touched when status() == Failed by collision.
    std::optional<std::size_t> conflictAttached() const { return conflictAttached_; }
    std::optional<std::size_t> conflictFlying() const { return conflictFlying_; }

    // Powerups. Ball radius, minimum separation and needle speed are the effective values.
    const std::vector<PickupState>& pickups() const { return pickups_; }
    double claimAngle() const { return claimAngle_; }
    double ballRadius() const { return ballRadius_; }
    double minSeparation() const { return minSeparation_; }
    double needleSpeed() const { return needleSpeed_; }
    bool shieldArmed() const { return shield_; }
    bool slim() const { return slim_; }
    bool swift() const { return swift_; }
    bool ghostArmed() const { return ghost_; }             // the next needle fired will be a ghost
    bool magnetArmed() const { return magnet_; }           // the next needle to land slides to its gap's middle
    bool twinArmed() const { return twin_; }               // the next needle to land sticks a twin opposite
    // Self-test: puts a ring on this circle (shot 31 shows the new rings).
    void addPickupForTest(const Pickup& p, PowerupKind contents = PowerupKind::Shield) { pickups_.push_back({p, false, contents}); }
    // Christmas: what this round's presents open into, in ring order (the match draws it once for every
    // station). Rings that are not presents are skipped; extra entries are ignored.
    void fillPresents(const std::vector<PowerupKind>& contents);
    // SPINDLE buff: touches bounce back like an unbreakable shield (the needle returns to the queue).
    void setUntouchable(bool on) { untouchable_ = on; }
    bool untouchable() const { return untouchable_; }
    // Round-end safe: what is left of the timed powers when this round stopped for the station, and
    // putting it back on the next round's first tick of play.
    PowerCarry takeCarry() const;
    void restoreCarry(const PowerCarry& carry, std::uint64_t tick);
    bool gold(std::uint64_t tick) const { return goldUntil_ > tick; }
    std::uint64_t goldUntilTick() const { return goldUntil_; }
    std::optional<PowerupKind> lastClaim() const { return lastClaim_; } // a present: what it opened into
    std::uint64_t lastClaimTick() const { return lastClaimTick_; }
    bool lastClaimWasPresent() const { return lastClaimPresent_; }
    std::uint64_t shieldBreakTick() const { return shieldBreakTick_; }
    int claimedThisRound() const { return claimed_; }

    // Fire meter.
    int combo() const { return combo_; }
    double comboFill() const;                      // 0..1 of the way to catching fire
    bool onFire(std::uint64_t tick) const { return fireUntil_ > tick; }
    std::uint64_t fireStartTick() const { return fireStart_; }
    std::uint64_t fireUntilTick() const { return fireUntil_; }
    // Ticks left before the chain breaks (0 when there is no chain).
    int chainTicksLeft(std::uint64_t tick) const;
    // The chain clock starts when the round starts; the match calls this then.
    void startChain(std::uint64_t tick) { lastPlaceTick_ = tick; }
    // A combo banked by clearing the previous round.
    void setCombo(int combo);
    const std::vector<BurnMark>& burns() const { return burns_; }
    const CloseCallMark& lastCloseCall() const { return lastCloseCall_; }
    // Changes whenever the set of attached needles changes (a placement or a burn).
    std::uint32_t revision() const { return revision_; }

    // Claims, shield breaks, ignitions and burns since the last call (the match turns them into events).
    // A present claims what it opened into; takePresents() lists those contents once more.
    std::vector<PowerupKind> takeClaims();
    std::vector<PowerupKind> takePresents();
    // How each needle that stuck since the last call landed (the match turns them into points).
    std::vector<scoring::Placement> takePlacements();
    int takeShieldBreaks();
    int takeBounces(); // touches the SPINDLE buff bounced back
    int takeIgnitions();
    int takeBurns();

private:
    void failCollision(std::uint64_t tick, std::size_t attachedIndex, std::size_t flyingIndex);
    // A touch by a normal needle: returns true if a shield absorbed it (needle removed and re-queued).
    bool absorb(std::uint64_t tick, std::size_t flyingIndex);
    void claimAt(double relAngle, std::uint64_t tick);
    void burn(std::size_t attachedIndex, std::uint64_t tick);
    void ignite(std::uint64_t tick);
    void scorePlacement(double angle, double nearestGap, double nearestAngle, std::uint64_t tick, bool ghost);
    // Sticks a needle at rel (scored, and it may take a ring there).
    void attachNeedle(double rel, std::uint64_t tick, bool ghost);
    // Magnet: where a needle landing at rel ends up (the middle of its gap when that is close and free).
    double magnetSlide(double rel) const;

    FieldConfig config_{};
    FieldStatus status_ = FieldStatus::Idle;
    FailReason failReason_ = FailReason::None;
    std::uint64_t failTick_ = 0;
    std::uint64_t clearTick_ = 0;
    std::vector<AttachedNeedle> attached_;
    std::vector<double> angles_; // mirror of attached_[i].angle for the collision functions
    std::vector<FlyingNeedle> flying_;
    int queue_ = 0;
    int launchCount_ = 0;
    int placed_ = 0;
    std::optional<std::uint64_t> lastFireTick_;
    std::optional<std::size_t> conflictAttached_;
    std::optional<std::size_t> conflictFlying_;

    std::vector<PickupState> pickups_;
    double claimAngle_ = 0.0;
    double ballRadius_ = 0.0;
    double minSeparation_ = 0.0;
    double needleSpeed_ = 0.0;
    bool shield_ = false;
    bool slim_ = false;
    bool swift_ = false;
    bool ghost_ = false;
    bool magnet_ = false;
    bool twin_ = false;
    bool untouchable_ = false;
    int newBounces_ = 0;
    std::uint64_t playStart_ = 0; // the tick this round's play started (restoreCarry)
    std::uint64_t goldUntil_ = 0;
    int claimed_ = 0;
    std::optional<PowerupKind> lastClaim_;
    std::uint64_t lastClaimTick_ = 0;
    bool lastClaimPresent_ = false;
    std::uint64_t shieldBreakTick_ = 0;
    std::vector<PowerupKind> newClaims_;
    std::vector<PowerupKind> newPresents_;
    int newShieldBreaks_ = 0;

    int combo_ = 0;
    std::optional<std::uint64_t> lastPlaceTick_;
    std::uint64_t fireStart_ = 0;
    std::uint64_t fireUntil_ = 0;
    std::vector<BurnMark> burns_;
    CloseCallMark lastCloseCall_;
    int newIgnitions_ = 0;
    std::vector<scoring::Placement> newPlacements_;
    int newBurns_ = 0;
    std::uint32_t revision_ = 0;
};

} // namespace spindle::gameplay
