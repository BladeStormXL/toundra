#include "engine/graphics/device/FrameStart.h"
#include <algorithm>
#include <cstdlib>
#include <functional>

/// Of the wait after the input that much is left: the work of two frames is never the same, and a card that runs out of work loses the frame's time.
static constexpr int64_t WAIT_MARGIN_NS = 500000;
/// A picture finished so long before a refresh is taken to reach it, until the screen says otherwise.
static constexpr int64_t REFRESH_MARGIN_NS = 1000000;
/// A picture that misses its refresh adds that part of a refresh to the margin, and so many that reach theirs take it away again: no more than about one in
/// so many is lost for the shorter delay.
static constexpr int64_t MISS_SHARE = 8;
static constexpr int64_t FRAMES_A_MISS = 1000;
/// Pictures given to the screen and not seen yet, at most: more than that and the screen shows none, or shows them in a way that is not followed.
static constexpr uint64_t MOST_AHEAD = 6;
static constexpr uint32_t MOST_EARLY = 8;

int64_t WaitBeforeInput::Next(int64_t waited) {
    const int64_t least = std::min(waited, this->m_lastWaited);
    this->m_lastWaited = waited;

    if (waited < WAIT_MARGIN_NS) {
        // How much too late it started is not known when there was no wait at all: an eighth less each time, so a start far too late is over soon.
        this->m_wait -= std::max(WAIT_MARGIN_NS - waited, this->m_wait / 8);
    } else if (least > WAIT_MARGIN_NS) {
        this->m_wait += (least - WAIT_MARGIN_NS) / 4;
    }

    this->m_wait = std::clamp<int64_t>(this->m_wait, 0, MOST_WAIT_NS);
    return this->m_wait;
}

void WaitBeforeInput::Reset() {
    *this = WaitBeforeInput();
}

void RefreshPlan::SetPeriod(int64_t period) {
    if (period == this->m_nominal) {
        return;
    }

    this->Reset();
    this->m_nominal = period;
    this->m_period = period;
}

void RefreshPlan::Reset() {
    const int64_t nominal = this->m_nominal;
    *this = RefreshPlan();
    this->m_nominal = nominal;
    this->m_period = nominal;
    this->m_margin = REFRESH_MARGIN_NS;
}

void RefreshPlan::Add(const Outcome& outcome) {
    if (!this->m_period || outcome.number <= this->m_lastNumber) {
        return;
    }

    this->m_spans[this->m_spanCount++ % SPANS] = outcome.finished - outcome.start;

    if (outcome.aim && outcome.shown > outcome.aim + this->m_period / 2) {
        // A refresh went by without its picture: the frame took longer than those before, or it was ready and the compositor of the desktop wants it earlier.
        this->m_margin = std::min(this->m_margin + this->m_period / MISS_SHARE, this->m_period * 3 / 4);
    } else {
        this->m_margin = std::max(this->m_margin - this->m_period / MISS_SHARE / FRAMES_A_MISS, REFRESH_MARGIN_NS);
    }

    if (!this->m_lastNumber) {
        this->m_lastShown = outcome.shown;
        this->m_lastNumber = outcome.number;
        return;
    }

    const int64_t frames = static_cast<int64_t>(outcome.number - this->m_lastNumber);
    const int64_t expected = this->m_lastShown + frames * this->m_period;
    const int64_t error = outcome.shown - expected;
    this->m_lastNumber = outcome.number;

    if (std::abs(error) < this->m_period / 4) {
        // A thread is told late, never early: what comes before the expected moment weighs more.
        this->m_lastShown = expected + error / (error < 0 ? 2 : 8);
        this->m_period = std::clamp(this->m_period + error / frames / 64, this->m_nominal - this->m_nominal / 50, this->m_nominal + this->m_nominal / 50);
        this->m_early = 0;
        return;
    }

    this->m_lastShown = outcome.shown;
    this->m_early = error < 0 ? this->m_early + 1 : 0;

    if (this->m_early >= MOST_EARLY) {
        // The screen is faster than it says: to follow it would hold the frames back. SetPeriod begins again when it says something else.
        this->m_period = 0;
    }
}

RefreshPlan::Start RefreshPlan::Next(uint64_t number, int64_t now) const {
    if (!this->m_period || this->m_spanCount < SPANS || number <= this->m_lastNumber || number - this->m_lastNumber > MOST_AHEAD) {
        return {};
    }

    const int64_t aim = this->m_lastShown + static_cast<int64_t>(number - this->m_lastNumber) * this->m_period;
    // The longest but one: a file or a pipeline being made is not what the next frame will take.
    std::array<int64_t, SPANS> spans = this->m_spans;
    std::ranges::nth_element(spans, spans.begin() + 1, std::greater());
    const int64_t start = aim - spans[1] - this->m_margin;
    return start > now ? Start{ aim, std::min(start, now + MOST_WAIT_NS) } : Start{};
}
