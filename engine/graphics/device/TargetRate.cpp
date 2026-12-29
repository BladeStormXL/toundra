#include <algorithm>
#include <cmath>
#include "engine/graphics/device/TargetRate.h"

namespace {

/// Of the time a frame has: a little is left for what differs from one frame to the next.
constexpr double FILLED = 0.95;
/// A larger size is taken when the card would fill no more than this with it: near the limit it would go to and fro.
constexpr double FILLED_AFTER_LARGER = 0.85;
/// A frame counts as late from here on: a screen of 60 Hz often shows 59.9.
constexpr double LATE = 1.05;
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

void TargetRate::Set(Settings settings) {
    settings.least = std::min(settings.least, settings.most);

    if (settings == this->m_settings) {
        return;
    }

    const bool isOther = settings.most != this->m_settings.most || !settings.frames || !this->m_settings.frames;
    this->m_settings = settings;
    // The steps are counted from the largest.
    this->m_scale = isOther ? settings.most : std::clamp(this->m_scale, settings.least, settings.most);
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
    const auto middle = [count = std::min(this->m_count, FRAMES)](std::array<int64_t, FRAMES>& times) {
        const auto half = times.begin() + count / 2;
        std::nth_element(times.begin(), half, times.begin() + count);
        return static_cast<double>(*half);
    };
    return { middle(this->m_cards), middle(this->m_intervals) };
}

void TargetRate::Change(float scale, int64_t now) {
    this->m_scale = scale;
    this->m_changed = now;
    this->m_settling = SETTLING_FRAMES;
}

float TargetRate::Smaller(double card, double budget) const {
    float scale = this->m_scale;

    for (int32_t step = 0; step < MOST_STEPS_DOWN && scale > this->m_settings.least && (!step || card * Pixels(scale, this->m_scale) > budget); step++) {
        scale = std::max(scale - STEP, this->m_settings.least);
    }

    return scale;
}

float TargetRate::Larger(double card, double budget) const {
    float scale = this->m_scale;

    for (int32_t step = 0; step < MOST_STEPS_UP && scale < this->m_settings.most; step++) {
        // The least one is not always a whole number of steps away.
        const float steps = std::ceil((this->m_settings.most - scale) / STEP - 0.01f) - 1.0f;
        const float next = this->m_settings.most - std::max(steps, 0.0f) * STEP;

        if (card * Pixels(next, this->m_scale) > budget) {
            break;
        }

        scale = next;
    }

    return scale;
}

float TargetRate::Next(int64_t card, int64_t interval, int64_t now) {
    if (!this->m_settings.frames || card <= 0) {
        return this->m_scale;
    }

    if (this->m_settling) {
        this->m_settling--;
        return this->m_scale;
    }

    if (!this->m_count) {
        this->m_looked = now;
    }

    this->m_cards[this->m_count % FRAMES] = card;
    this->m_intervals[this->m_count % FRAMES] = interval;
    this->m_count++;

    if (now - this->m_looked < PAUSE_NS || this->m_count < LEAST_FRAMES) {
        return this->m_scale;
    }

    const Times times = this->Middle();
    this->Skip();
    const double frame = 1e9 / this->m_settings.frames;

    if (this->m_tried) {
        const double saved = 1.0 - Pixels(this->m_scale, this->m_tried);
        const bool hasHelped = this->m_triedCard - times.card >= LEAST_HELP * saved * this->m_triedCard;
        const float before = this->m_tried;
        this->m_tried = 0.0f;

        if (!hasHelped) {
            this->m_uselessUntil = now + PAUSE_USELESS_NS;
            this->m_uselessCard = times.card;
            this->Change(before, now);
            return this->m_scale;
        }
    }

    if (this->m_uselessUntil && (now >= this->m_uselessUntil || std::abs(times.card - this->m_uselessCard) > OTHER_SCENE * this->m_uselessCard)) {
        this->m_uselessUntil = 0;
    }

    // Late frames with a card that is early wait for the processor or for the screen: a smaller picture would change nothing.
    if (times.interval > LATE * frame && times.card > FILLED * frame) {
        const float smaller = this->Smaller(times.card, FILLED * frame);

        if (!this->m_uselessUntil && smaller < this->m_scale) {
            this->m_tried = this->m_scale;
            this->m_triedCard = times.card;
            this->Change(smaller, now);
        }
    } else if (now - this->m_changed >= PAUSE_LARGER_NS) {
        const float larger = this->Larger(times.card, FILLED_AFTER_LARGER * frame);

        if (larger > this->m_scale) {
            this->Change(larger, now);
        }
    }

    return this->m_scale;
}
