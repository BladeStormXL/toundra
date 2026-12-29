#pragma once

#include <cstdint>

/**
 * How much grass is set in one frame. What is near enough to be seen as it comes never waits; the rest does once this much was set, and has its
 * turn in a later frame. It counts and knows nothing else.
 */
class GrassTurn {
public:
    /// In plants.
    static constexpr uint32_t MOST_SET = 4096;
    /// What a chunk past GROUND_PLANTS_NEAR counts beside its plants: to find that it has none takes its time too.
    static constexpr uint32_t FAR_CHUNK_WORK = 128;
    /// The same for one whose models are still on their way. Next to nothing: those behind it are not to wait for its files.
    static constexpr uint32_t LATER_WORK = 2;

    /// @param set  the plants set in this frame
    bool IsOver(uint32_t set) const { return set + this->m_work >= MOST_SET; }
    /// A chunk past GROUND_PLANTS_NEAR was asked for its plants. isLater: they are still to come.
    void CountFar(bool isLater) { this->m_work += isLater ? LATER_WORK : FAR_CHUNK_WORK; }

private:
    uint32_t m_work = 0;
};
