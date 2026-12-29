#include <algorithm>
#include <cmath>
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
/// While something holds the frames, what they take beside the work of the card is not seen: it is taken for a little less every time, until a larger
/// size shows what it is.
constexpr double REST_FADES = 1.0 / 64;
/// The main thread has time left when it works no more than this part of a frame.
constexpr double THREAD_WAITS = 0.75;
/// The least part of the time a smaller size has to save, of what it would save were all the work in the pixels.
constexpr double LEAST_HELP = 0.25;
/// The card works on something else since a size did not help.
constexpr double OTHER_SCENE = 0.2;
constexpr int32_t MOST_STEPS_DOWN = 3;
constexpr int32_t MOST_STEPS_UP = 2;

double Pixels(float scale, float before) {
    const double ratio = static_cast<double>(scale) / before;
    return ratio * ratio;
}

} // namespace

int32_t TargetRate::Reachable(int32_t frames, int32_t limit, int32_t refresh) {
    for (const int32_t most : { limit, refresh }) {
        frames = most > 0 ? std::min(frames, most) : frames;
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
    this->m_uselessUntil = 0;
    this->m_settling = SETTLING_FRAMES;
    this->Skip();
}

void TargetRate::Skip() {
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

float TargetRate::Smaller(double card, double budget) const {
    float scale = this->m_scale;

    for (int32_t step = 0; step < MOST_STEPS_DOWN && scale > this->m_settings.least && (!step || card * Pixels(scale, this->m_scale) > budget); step++) {
        scale = std::max(scale - this->Step(), this->m_settings.least);
    }

    return scale;
}

float TargetRate::Larger(double card, double budget) const {
    float scale = this->m_scale;

    for (int32_t step = 0; step < MOST_STEPS_UP && scale < this->m_settings.most; step++) {
        // The least one is not always a whole number of steps away.
        const float steps = std::ceil((this->m_settings.most - scale) / this->Step() - 0.01f) - 1.0f;
        const float next = this->m_settings.most - std::max(steps, 0.0f) * this->Step();

        if (card * Pixels(next, this->m_scale) > budget) {
            break;
        }

        scale = next;
    }

    return scale;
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
    this->Skip();
    const double wanted = 1e9 / this->m_settings.frames;

    if (this->m_tried) {
        const double saved = 1.0 - Pixels(this->m_scale, this->m_tried);
        const double gained = this->m_triedForRest ? this->m_triedTimes.interval - times.interval : this->m_triedTimes.card - times.card;
        const bool hasHelped = gained >= LEAST_HELP * saved * this->m_triedTimes.card;
        const float before = this->m_tried;
        this->m_tried = 0.0f;

        if (!hasHelped) {
            this->m_uselessUntil = now + PAUSE_USELESS_NS;
            this->m_uselessCard = this->m_triedTimes.card;
            this->Change(before, now);
            return this->m_scale;
        }
    }

    if (this->m_uselessUntil && (now >= this->m_uselessUntil || std::abs(times.card - this->m_uselessCard) > OTHER_SCENE * this->m_uselessCard)) {
        this->m_uselessUntil = 0;
    }

    const bool isLate = times.interval > LATE * wanted;
    const bool isCardLate = times.card > FILLED * wanted;
    const double rest = std::max(times.interval - times.card, 0.0);
    const bool countsRest = times.thread <= THREAD_WAITS * wanted && rest <= times.card;
    this->m_rest = countsRest && (isLate || times.interval < EARLY * wanted) ? rest : std::min(this->m_rest * (1 - REST_FADES), rest);

    // Late frames with a card that is early and no such rest wait for the processor or for the screen: a smaller picture would change nothing.
    if (isLate && (isCardLate || countsRest)) {
        const float smaller = this->Smaller(times.card, FILLED * wanted - (countsRest ? rest : 0.0));

        if (!this->m_uselessUntil && smaller < this->m_scale) {
            this->m_tried = this->m_scale;
            this->m_triedTimes = times;
            this->m_triedForRest = !isCardLate;
            this->Change(smaller, now);
        }
    } else if (now - this->m_changed >= this->Pause(PAUSE_LARGER_NS)) {
        const float larger = this->Larger(times.card, FILLED_AFTER_LARGER * wanted - this->m_rest);

        if (larger > this->m_scale) {
            this->Change(larger, now);
        }
    }

    return this->m_scale;
}
