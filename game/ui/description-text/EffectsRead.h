#pragma once

#include <cstdint>

/** The effects a number of a text reads, of the first spell it reads one of. */
struct EffectsRead {
    int32_t m_spell = 0;
    uint32_t m_mask = 0; // a bit for each effect

    void Add(const EffectsRead& others) {
        if (!this->m_mask) {
            *this = others;
        } else if (this->m_spell == others.m_spell) {
            this->m_mask |= others.m_mask;
        }
    }
};
