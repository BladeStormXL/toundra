#pragma once

#include <algorithm>
#include <chrono>

namespace GxVk {

/**
 * One reason why something stands in for the programs of the player's files. Some seconds of it are usual after a load; when it lasts the log
 * is to say so, once.
 */
class LastingStandIn {
    public:
    using Clock = std::chrono::steady_clock;

    /// Of play, one picture after the other, with the surface in view.
    static constexpr std::chrono::seconds ENOUGH{ 5 };
    /// What one picture counts for at most: a load, or a time without the surface, is not play.
    static constexpr std::chrono::milliseconds MOST_PICTURE{ 100 };

    /**
     * Once a picture that shows the surface.
     *
     * @return true a single time: it has lasted, and the caller writes the line
     */
    bool Lasts(bool standsIn, Clock::time_point now = Clock::now()) {
        const Clock::duration passed = std::min<Clock::duration>(now - this->m_last, MOST_PICTURE);
        this->m_last = now;
        this->m_lasted = standsIn ? this->m_lasted + passed : Clock::duration();

        if (this->m_said || this->m_lasted < ENOUGH) {
            return false;
        }

        this->m_said = true;
        return true;
    }

    private:
    Clock::time_point m_last;
    Clock::duration m_lasted = {};
    bool m_said = false;
};

} // namespace GxVk
