#pragma once

#include <algorithm>
#include <cfloat>
#include <cstdint>

/**
 * How far the far objects go while the video memory is short: the farthest leave first.
 *
 * What is let go of comes back to the card some seconds later, so there is one cut, and then a wait before the next. A reach that was too much
 * is remembered: the way back up ends before it, or the same files would be read and dropped for as long as the player stands there. What
 * filled the memory may have been something else, so after a while without a shortage what is remembered rises, a little at a time. When that was
 * too soon, the next while is twice as long.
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
    /// In milliseconds without a shortage, before what is remembered rises, by RISE each RISE_EVERY.
    static constexpr uint32_t QUIET = 120000;
    static constexpr uint32_t MOST_QUIET = 16 * 60000;
    static constexpr uint32_t RISE_EVERY = 30000;
    static constexpr float RISE = 1.05f;
    /// The fogs have lifted when they let see this many times as far as at the cut.
    static constexpr float LIFTED = 1.1f;

    /// No limit but that of the memory.
    float Limit() const { return this->m_limit; }
    /// Another map: what was too much on the last one says nothing here.
    void Forget() { *this = {}; }

    /**
     * Once each time the memory is looked at.
     *
     * @param now     in milliseconds
     * @param reach   how far they go now
     * @param fogs    how far the fogs let see
     * @param least   nothing is cut under it
     * @param most    how far they go with all the memory there is
     */
    void Look(bool isShort, uint64_t budget, uint32_t now, float reach, float fogs, float least, float most) {
        if (this->Remembers() && static_cast<double>(budget) > static_cast<double>(this->m_budget) * MORE_BUDGET) {
            this->ForgetTooMuch();
        }

        // What was too much in the fog is not what would be too much without it: more of the ground is seen then, and less of what is near.
        if (this->m_tooMuchInFog < FLT_MAX && fogs > this->m_fogs * LIFTED) {
            this->m_tooMuchInFog = FLT_MAX;
        }

        if (isShort) {
            this->m_quietFrom = now;
        } else {
            this->Rise(now, most);
        }

        if (this->m_waits && now - this->m_cutAt < WAIT) {
            return;
        }

        this->m_waits = false;

        if (isShort) {
            // Something else fills the memory: nothing is left to let go of here.
            if (reach > least) {
                this->Cut(budget, now, reach, fogs, least, most);
            }
        } else if (this->m_limit < most) {
            const float tooMuch = std::min(this->m_tooMuch, this->m_tooMuchInFog);
            this->m_limit = std::max(std::min(this->m_limit * GROWTH, tooMuch < FLT_MAX ? tooMuch * UNDER : FLT_MAX), least);
        }
    }

    private:
    bool Remembers() const { return this->m_tooMuch < FLT_MAX || this->m_tooMuchInFog < FLT_MAX; }

    void ForgetTooMuch() {
        this->m_tooMuch = this->m_tooMuchInFog = FLT_MAX;
        this->m_quiet = QUIET;
        this->m_hasRisen = false;
    }

    void Cut(uint64_t budget, uint32_t now, float reach, float fogs, float least, float most) {
        // The next cut in the same fog follows from the first one, though the fog is not what ends the reach any more.
        const bool isInFog = this->m_tooMuchInFog < FLT_MAX || (fogs < this->m_limit && fogs < most);

        if (isInFog) {
            this->m_fogs = this->m_tooMuchInFog < FLT_MAX ? this->m_fogs : fogs;
            this->m_tooMuchInFog = std::min(this->m_tooMuchInFog, reach);
        } else {
            this->m_tooMuch = std::min(this->m_tooMuch, reach);
        }

        if (this->m_hasRisen) {
            this->m_quiet = std::min(this->m_quiet * 2, MOST_QUIET);
            this->m_hasRisen = false;
        }

        this->m_budget = budget;
        this->m_limit = std::max(reach * CUT, least);
        this->m_cutAt = now;
        this->m_waits = true;
    }

    /// Of what is remembered, after a while without a shortage.
    void Rise(uint32_t now, float most) {
        if (!this->Remembers() || now - this->m_quietFrom < this->m_quiet) {
            return;
        }

        // One step, however long nobody looked.
        this->m_quietFrom = now - this->m_quiet + RISE_EVERY;
        this->m_hasRisen = true;

        for (float* const tooMuch : { &this->m_tooMuch, &this->m_tooMuchInFog }) {
            *tooMuch = *tooMuch * UNDER < most ? *tooMuch * RISE : FLT_MAX;
        }

        if (!this->Remembers()) {
            this->ForgetTooMuch();
        }
    }

    float m_limit = FLT_MAX;
    /// The least that was followed by a shortage.
    float m_tooMuch = FLT_MAX;
    /// The same in a fog that ended the reach before the memory did: for as long as the fog stays.
    float m_tooMuchInFog = FLT_MAX;
    /// How far that fog let see.
    float m_fogs = 0.0f;
    /// At the last cut.
    uint64_t m_budget = 0;
    uint32_t m_cutAt = 0;
    bool m_waits = false;
    /// From when on there was no shortage, and how long that has to last.
    uint32_t m_quietFrom = 0;
    uint32_t m_quiet = QUIET;
    /// What is remembered has risen since the last cut.
    bool m_hasRisen = false;
};
