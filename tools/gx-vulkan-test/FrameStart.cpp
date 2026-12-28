// When a frame reads its input (engine/graphics/device/FrameStart.h): the rules alone, on made up cards and screens, then with a window that is resized,
// minimized and shown again while it is followed.
#include "engine/graphics/device/FrameStart.h"
#include <algorithm>
#include <cstdio>
#include <deque>
#include <vector>
#include "engine/platform/PreciseSleep.h"
#include "tools/gx-vulkan-test/Test.h"

using namespace GxVk;

static constexpr int64_t US = 1000;

/// A number that looks like chance, the same in every run, from 0 to @p most.
static int64_t Chance(uint32_t& seed, int64_t most) {
    seed = seed * 1664525 + 1013904223;
    return static_cast<int64_t>(seed >> 8) % (most + 1);
}

/** What a run of made up frames gave, over its second half. */
struct Outcome {
    int64_t frame = 0;
    /// From the input to the end of the work of the card, or to the screen.
    int64_t delay = 0;
};

/** Frames that are slow for the card: that many in a row, once in every so many. */
struct Slow {
    uint32_t count = 0;
    uint32_t every = 1;
    int64_t card = 0;
};

/**
 * A card without vertical sync: it does one frame after the other, and the client may be two ahead.
 *
 * @param work  of the client, for a frame, and @p card of the card; each longer by up to @p chance
 * @param always  what each frame waits after its input whenever it started
 */
static Outcome RunCard(bool waits, int64_t work, int64_t card, int64_t chance, const Slow& slow = {}, int64_t always = 0) {
    constexpr uint32_t FRAMES = 4000;
    WaitBeforeInput rule;
    uint32_t seed = 1;
    int64_t now = 0;
    int64_t cardEnd = 0;
    int64_t half = 0;
    int64_t delay = 0;
    int64_t held = 0;

    for (uint32_t frame = 0; frame < FRAMES; frame++) {
        const int64_t start = now;
        now += work + Chance(seed, chance);
        const int64_t before = cardEnd;
        cardEnd = std::max(cardEnd, now) + (frame % slow.every < slow.count ? slow.card : card) + Chance(seed, chance);
        const int64_t waited = std::max<int64_t>(before - now, 0) + always;
        now += waited;

        if (frame >= FRAMES / 2) {
            half = half ? half : start;
            delay += cardEnd - start;
        }

        held = waits ? rule.Next(waited, held) : 0;
        now += held;
    }

    return { (now - half) / (FRAMES / 2), delay / (FRAMES / 2) };
}

/** A screen with three images, and what stands between them and the client. */
struct Screen {
    int64_t period;
    /// What it says of itself.
    int64_t said;
    /// How long before a refresh a picture has to be ready.
    int64_t early;
    /// The driver gives an image before it is free, and the card waits for it at the end of the frame, not the client.
    bool cardWaits;
    /// Of a hundred pictures, how many are shown long before the thread that watches asks for them.
    int64_t late = 0;
    /// How much later than planned Windows lets a frame start, and as much again by chance.
    int64_t sleepsOver = 0;
};

/// @param waits  both rules are followed, as the device does
static Outcome RunScreen(bool waits, const Screen& screen, int64_t work, int64_t card, int64_t chance) {
    constexpr uint32_t FRAMES = 4000;
    constexpr uint32_t QUEUE = 3;
    RefreshPlan plan;
    WaitBeforeInput rule;
    int64_t waited = 0;
    int64_t held = 0;
    plan.SetPeriod(screen.said);
    std::deque<RefreshPlan::Outcome> seen;
    std::vector<int64_t> shown;
    uint32_t seed = 1;
    int64_t now = 0;
    int64_t cardEnd = 0;
    int64_t half = 0;
    int64_t delay = 0;

    for (uint32_t frame = 0; frame < FRAMES; frame++) {
        while (!seen.empty() && seen.front().shown + 100 * US < now) {
            // The thread that watches hears of it a little later.
            seen.front().isLate = Chance(seed, 99) < screen.late;
            seen.front().shown = seen.front().isLate ? now : seen.front().shown + Chance(seed, 100 * US);
            plan.Add(seen.front());
            seen.pop_front();
        }

        const RefreshPlan::Start next = waits ? plan.Next(frame + 1, now) : RefreshPlan::Start();
        const int64_t wait = waits ? rule.Next(waited, held) : 0;
        const int64_t start = next.start ? next.start + screen.sleepsOver + Chance(seed, screen.sleepsOver) : now + wait;
        held = start - now;
        now = start + work + Chance(seed, chance);
        const int64_t asks = now;
        // The image comes free when the picture before the last two leaves the screen, and the card has two frames at most.
        const int64_t image = frame >= QUEUE - 1 ? shown[frame - (QUEUE - 1)] : 0;
        now = screen.cardWaits ? now : std::max(now, image);
        const int64_t before = cardEnd;
        cardEnd = std::max(std::max(cardEnd, now) + card + Chance(seed, chance), image);
        now = std::max(now, before);
        waited = now - asks;
        const int64_t ready = std::max(cardEnd + screen.early, frame ? shown.back() + 1 : 0);
        shown.push_back((ready + screen.period - 1) / screen.period * screen.period);
        seen.push_back({ frame + 1, start, next.aim, cardEnd, shown.back() });

        if (frame >= FRAMES / 2) {
            delay += shown.back() - start;
        } else {
            half = shown.back();
        }
    }

    return { (shown.back() - half) / (FRAMES / 2), delay / (FRAMES / 2) };
}

static void Compare(const char* what, const Outcome& before, const Outcome& after, bool gains) {
    char text[200];
    snprintf(text, sizeof(text), "%s: a frame of %lld us, then %lld, a delay of %lld us, then %lld", what, static_cast<long long>(before.frame / US), static_cast<long long>(after.frame / US),
        static_cast<long long>(before.delay / US), static_cast<long long>(after.delay / US));
    Expect(after.frame <= before.frame + before.frame / 100 && after.delay <= before.delay + 100 * US && (!gains || after.delay * 5 < before.delay * 4), text);
}

static void CheckRules() {
    Compare("the card is the slower one", RunCard(false, 3000 * US, 10000 * US, 300 * US), RunCard(true, 3000 * US, 10000 * US, 300 * US), true);
    Compare("the processor is", RunCard(false, 8000 * US, 3000 * US, 300 * US), RunCard(true, 8000 * US, 3000 * US, 300 * US), false);
    Compare("both alike", RunCard(false, 6000 * US, 6000 * US, 600 * US), RunCard(true, 6000 * US, 6000 * US, 600 * US), false);

    // Every frame held back for the slow ones while the card has nothing to do is lost.
    Compare("a frame in fourteen is slow, two in a row", RunCard(false, 1000 * US, 2000 * US, 200 * US, { 2, 28, 9000 * US }), RunCard(true, 1000 * US, 2000 * US, 200 * US, { 2, 28, 9000 * US }), false);
    Compare("four in a row", RunCard(false, 1000 * US, 2000 * US, 200 * US, { 4, 56, 9000 * US }), RunCard(true, 1000 * US, 2000 * US, 200 * US, { 4, 56, 9000 * US }), false);
    Compare("two of a fifth of a second", RunCard(false, 1000 * US, 2000 * US, 200 * US, { 2, 500, 200000 * US }), RunCard(true, 1000 * US, 2000 * US, 200 * US, { 2, 500, 200000 * US }), false);

    // More of them than the rule remembers: when the last one is over, it has to find out that the wait is no longer there.
    const Slow run = { 12, 168, 9000 * US };
    Expect((RunCard(true, 1000 * US, 2000 * US, 200 * US, run).frame - RunCard(false, 1000 * US, 2000 * US, 200 * US, run).frame) * run.every < run.card, "twelve in a row cost less than one of them");

    // A wait that is there however late the frame starts is no reason to start later.
    for (const int64_t always : { 1000 * US, 2000 * US }) {
        const char* what = always == 1000 * US ? "a wait of 1 ms in every frame" : "one of 2 ms";
        Compare(what, RunCard(false, 2000 * US, 1000 * US, 200 * US, {}, always), RunCard(true, 2000 * US, 1000 * US, 200 * US, {}, always), false);
        Compare("the same with a full card", RunCard(false, 2000 * US, 10000 * US, 200 * US, {}, always), RunCard(true, 2000 * US, 10000 * US, 200 * US, {}, always), true);
    }

    WaitBeforeInput rule;
    rule.Next(100 * US, 0);
    Expect(rule.Next(200000 * US, 0) == 0 && rule.Next(100 * US, 0) == 0, "one long wait alone does not hold the next frame back");
    int64_t most = 0;

    for (uint32_t i = 0; i < 1000; i++) {
        most = std::max(most, rule.Next(1000000 * US, most));
    }

    Expect(most == MOST_WAIT_NS, "whatever the frames wait, the next one is held back for a tenth of a second at most");

    for (uint32_t i = 0; i < 40; i++) {
        most = rule.Next(0, most);
    }

    Expect(most == 0, "and no longer at all, 40 frames after they wait no more");

    const Screen sixty = { 16683 * US, 1000000 * US / 59, 0, false };
    Compare("a screen, and little to do", RunScreen(false, sixty, 2000 * US, 3000 * US, 300 * US), RunScreen(true, sixty, 2000 * US, 3000 * US, 300 * US), true);
    Compare("more to do than a refresh is long, in two parts", RunScreen(false, sixty, 9000 * US, 12000 * US, 300 * US), RunScreen(true, sixty, 9000 * US, 12000 * US, 300 * US), true);
    Compare("a card slower than the screen", RunScreen(false, sixty, 3000 * US, 22000 * US, 300 * US), RunScreen(true, sixty, 3000 * US, 22000 * US, 300 * US), true);
    const Screen late = { 10000 * US, 10000 * US, 0, true };
    Compare("a card that waits for the image", RunScreen(false, late, 2000 * US, 3000 * US, 300 * US), RunScreen(true, late, 2000 * US, 3000 * US, 300 * US), true);
    Compare("the same with a full card", RunScreen(false, late, 3000 * US, 9000 * US, 300 * US), RunScreen(true, late, 3000 * US, 9000 * US, 300 * US), true);
    const Screen composed = { 6944 * US, 1000000 * US / 144, 2500 * US, true };
    Compare("a desktop that wants its pictures early", RunScreen(false, composed, 1000 * US, 1000 * US, 100 * US), RunScreen(true, composed, 1000 * US, 1000 * US, 100 * US), true);
    const Screen faster = { 6944 * US, 1000000 * US / 60, 0, true };
    Compare("a screen faster than it says", RunScreen(false, faster, 1000 * US, 1000 * US, 100 * US), RunScreen(true, faster, 1000 * US, 1000 * US, 100 * US), false);
    for (const int64_t late : { 0, 30, 50, 100 }) {
        char text[100];
        snprintf(text, sizeof(text), "a screen much faster than it says, %lld of 100 pictures heard of late", static_cast<long long>(late));
        const Screen fast = { 2000 * US, 1000000 * US / 60, 0, false, late };
        Compare(text, RunScreen(false, fast, 300 * US, 500 * US, 100 * US), RunScreen(true, fast, 300 * US, 500 * US, 100 * US), false);
        snprintf(text, sizeof(text), "one that says the truth, %lld of 100", static_cast<long long>(late));
        const Screen right = { 16667 * US, 1000000 * US / 60, 0, false, late };
        Compare(text, RunScreen(false, right, 2000 * US, 3000 * US, 300 * US), RunScreen(true, right, 2000 * US, 3000 * US, 300 * US), true);
    }

    const Screen sleepy = { 6944 * US, 1000000 * US / 144, 0, false, 0, 600 * US };
    Compare("frames that always start a little later than planned", RunScreen(false, sleepy, 1000 * US, 1000 * US, 100 * US), RunScreen(true, sleepy, 1000 * US, 1000 * US, 100 * US), true);
    const Screen unknown = { 16683 * US, 0, 0, false };
    Compare("one that does not say", RunScreen(false, unknown, 2000 * US, 3000 * US, 300 * US), RunScreen(true, unknown, 2000 * US, 3000 * US, 300 * US), false);

    RefreshPlan plan;
    plan.SetPeriod(10000 * US);

    for (uint32_t i = 1; i <= 20; i++) {
        const int64_t shown = i * 10000 * US;
        plan.Add({ i, shown - 3000 * US, 0, shown - 1000 * US, shown });
    }

    Expect(plan.Next(21, 200001 * US).start > 0 && !plan.Next(28, 200001 * US).start && !plan.Next(21, 900000 * US).start, "pictures that are not seen any more hold nothing back");

    // The thread that watches sleeps for twelve refreshes, then hears of all their pictures at once.
    for (uint32_t i = 21; i <= 32; i++) {
        plan.Add({ i, i * 10000 * US - 3000 * US, 0, i * 10000 * US - 1000 * US, 325000 * US + i * US, true });
    }

    Expect(plan.GetState() == RefreshPlan::State::Ready, "pictures heard of too late do not make the screen a faster one");
    uint32_t number = 33;
    const auto show = [&](uint32_t pictures, int64_t from, int64_t period) {
        for (uint32_t i = 0; i < pictures; i++) {
            const int64_t shown = from + i * period;
            plan.Add({ number++, shown - 3000 * US, 0, shown - 1000 * US, shown });
        }
    };
    show(20, 330000 * US, 4000 * US);
    Expect(plan.GetState() == RefreshPlan::State::Faster && !plan.Next(number, 406001 * US).start, "a screen that is faster than it says is not followed");
    show(20, 7000000 * US, 10000 * US);
    Expect(plan.GetState() == RefreshPlan::State::Ready && plan.Next(number, 7190001 * US).start > 0, "and followed again some seconds later, when it is not any more");
}

/// Frames as the client gives them: each waits as the device does.
static bool Follow(Test& test, uint32_t frames, bool vsync, int64_t& longest, uint32_t& planned) {
    WaitBeforeInput before;
    int64_t held = 0;
    bool presented = true;
    test.frames.TakeWaited();

    for (uint32_t i = 0; i < frames; i++) {
        const int64_t now = static_cast<int64_t>(OsGetTimeNs());
        const int64_t waited = test.frames.TakeWaited() + test.swapchain.TakeWaited();
        const int64_t aimed = test.swapchain.NextStart(now);
        const int64_t wait = before.Next(waited, held);
        planned += aimed != 0;
        OsSleepUntilNs(static_cast<uint64_t>(std::min(aimed ? aimed : now + wait, now + MOST_WAIT_NS)));
        const int64_t start = static_cast<int64_t>(OsGetTimeNs());
        held = start - now;
        test.frames.BeginFrame();
        test.swapchain.BeginFrame(start, true, true);
        test.Draw(VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, 4);
        presented = test.swapchain.Present(test.color, vsync);
        longest = std::max(longest, static_cast<int64_t>(OsGetTimeNs()) - now);
    }

    return presented;
}

/// Not a failure: on a busy machine the pictures come too unevenly.
static void TellNoPlan(Test& test, const char* when, uint32_t planned) {
    if (planned || !test.context.m_features.presentWait) {
        return;
    }

    const char* why = "";

    switch (test.swapchain.PlanState()) {
        case RefreshPlan::State::NoPeriod: why = "the screen does not say how many refreshes it has"; break;
        case RefreshPlan::State::Faster: why = "the pictures come faster than the screen says"; break;
        case RefreshPlan::State::TooFewFrames: why = "too few pictures were seen"; break;
        case RefreshPlan::State::Ready: why = "no refresh was in reach, the frames take too long or the pictures come too late"; break;
    }

    printf("  NOTE: no frame had a start of its own %s: %s\n", when, why);
}

void CheckFrameStart(Test& test, HWND window) {
    CheckRules();

    int64_t longest = 0;
    uint32_t planned = 0;
    const auto pump = [] {
        MSG message;

        while (PeekMessageA(&message, nullptr, 0, 0, PM_REMOVE)) {
            DispatchMessageA(&message);
        }
    };
    bool presented = Follow(test, 60, true, longest, planned);
    const uint32_t first = planned;
    TellNoPlan(test, "at first", first);
    SetWindowPos(window, nullptr, 0, 0, 640, 300, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    pump();
    planned = 0;
    presented &= Follow(test, 60, true, longest, planned);
    const uint32_t resized = planned;
    TellNoPlan(test, "once resized", resized);
    // The first picture without vertical sync is still planned with it: the images of the window are made again when it is given.
    presented &= Follow(test, 1, false, longest, planned);
    planned = 0;
    presented &= Follow(test, 20, false, longest, planned);
    const uint32_t unsynced = planned;
    presented &= Follow(test, 10, true, longest, planned);
    ShowWindow(window, SW_SHOWMINNOACTIVE);
    pump();
    const bool hidden = !Follow(test, 10, true, longest, planned);
    ShowWindow(window, SW_SHOWNOACTIVATE);
    pump();
    planned = 0;
    presented &= Follow(test, 60, true, longest, planned);
    TellNoPlan(test, "once shown again", planned);
    printf("  frames with a start of their own: %u of 60, %u once resized, %u without vertical sync, %u once shown again; the longest frame took %.1f ms\n", first, resized, unsynced, planned,
        static_cast<double>(longest) * 0.000001);
    Expect(presented && hidden, "a window that is followed shows every frame, resized, with either vertical sync, minimized and shown again");
    Expect(!unsynced && (test.context.m_features.presentWait || !(first + resized + planned)), "no refresh is aimed at without vertical sync, nor where the driver tells of none");
    // An image that does not come is waited for a second, by the presentation itself.
    Expect(longest < 1500000000, "and none of it holds a frame back for long");
    SetWindowPos(window, nullptr, 0, 0, 500, 400, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    pump();
}
