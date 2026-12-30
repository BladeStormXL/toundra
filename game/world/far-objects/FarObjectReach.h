#pragma once

#include <algorithm>
#include <cfloat>
#include <cstdint>

/**
 * How far the far objects go while the video memory is short: the farthest leave first.
 *
 * What is let go of comes back to the card some seconds later, so there is one cut, and then a wait before the next. A reach that was too much
 * is remembered: the way back up ends before it, or the same files would be read and dropped for as long as the player stands there.
 */
class FarObjectReach {
    public:
    /// What is left of the reach after a cut.
    static constexpr float CUT = 0.85f;
    /// By how much it grows at each look, once there is room again.
    static constexpr float GROWTH = 1.05f;
    /// How near the reach that was too much it may come again.
    static constexpr float UNDER = 0.95f;
    /// In milliseconds, from a cut to the next change.
    static constexpr uint32_t WAIT = 12000;
    /// When the budget has grown by this, what was too much may be right.
    static constexpr float MORE_BUDGET = 1.1f;

    /// No limit but that of the memory.
    float Limit() const { return this->m_limit; }
    /// Another map: what was too much on the last one says nothing here.
    void Forget() { *this = {}; }

    /**
     * Once each time the memory is looked at.
     *
     * @param now     in milliseconds
     * @param reach   how far they go now
     * @param least   nothing is cut under it
     * @param most    how far they go with all the memory there is
     */
    void Look(bool isShort, uint64_t budget, uint32_t now, float reach, float least, float most) {
        if (this->m_tooMuch < FLT_MAX && static_cast<double>(budget) > static_cast<double>(this->m_budget) * MORE_BUDGET) {
            this->m_tooMuch = FLT_MAX;
        }

        if (this->m_waits && now - this->m_cutAt < WAIT) {
            return;
        }

        this->m_waits = false;

        if (isShort) {
            // Something else fills the memory: nothing is left to let go of here.
            if (reach <= least) {
                return;
            }

            this->m_tooMuch = std::min(this->m_tooMuch, reach);
            this->m_budget = budget;
            this->m_limit = std::max(reach * CUT, least);
            this->m_cutAt = now;
            this->m_waits = true;
        } else if (this->m_limit < most) {
            this->m_limit = std::max(std::min(this->m_limit * GROWTH, this->m_tooMuch < FLT_MAX ? this->m_tooMuch * UNDER : FLT_MAX), least);
        }
    }

    private:
    float m_limit = FLT_MAX;
    /// The least that was followed by a shortage.
    float m_tooMuch = FLT_MAX;
    /// That of m_tooMuch.
    uint64_t m_budget = 0;
    uint32_t m_cutAt = 0;
    bool m_waits = false;
};
