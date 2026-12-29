// Checks DetailLevels: the table of the settings, the steps of the levels, that a level does not go back and forth, that no number of a
// setting or of a file leads outside of the levels there are, which emitters stop, and how an object goes away.
//
//   DetailLevelsTest
//
// Returns 0 when every check holds, 1 when one fails.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <source_location>
#include "engine/console/GraphicsQuality.h"
#include "engine/models/DetailLevels.h"

namespace {

using namespace DetailLevels;

constexpr float INFINITE_NUMBER = std::numeric_limits<float>::infinity();
constexpr float NOT_A_NUMBER = std::numeric_limits<float>::quiet_NaN();

const View MAIN = {};

uint32_t s_checks = 0;
uint32_t s_failed = 0;

void Expect(bool right, const char* what, std::source_location where = std::source_location::current()) {
    s_checks++;

    if (!right) {
        s_failed++;
        printf("FAILED line %u: %s\n", static_cast<unsigned>(where.line()), what);
    }
}

void CheckTable() {
    const Values& values = Defaults();
    Expect(values.doodadLodScale == 150.0f && values.lodObjectCullSize == 14.0f && values.lodObjectFadeScale == 150.0f && values.wmoLodDist == 400.0f, "the defaults are those of the highest quality");
    Expect(values.entityLodDist == 10.0f && values.entityLodOffset == 10.0f && values.lodObjectMinSize == 20.0f, "what the highest quality does not name is as at every level");
    Expect(std::ranges::all_of(Settings(), [](const Setting& setting) { return setting.standard > 0.0f || GraphicsQuality::FindSetting(setting.name); }), "every setting has a value from somewhere");
}

void CheckSteps() {
    const Values& values = Defaults();
    Expect(Factor(740.0f) == 1.0f && Factor(0.0f) == 1.0f && Factor(NOT_A_NUMBER) == 1.0f && Factor(1.0f) == 5.0f && Factor(100000.0f) == 0.5f, "the factor is 0.5 to 5, and 1 for a file without a density");
    Expect(ModelLevel(values, MAIN, Kind::Entity, 740.0f, 19.0f, 4, 0) == 0 && ModelLevel(values, MAIN, Kind::Entity, 740.0f, 21.0f, 4, 0) == 1 && ModelLevel(values, MAIN, Kind::Entity, 740.0f, 31.0f, 4, 0) == 2, "the levels of a creature");
    Expect(ModelLevel(values, MAIN, Kind::Doodad, 740.0f, 24.0f, 4, 0) == 0 && ModelLevel(values, MAIN, Kind::Doodad, 740.0f, 26.0f, 4, 0) == 1, "the furniture keeps its detail farther");
    Expect(ModelLevel(values, MAIN, Kind::Entity, 740.0f, 5000.0f, 4, 0) == 3 && ModelLevel(values, MAIN, Kind::Entity, 740.0f, 5000.0f, 1, 0) == 0, "the last level holds for all that is farther");
    Expect(GroundLevel(values, MAIN, 649.0f, 0) == 0 && GroundLevel(values, MAIN, 651.0f, 0) == 1 && GroundLevel(values, MAIN, 1535.0f, 0) == 1 && GroundLevel(values, MAIN, 1537.0f, 0) == 2 && GroundLevel(values, MAIN, 3073.0f, 0) == 3
        && GroundLevel(values, MAIN, 6145.0f, 0) == 4 && GroundLevel(values, MAIN, 1e9f, 0) == 4, "the levels of the ground");
    Expect(GroupLevel(values, MAIN, 399.0f, 3, 0) == 0 && GroupLevel(values, MAIN, 401.0f, 3, 0) == 1 && GroupLevel(values, MAIN, 801.0f, 3, 0) == 2, "the levels of a building");
    Values farther = values;
    farther.wmoLodStep = 2.0f;
    farther.entityLodDensity = 1480.0f;
    Expect(GroupLevel(farther, MAIN, 401.0f, 3, 0) == 1 && GroupLevel(farther, MAIN, 1199.0f, 3, 0) == 1 && GroupLevel(farther, MAIN, 1201.0f, 3, 0) == 2, "a longer step moves the coarser levels of a building alone");
    Expect(ModelLevel(farther, MAIN, Kind::Entity, 740.0f, 29.0f, 4, 0) == 0 && ModelLevel(farther, MAIN, Kind::Entity, 740.0f, 31.0f, 4, 0) == 1, "with twice the common density a model keeps its detail twice as far");
}

void CheckMargin() {
    const Values& values = Defaults();
    Expect(ModelLevel(values, MAIN, Kind::Entity, 740.0f, 19.0f, 4, 1) == 1 && ModelLevel(values, MAIN, Kind::Entity, 740.0f, 17.0f, 4, 1) == 0, "a finer level comes back only when it is well inside");
    Expect(GroundLevel(values, MAIN, 640.0f, 1) == 1 && GroundLevel(values, MAIN, 580.0f, 1) == 0 && GroundLevel(values, MAIN, 640.0f, 0) == 0, "the same for the ground");
    uint32_t changes = 0;
    uint32_t shown = 0;

    for (uint32_t i = 0; i < 100; i++) {
        const uint32_t level = GroupLevel(values, MAIN, i % 2 ? 398.0f : 402.0f, 3, shown);
        changes += level != shown;
        shown = level;
    }

    Expect(changes == 1, "one that moves around the edge changes once");

    for (float distance = 0.0f; distance < 200.0f; distance += 0.25f) {
        for (uint32_t before = 0; before < 4; before++) {
            const uint32_t level = ModelLevel(values, MAIN, Kind::Doodad, 300.0f, distance, 4, before);
            Expect(ModelLevel(values, MAIN, Kind::Doodad, 300.0f, distance, 4, level) == level, "a place gives a level that stays");
        }
    }
}

void CheckViews() {
    const Values& values = Defaults();
    const View mirror = { .eye = {}, .coarser = 1 };
    const View coarsest = { .eye = {}, .coarser = 100 };
    Expect(ModelLevel(values, mirror, Kind::Entity, 740.0f, 5.0f, 4, 0) == 1 && ModelLevel(values, mirror, Kind::Entity, 740.0f, 21.0f, 4, 0) == 2, "a coarser view shows one level less");
    Expect(ModelLevel(values, coarsest, Kind::Entity, 740.0f, 5.0f, 4, 0) == 3 && GroupLevel(values, coarsest, 5.0f, 3, 0) == 2 && GroupLevel(values, coarsest, 5.0f, 1, 0) == 0, "and never one that is not there");
    Expect(GroundLevel(values, mirror, 5.0f, 0) == 1 && GroundLevel(values, mirror, 700.0f, 0) == 2 && GroundLevel(values, coarsest, 5.0f, 0) == GROUND_LEVELS - 1, "the ground too");
    Expect(ModelLevel(values, mirror, Kind::Entity, 740.0f, 19.0f, 4, 2) == 2 && ModelLevel(values, mirror, Kind::Entity, 740.0f, 17.0f, 4, 2) == 1, "with the same margin");
}

void CheckOddNumbers() {
    for (const float odd : { 0.0f, 1e-30f, 1e30f, INFINITE_NUMBER, NOT_A_NUMBER }) {
        for (const Setting& setting : Settings()) {
            Values values = Defaults();
            values.*setting.place = odd;

            for (const float distance : { 0.0f, 15.0f, 1e30f, INFINITE_NUMBER, NOT_A_NUMBER }) {
                for (uint32_t shown = 0; shown < 5; shown++) {
                    Expect(ModelLevel(values, MAIN, Kind::Doodad, odd, distance, 5, shown) < 5 && GroupLevel(values, MAIN, distance, 3, std::min(shown, 2u)) < 3 && GroundLevel(values, MAIN, distance, shown) < GROUND_LEVELS, "a level there is");
                }

                const float seen = ShareSeen(values, 1.0f, distance, 900.0f);
                Expect(seen >= 0.0f && seen <= 1.0f, "a share from 0 to 1");
            }
        }
    }
}

void CheckEmitters() {
    static constexpr uint8_t LEVELS[] = { 0, 0, 1, 2 };
    Expect(MutedBoneFlag(LEVELS, 0) == 0 && MutedBoneFlag(LEVELS, 1) == 0x10000 && MutedBoneFlag(LEVELS, 2) == 0x20000 && MutedBoneFlag(LEVELS, 3) == 0x40000, "the flag of each level");
    Expect(MutedBoneFlag(LEVELS, 6) == 0x40000, "the last one holds for those past the list");
    Expect(MutedBoneFlag({}, 1) == 0x10000 && MutedBoneFlag({}, 3) == 0x40000, "by the level for a file that says nothing");
    static constexpr uint8_t DAMAGED[] = { 0, 255 };
    Expect(MutedBoneFlag(DAMAGED, 1) == 0, "none for a place no bone has");
}

void CheckSize() {
    Values values = Defaults();
    values.lodObjectMinSize = 0.0f;
    constexpr float LINES = 900.0f;
    Expect(ShareSeen(values, 0.01f, 29.0f, LINES) == 1.0f, "near ones stay whatever their size");
    Expect(ShareSeen(values, 1.0f, 40.0f, LINES) == 1.0f && ShareSeen(values, 1.0f, 65.0f, LINES) == 0.0f, "one yard goes at some sixty");
    const float fading = ShareSeen(values, 1.0f, 60.0f, LINES);
    Expect(fading > 0.0f && fading < 1.0f, "and fades before");
    Expect(ShareSeen(Defaults(), 1.0f, 65.0f, LINES) == 1.0f && ShareSeen(Defaults(), 1.0f, 2000.0f, LINES) == 0.0f, "the least size keeps small ones longer");
}

void CheckFade() {
    LevelFade fade;
    Expect(!fade.IsFading() && fade.Change(0, 0, true) == 0 && !fade.IsFading(), "nothing fades at first");
    Expect(fade.Change(0, 2, false) == 2 && !fade.IsFading(), "what is not seen changes at once");
    Expect(fade.Change(2, 1, true) == 1 && fade.IsFading() && fade.leaving == 2 && fade.share == 0.0f, "what is seen fades");
    fade.Advance(0.125f, 0.5f);
    Expect(fade.share == 0.25f && fade.Change(1, 1, true) == 1 && fade.share == 0.25f && fade.leaving == 2, "by the time alone");
    Expect(fade.Change(1, 0, true) == 1 && fade.share == 0.25f && fade.leaving == 2, "a third level waits");
    Expect(fade.Change(1, 2, true) == 2 && fade.share == 0.75f && fade.leaving == 1, "the way back goes on from the same place");
    fade.Advance(-1.0f, 0.5f);
    Expect(fade.share == 0.75f, "never backwards");
    fade.Advance(5.0f, 0.5f);
    Expect(fade.share == 1.0f && !fade.IsFading(), "and ends");
    Expect(fade.Change(2, 0, true) == 0 && fade.IsFading() && fade.Change(0, 0, false) == 0 && !fade.IsFading(), "gone out of sight, it is over");

    for (const float length : { 0.0f, -1.0f, NOT_A_NUMBER }) {
        Expect(fade.Change(0, 1, true) == 1, "changes");
        fade.Advance(0.01f, length);
        Expect(!fade.IsFading(), "no length, no fade");
        Expect(fade.Change(1, 0, false) == 0, "back");
    }

    Expect(fade.Change(0, 1, true) == 1, "changes");
    fade.Advance(NOT_A_NUMBER, 0.5f);
    Expect(fade.share == 0.0f || fade.share == 1.0f, "a time that is no number leaves a share there is");

    for (int step = 0; step < 100; step++) {
        const LevelFade at = { .leaving = 1, .share = static_cast<float>(step) / 100.0f };
        const LevelFade back = { .leaving = 0, .share = 1.0f - at.share };
        Expect(at.Leaving() > 0.0f && std::max(at.Coming(), at.Leaving()) == 1.0f, "one of the two is always whole");
        Expect(std::abs(at.Coming() - back.Leaving()) < 1e-6f && std::abs(at.Leaving() - back.Coming()) < 1e-6f, "and as much of each is there when it turns back");
    }

    LevelFade endless;
    Expect(endless.Change(0, 1, true) == 1 && endless.IsFading(), "changes");

    for (int frame = 0; frame < 605; frame++) {
        endless.Advance(1.0f / 60.0f, std::numeric_limits<float>::infinity());
    }

    Expect(!endless.IsFading(), "a length without an end has one");

    LevelFade late;
    int frames = 0;

    while (frames < 1000 && late.Waits(true, 1.0f / 60.0f)) {
        frames++;
    }

    Expect(frames >= 115 && frames <= 125, "what does not come is waited for two seconds");
    Expect(!late.Waits(true, 1.0f / 60.0f), "and no more after them");
    Expect(!late.Waits(false, 1.0f / 60.0f) && late.Waits(true, 1.0f / 60.0f), "the next change has its own wait");
    Expect(!late.Waits(true, NOT_A_NUMBER), "a time that is no number does not wait");

    const LevelFade over;
    Expect(over.Coming() == 1.0f && over.Leaving() == 0.0f, "at the end the new one is alone");
}

void CheckReach() {
    const C3Vector bottom(-200.0f, -190.0f, -190.0f);
    const C3Vector top(140.0f, -75.0f, -80.0f);
    const C3Vector inside[] = { bottom, top, C3Vector(-202.0f, -100.0f, -78.0f) };
    Expect(!HoldsOtherGroups(bottom, top, inside) && !HoldsOtherGroups(bottom, top, {}), "a level may reach a little past its group");

    for (const C3Vector& far : { C3Vector(0.0f, 255.0f, -100.0f), C3Vector(0.0f, -100.0f, 228.0f), C3Vector(-251.0f, -100.0f, -100.0f) }) {
        const C3Vector wide[] = { bottom, far, top };
        Expect(HoldsOtherGroups(bottom, top, wide), "one that reaches far past it holds others");
    }
}

} // namespace

int main() {
    CheckReach();
    CheckTable();
    CheckSteps();
    CheckMargin();
    CheckViews();
    CheckFade();
    CheckOddNumbers();
    CheckEmitters();
    CheckSize();
    printf("%u checks, %u failed\n", static_cast<unsigned>(s_checks), static_cast<unsigned>(s_failed));
    return s_failed != 0;
}
