#pragma once

#include <optional>
#include <span>
#include <vector>

/** A sheet of water in sight, or a piece of one, as the height of the mirror goes by it. */
struct WaterLevel {
    float height = 0.0f;
    /// How much of the picture it covers.
    float covered = 0.0f;
};

/**
 * The height the scene is mirrored at when the rivers mirror it too, whose sheets step and slope.
 *
 * A sheet at another height than the mirror stays joined to its bank, and what is far is off by twice the difference over the distance
 * (ModernPrograms::WaterView::mirror): it shows as a bend. So the sheets of a river share one mirror as far as REACH goes, and its height
 * slides from one to the next along the way. It jumps only to a water that is farther than SLIDES up or down, and another water takes the
 * place only when it covers a quarter more for half a second.
 *
 * It is the height most of the picture has, not a mean: a flat lake has its very own whatever pond is beside it.
 */
class MirrorHeight {
    public:
    /// Yards over or under the mirror that a sheet may be, where most of it is seen. Chosen by eye.
    static constexpr float REACH = 2.5f;
    /// Yards.
    static constexpr float SLIDES = 2.0f * REACH;
    /// The seconds after which a third of the way is left.
    static constexpr double SLIDE_SECONDS = 0.25;
    static constexpr float MORE = 1.25f;
    static constexpr double RIVAL_SECONDS = 0.5;
    /// After as long without water the next one is there at once.
    static constexpr double FORGET_SECONDS = 1.0;

    static bool Reaches(float mirror, float height);
    /// The height that half of what is covered is under, and all that is covered. @param levels  they are sorted
    static WaterLevel Middle(std::span<WaterLevel> levels);

    /**
     * @param now  in seconds, from any start
     * @return the height, none when nothing covers anything
     */
    std::optional<float> Choose(std::span<const WaterLevel> sheets, double now);

    private:
    /// Of those that a mirror at about `near` reaches.
    WaterLevel Gather(std::span<const WaterLevel> sheets, float near);

    /// Where the height goes, and where it is.
    std::optional<float> m_target;
    float m_height = 0.0f;
    double m_time = 0.0;
    std::optional<double> m_rivalSince;
    /// Kept for its memory.
    std::vector<WaterLevel> m_reached;
};
