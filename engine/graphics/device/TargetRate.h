#pragma once

#include <array>
#include <cstdint>
#include <optional>

/**
 * The size of the picture of the world that holds a number of frames a second. It gets smaller when the frames are late for the card, a step at a
 * time with a pause after each, and comes back when there is time again. Nothing here asks the driver or a clock.
 *
 * What counts is the rate the player sees. A frame takes longer than the measured work of the card: the picture still goes to the window, perhaps
 * over another card. That rest is the same at every size, so the world has to leave the time for it. A rest longer than the work itself is taken
 * for no work, unless a smaller picture has shown otherwise: a screen or a limit holds the frames, and it would change nothing. Nor would it where
 * the processor is late.
 *
 * Every change is a try. A smaller size that did not help is taken back, and so is a larger one that made the frames late. The same is not tried
 * again for a while, longer each time, unless the card works on something else.
 */
class TargetRate {
    public:
    struct Settings {
        /// The frames a second to hold; 0 for the largest size, whatever the rate.
        int32_t frames = 0;
        /// The sizes it stays between, to that of the window.
        float least = 1.0f;
        float most = 1.0f;
        /// A change stops the picture for a moment: fewer sizes then, and longer pauses.
        bool isCostly = false;
        /// The frames a second that a limit or the screen lets through; 0 for all of them, or when it is not known.
        int32_t held = 0;

        bool operator==(const Settings&) const = default;
    };

    /// What is known of a frame with the world in it.
    struct Frame {
        /// How long the card worked on one, without what it waited for the screen; 0 when it is not known.
        int64_t card = 0;
        /// From the frame before to this one.
        int64_t interval = 0;
        /// The part of it the main thread did not wait.
        int64_t thread = 0;
    };

    /// The sizes are this far apart, counted from the largest: few of them, so that a picture is seldom made again. Twice as far when they are costly.
    static constexpr float STEP = 0.05f;
    /// Between two changes, to a smaller size and to a larger one; COSTLY_PAUSES times as long when they are costly.
    static constexpr int64_t PAUSE_NS = 1000000000;
    static constexpr int64_t PAUSE_LARGER_NS = 4000000000;
    static constexpr int64_t COSTLY_PAUSES = 4;
    /// After a change that was taken back: twice as long each time, to the longest.
    static constexpr int64_t PAUSE_USELESS_NS = 30000000000;
    static constexpr int64_t LONGEST_PAUSE_USELESS_NS = 16 * PAUSE_USELESS_NS;

    /**
     * The frames a second that can be seen of those asked for: more is no reason for a smaller picture.
     *
     * @param limit  of the frames; 0 for none
     * @param refresh  of the screen, where the frames wait for it; 0 where they do not, or when it is not known
     * @param frames  0 for no wish: what the others let through, 0 when neither does anything
     */
    static int32_t Reachable(int32_t frames, int32_t limit, int32_t refresh);

    /// Other settings start from the size there is, as near as they allow.
    void Set(Settings settings);
    /**
     * Counts a frame with the world in it.
     *
     * @param now  a clock that never goes back
     * @return the size for the next frame
     */
    float Next(const Frame& frame, int64_t now);
    /// A frame without the world: a loading screen, or a window that is not shown. The times of the frames around it say nothing.
    void Skip();
    float Scale() const { return this->m_scale; }

    private:
    /// What the card and the frames took, each the middle one of those counted.
    struct Times {
        double card = 0;
        double interval = 0;
        double thread = 0;
    };

    /// A change that was taken back.
    struct Refusal {
        int64_t until = 0;
        int64_t pause = 0;
        /// What the card would have taken for the whole picture.
        double whole = 0;

        void Add(double card, int64_t now);
        /**
         * Forgets it when the card works on something else.
         *
         * @param heavier  the part from which on more work is something else
         */
        bool Holds(double card, int64_t now, double heavier);
    };

    void CountAnew();
    Times Middle();
    bool HasHelped(const Times& times, double wanted) const;
    float Step() const { return this->m_settings.isCostly ? 2 * STEP : STEP; }
    int64_t Pause(int64_t pause) const { return this->m_settings.isCostly ? COSTLY_PAUSES * pause : pause; }
    void Change(float scale, int64_t now);
    void Try(float scale, const Times& times, int64_t now);
    float Smaller(double card, double budget) const;
    float Larger(double card, double budget, int32_t steps) const;

    /// More of them in a pause replace the first ones.
    static constexpr uint32_t FRAMES = 128;
    /// Fewer say nothing: at 8 frames a second there are that many in a pause.
    static constexpr uint32_t LEAST_FRAMES = 8;
    /// The first ones after a change were given to the card before it, or made the pictures of the new size.
    static constexpr uint32_t SETTLING_FRAMES = 6;

    Settings m_settings;
    float m_scale = 1.0f;
    std::array<Frame, FRAMES> m_frames = {};
    uint32_t m_count = 0;
    uint32_t m_settling = 0;
    int64_t m_changed = 0;
    int64_t m_looked = 0;
    /// What a frame took beside the work of the card, when last nothing else held it.
    double m_rest = 0;
    /// The size before a change that is still to show what it does, and the times then; 0 for none.
    float m_tried = 0.0f;
    Times m_triedTimes;
    /// The step was for the rest: the frames have to come sooner, and not the card alone.
    bool m_triedForRest = false;
    /// Whether such a step has helped: what follows the work of the card is work too then, however long. Not known before one.
    std::optional<bool> m_isRestWork;
    Refusal m_noSmaller;
    Refusal m_noLarger;
};
