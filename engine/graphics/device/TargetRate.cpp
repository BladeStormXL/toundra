#include <algorithm>
#include <cmath>
#include <utility>
#include "engine/graphics/device/TargetRate.h"

namespace {

/// Of the time a frame has: a little is left for what differs from one frame to the next.
constexpr double FILLED = 0.95;
/// A larger size is taken when the card would fill no more than this with it: near the limit it would go to and fro.
constexpr double FILLED_AFTER_LARGER = 0.85;
/// A frame counts as late from here on: a screen of 60 Hz often shows 59.9.
constexpr double LATE = 1.02;
/// Under that part of its time nothing has held it back: neither a screen nor a limit of that many frames.
constexpr double EARLY = 0.995;
/// Frames as short as the limit or the screen lets through, to this part, wait for it: 59.94 Hz are read as 59 or as 60.
constexpr double HELD = 1.03;
/// While something holds the frames, what they take beside the work of the card is not seen: it is taken for a little less every time, until a larger
/// size is tried and shows what it is.
constexpr double REST_FADES = 1.0 / 64;
/// The main thread has time left when it works no more than this part of a frame.
constexpr double THREAD_WAITS = 0.75;
/// The least part of the time another size has to make a difference of, of what it would were all the work in the pixels.
constexpr double LEAST_HELP = 0.25;
/// The card works on something else since a size did not help.
constexpr double OTHER_SCENE = 0.2;
/// For a smaller size less is enough: the scene may have got heavier during the step, which then seemed useless.
constexpr double HEAVIER_SCENE = 0.05;
constexpr int32_t MOST_STEPS_DOWN = 3;
constexpr int32_t MOST_STEPS_UP = 2;

double Pixels(float scale, float before) {
    const double ratio = static_cast<double>(scale) / before;
    return ratio * ratio;
}

} // namespace

void TargetRate::Refusal::Add(double card, int64_t now) {
    this->pause = this->pause ? std::min(2 * this->pause, LONGEST_PAUSE_USELESS_NS) : PAUSE_USELESS_NS;
    this->until = now + this->pause;
    this->whole = card;
}

bool TargetRate::Refusal::Holds(double card, int64_t now, double heavier) {
    if (card > (1.0 + heavier) * this->whole || card < (1.0 - OTHER_SCENE) * this->whole) {
        *this = {};
    }

    return now < this->until;
}

int32_t TargetRate::Reachable(int32_t frames, int32_t limit, int32_t refresh) {
    for (const int32_t most : { limit, refresh }) {
        frames = most > 0 && (!frames || most < frames) ? most : frames;
    }

    return frames;
}

void TargetRate::Set(Settings settings) {
    settings.least = std::min(settings.least, settings.most);

    if (settings == this->m_settings) {
        return;
    }

    const bool isOther = settings.most != this->m_settings.most || !settings.frames || !this->m_settings.frames;
    this->m_settings = settings;
    // The steps are counted from the largest.
    this->m_scale = isOther ? settings.most : std::clamp(this->m_scale, settings.least, settings.most);
    this->m_rest = 0;
    this->m_tried = 0.0f;
    this->m_isRestWork.reset();
    this->m_noSmaller = {};
    this->m_noLarger = {};
    this->m_settling = SETTLING_FRAMES;
    this->Skip();
}

void TargetRate::Skip() {
    // What it shows would be the other scene that may come after.
    this->m_tried = 0.0f;
    this->CountAnew();
}

void TargetRate::CountAnew() {
    this->m_count = 0;
    this->m_looked = 0;
}

TargetRate::Times TargetRate::Middle() {
    const auto middle = [this, count = std::min(this->m_count, FRAMES)](int64_t Frame::* time) {
        const auto half = this->m_frames.begin() + count / 2;
        std::ranges::nth_element(this->m_frames.begin(), half, this->m_frames.begin() + count, {}, time);
        return static_cast<double>((*half).*time);
    };
    return { middle(&Frame::card), middle(&Frame::interval), middle(&Frame::thread) };
}

void TargetRate::Change(float scale, int64_t now) {
    this->m_scale = scale;
    this->m_changed = now;
    this->m_settling = SETTLING_FRAMES;
}

void TargetRate::Try(float scale, const Times& times, int64_t now) {
    this->m_tried = this->m_scale;
    this->m_triedTimes = times;
    this->Change(scale, now);
}

float TargetRate::Smaller(double card, double budget) const {
    float scale = this->m_scale;

    for (int32_t step = 0; step < MOST_STEPS_DOWN && scale > this->m_settings.least && (!step || card * Pixels(scale, this->m_scale) > budget); step++) {
        scale = std::max(scale - this->Step(), this->m_settings.least);
    }

    return scale;
}

float TargetRate::Larger(double card, double budget, int32_t steps) const {
    float scale = this->m_scale;

    for (int32_t step = 0; step < steps && scale < this->m_settings.most; step++) {
        // The least one is not always a whole number of steps away.
        const float stepsAway = std::ceil((this->m_settings.most - scale) / this->Step() - 0.01f) - 1.0f;
        const float next = this->m_settings.most - std::max(stepsAway, 0.0f) * this->Step();

        if (card * Pixels(next, this->m_scale) > budget) {
            break;
        }

        scale = next;
    }

    return scale;
}

bool TargetRate::HasHelped(const Times& times, double wanted) const {
    const Times& before = this->m_triedTimes;
    const double least = LEAST_HELP * std::abs(1.0 - Pixels(this->m_scale, this->m_tried)) * before.card;

    if (this->m_scale > this->m_tried) {
        // Frames that something else makes late may stay so.
        return times.interval <= LATE * wanted || (before.interval > LATE * wanted && times.interval < before.interval + least);
    }

    return (this->m_triedForRest ? before.interval - times.interval : before.card - times.card) >= least;
}

float TargetRate::Next(const Frame& frame, int64_t now) {
    if (!this->m_settings.frames || frame.card <= 0) {
        return this->m_scale;
    }

    if (this->m_settling) {
        this->m_settling--;
        return this->m_scale;
    }

    if (!this->m_count) {
        this->m_looked = now;
    }

    this->m_frames[this->m_count++ % FRAMES] = frame;

    if (now - this->m_looked < this->Pause(PAUSE_NS) || this->m_count < LEAST_FRAMES) {
        return this->m_scale;
    }

    const Times times = this->Middle();
    this->CountAnew();
    const double wanted = 1e9 / this->m_settings.frames;

    if (this->m_tried) {
        const bool hasHelped = this->HasHelped(times, wanted);
        const bool wasLarger = this->m_scale > this->m_tried;
        const float before = std::exchange(this->m_tried, 0.0f);

        if (!wasLarger && this->m_triedForRest) {
            this->m_isRestWork = hasHelped;
        }

        Refusal& refusal = wasLarger ? this->m_noLarger : this->m_noSmaller;

        if (!hasHelped) {
            refusal.Add(this->m_triedTimes.card / Pixels(before, this->m_settings.most), now);
            this->m_rest = wasLarger && times.thread <= THREAD_WAITS * wanted ? std::max(times.interval - times.card, 0.0) : 0.0;
            this->Change(before, now);
            return this->m_scale;
        }

        refusal = {};
    }

    const double whole = times.card / Pixels(this->m_scale, this->m_settings.most);
    const bool isLate = times.interval > LATE * wanted;
    const bool isCardLate = times.card > FILLED * wanted;
    // What the frames wait for the screen is in the rest then, and nobody knows how much of it.
    const bool isHeld = this->m_settings.held && times.interval * this->m_settings.held <= HELD * 1e9;
    const double rest = std::max(times.interval - times.card, 0.0);
    const bool maySmaller = !this->m_noSmaller.Holds(whole, now, HEAVIER_SCENE);

    if (maySmaller && this->m_isRestWork == false) {
        this->m_isRestWork.reset();
    }

    const bool countsRest = times.thread <= THREAD_WAITS * wanted && this->m_isRestWork.value_or(rest <= times.card);

    if (countsRest && (isLate || (!isHeld && times.interval < EARLY * wanted))) {
        this->m_rest = rest;
    } else if (!isLate) {
        this->m_rest = std::min(this->m_rest * (1 - REST_FADES), rest);
    }

    // Late frames with a card that is early and no such rest wait for the processor or for the screen: a smaller picture would change nothing.
    if (isLate && (isCardLate || countsRest)) {
        const float smaller = this->Smaller(times.card, FILLED * wanted - (countsRest ? rest : 0.0));

        if (smaller < this->m_scale && maySmaller) {
            this->m_triedForRest = !isCardLate;
            this->Try(smaller, times, now);
        }
    } else if (now - this->m_changed >= this->Pause(PAUSE_LARGER_NS)) {
        // One step where the rest is a guess: it may be the one too many.
        const float larger = this->Larger(times.card, FILLED_AFTER_LARGER * wanted - this->m_rest, isHeld && this->m_rest > 0 ? 1 : MOST_STEPS_UP);

        if (larger > this->m_scale && !this->m_noLarger.Holds(whole, now, OTHER_SCENE)) {
            this->Try(larger, times, now);
        }
    }

    return this->m_scale;
}
