#pragma once

#include <array>
#include <cstdint>

// When a frame reads its input. Every frame waits somewhere: for the graphics card, for the screen, for the limit of the frames a second. What it
// waits after it has read its input is delay between a key and the picture; the same wait taken before costs nothing. All moments are those
// of OsGetTimeNs(). Nothing here waits or asks the driver: the answer is a moment, never further away than MOST_WAIT_NS.

/// No frame starts later than that because of the rules below.
constexpr int64_t MOST_WAIT_NS = 100000000;

/**
 * How long to wait before the input, from how long the frames before had to wait after theirs. Slow frames often come a few at a time, and a frame held
 * back for the sake of the slow ones while the card has nothing left to do is lost time: only what every one of the last frames could have waited counts.
 * A wait that stays as long as it was however late the frames start, as some drivers have for an image of the window, does not count.
 */
class WaitBeforeInput {
    public:
    /**
     * @param waited  what the last frame waited after its input for something that did not depend on it: work given to the card before
     *                it, or an image of the window to come free. It would have waited less by as much as it had started later
     * @param held  how long that frame was held back before its input, by this rule or by another
     * @return how long the next frame waits before its input
     */
    int64_t Next(int64_t waited, int64_t held);
    void Reset();

    private:
    static constexpr uint32_t FRAMES = 8;

    int64_t m_wait = 0;
    /// How long each of the last frames could have been held back without the card running out of work.
    std::array<int64_t, FRAMES> m_could = {};
    uint32_t m_count = 0;
    /// The part of the waits that a later start does not shorten.
    int64_t m_always = 0;
    /// The shortest wait of the frames of a block, without that part.
    int64_t m_least = MOST_WAIT_NS;
};

/**
 * With vertical sync, on a card that tells when a picture is shown: the latest start that still reaches the first refresh a frame can have.
 */
class RefreshPlan {
    public:
    struct Start {
        /// The refresh the frame is meant for; 0 when there is none in reach, or not enough is known.
        int64_t aim = 0;
        /// When it may start; 0 for at once.
        int64_t start = 0;
    };

    /// What became of a frame. The numbers follow one another, one a picture.
    struct Outcome {
        uint64_t number = 0;
        int64_t start = 0;
        int64_t aim = 0;
        /// When the card had finished it.
        int64_t finished = 0;
        int64_t shown = 0;
        /// It was on the screen already when that was first asked: shown is a moment after it, how long is not known.
        bool isLate = false;
    };

    enum class State {
        /// The screen does not say how many refreshes it has.
        NoPeriod,
        /// The pictures come faster than it says. After some seconds it is tried again.
        Faster,
        TooFewFrames,
        Ready,
    };

    /// @param period  between two refreshes of the screen the window is on; 0 when it is not known, and nothing is planned
    void SetPeriod(int64_t period);
    /// The pictures before are of another window or another way to show them.
    void Reset();
    void Add(const Outcome& outcome);
    Start Next(uint64_t number, int64_t now) const;
    State GetState() const;

    private:
    static constexpr uint32_t SPANS = 16;

    /// As the screen says, in whole refreshes a second: m_period is what the pictures say, 0 while they come faster.
    int64_t m_nominal = 0;
    int64_t m_period = 0;
    int64_t m_margin = 0;
    uint64_t m_lastNumber = 0;
    int64_t m_lastShown = 0;
    /// From the start to the end of the work of the card, for the last frames.
    std::array<int64_t, SPANS> m_spans = {};
    /// Only of pictures seen in time: the others do not tell how fast the screen is, and nothing is planned before that is known.
    uint32_t m_spanCount = 0;
    /// Pictures seen in time, in a row, that came earlier than the period allows.
    uint32_t m_early = 0;
    /// When m_period became 0 for that.
    int64_t m_fasterSince = 0;
};
