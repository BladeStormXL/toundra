#pragma once

#include <array>
#include <cstdint>

/**
 * The size of the picture of the world that holds a number of frames a second. It gets smaller when the card is late, a step at a time with a
 * pause after each, and comes back when the card has time again. Nothing here asks the driver or a clock.
 *
 * A smaller picture only helps the card. So it changes nothing while frames come late with a card that is early, and a step that did not
 * shorten the work of the card is taken back and not tried again for a while.
 */
class TargetRate {
    public:
    struct Settings {
        /// The frames a second to hold; 0 for the largest size, whatever the rate.
        int32_t frames = 0;
        /// The sizes it stays between, to that of the window.
        float least = 1.0f;
        float most = 1.0f;

        bool operator==(const Settings&) const = default;
    };

    /// The sizes are this far apart, counted from the largest: few of them, so that a picture is seldom made again.
    static constexpr float STEP = 0.05f;
    /// Between two changes, to a smaller size and to a larger one.
    static constexpr int64_t PAUSE_NS = 1000000000;
    static constexpr int64_t PAUSE_LARGER_NS = 4000000000;
    /// After a smaller size that did not help.
    static constexpr int64_t PAUSE_USELESS_NS = 30000000000;

    /// Other settings start from the size there is, as near as they allow.
    void Set(Settings settings);
    /**
     * Counts a frame with the world in it.
     *
     * @param card  how long the card worked on a frame, without what it waited for the screen; 0 when it is not known
     * @param interval  from the frame before to this one
     * @param now  a clock that never goes back
     * @return the size for the next frame
     */
    float Next(int64_t card, int64_t interval, int64_t now);
    /// A frame without the world: a loading screen, or a window that is not shown. The times of the frames around it say nothing.
    void Skip();
    float Scale() const { return this->m_scale; }

    private:
    /// What the card and the frames took, each the middle one of those counted.
    struct Times {
        double card = 0;
        double interval = 0;
    };

    Times Middle();
    void Change(float scale, int64_t now);
    float Smaller(double card, double budget) const;
    float Larger(double card, double budget) const;

    /// More of them in a pause replace the first ones.
    static constexpr uint32_t FRAMES = 128;
    /// Fewer say nothing: at 8 frames a second there are that many in a pause.
    static constexpr uint32_t LEAST_FRAMES = 8;
    /// The first ones after a change were given to the card before it, or made the pictures of the new size.
    static constexpr uint32_t SETTLING_FRAMES = 6;

    Settings m_settings;
    float m_scale = 1.0f;
    std::array<int64_t, FRAMES> m_cards = {};
    std::array<int64_t, FRAMES> m_intervals = {};
    uint32_t m_count = 0;
    uint32_t m_settling = 0;
    int64_t m_changed = 0;
    int64_t m_looked = 0;
    /// The size before a step to a smaller one that is still to show that it helps, and the time of the card then; 0 for none.
    float m_tried = 0.0f;
    double m_triedCard = 0;
    /// No smaller size before that, while the card takes about as long as it did.
    int64_t m_uselessUntil = 0;
    double m_uselessCard = 0;
};
