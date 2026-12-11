// The achievement collection animation's timeline (menus/AchievementAnim).

#include "Test.hpp"
#include "arcade/ArcadeMachine.hpp"
#include "menus/AchievementAnim.hpp"

using namespace spindle;
using menus::achievementAnim;
namespace anim = menus::achievement_anim;

TEST_CASE(achievement_anim_runs_burst_flip_type_fly_land_in_order) {
    CHECK_NEAR(anim::kTotal, arcade::ArcadeMachine::kToastSeconds, 1e-9); // the toast lasts the whole animation
    CHECK_NEAR(anim::kBurstEnd, arcade::ArcadeMachine::kToastFlipAt, 1e-6); // and its sounds fall on the flip and the landing
    CHECK_NEAR(anim::kFlyEnd, arcade::ArcadeMachine::kToastLandAt, 1e-6);
    const auto start = achievementAnim(0.0f, false);
    CHECK(!start.faceUp && !start.landed);
    CHECK_NEAR(start.typed, 0.0, 1e-6);
    CHECK_NEAR(start.counterAlpha, 0.0, 1e-6);

    const auto burst = achievementAnim(0.2f, false);
    CHECK(burst.burst > 0.0f && burst.burst < 1.0f);
    CHECK(burst.pop > 1.0f); // overshooting
    CHECK(!burst.faceUp);

    const auto settled = achievementAnim(0.34f, false);
    CHECK_NEAR(settled.pop, 1.0, 1e-6);

    const auto midFlip = achievementAnim(0.6f, false);
    CHECK_NEAR(midFlip.burst, 0.0, 1e-6); // over
    CHECK(midFlip.flipScale < 0.1f);      // edge on, half way round
    const auto flipped = achievementAnim(0.86f, false);
    CHECK(flipped.faceUp);
    CHECK(flipped.flipScale > 0.99f);

    const auto typing = achievementAnim(1.2f, false);
    CHECK(typing.typed > 0.4f && typing.typed < 0.6f);
    CHECK(typing.shine < 0.0f);
    const auto shining = achievementAnim(1.75f, false);
    CHECK_NEAR(shining.typed, 1.0, 1e-6);
    CHECK(shining.shine > 0.4f && shining.shine < 0.6f);

    const auto hold = achievementAnim(1.98f, false);
    CHECK(hold.shine < 0.0f);
    CHECK_NEAR(hold.fly, 0.0, 1e-6);
    CHECK_NEAR(hold.cardAlpha, 1.0, 1e-6);
    CHECK_NEAR(hold.medalAlpha, 1.0, 1e-6);

    const auto flying = achievementAnim(2.2f, false);
    CHECK(flying.fly > 0.3f && flying.fly < 0.7f);
    CHECK(flying.cardAlpha < 1.0f && !flying.landed);

    const auto landed = achievementAnim(2.55f, false);
    CHECK(landed.landed);
    CHECK_NEAR(landed.medalAlpha, 0.0, 1e-6);
    CHECK(landed.counterBump > 0.9f);
    CHECK_NEAR(landed.cardAlpha, 0.0, 1e-6);

    const auto end = achievementAnim(anim::kTotal, false);
    CHECK_NEAR(end.counterAlpha, 0.0, 1e-6);
    CHECK_NEAR(end.counterBump, 0.0, 1e-5);
    // Out of range times clamp.
    CHECK(achievementAnim(-1.0f, false).pop == start.pop);
    CHECK(achievementAnim(99.0f, false).landed);
}

TEST_CASE(achievement_anim_reduce_flashes_has_no_burst_and_no_shine) {
    for (int i = 0; i <= 300; ++i) {
        const float t = static_cast<float>(i) * 0.01f;
        const auto f = achievementAnim(t, true);
        CHECK_NEAR(f.burst, 0.0, 1e-9);
        CHECK(f.shine < 0.0f);
        CHECK(f.pop <= 1.0f);
        const auto loud = achievementAnim(t, false);
        CHECK(f.faceUp == loud.faceUp); // the same story, told gently
        CHECK(f.landed == loud.landed);
    }
    // A gentle fade instead of a burst.
    CHECK(achievementAnim(0.05f, true).cardAlpha < achievementAnim(0.3f, true).cardAlpha);
    CHECK(achievementAnim(0.05f, true).medalAlpha < 0.2f);
}

TEST_CASE(achievement_anim_counter_ticks_up_when_the_medal_lands) {
    CHECK_EQ(menus::achievementCounterValue(5, 0, false), 4);
    CHECK_EQ(menus::achievementCounterValue(5, 0, true), 5);
    CHECK_EQ(menus::achievementCounterValue(5, 2, false), 2); // two more of this station's still to come
    CHECK_EQ(menus::achievementCounterValue(5, 2, true), 3);
    CHECK_EQ(menus::achievementCounterValue(0, 3, false), 0);
}
