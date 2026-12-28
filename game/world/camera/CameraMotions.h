#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include "engine/math/C33Matrix.h"
#include "engine/math/C3Vector.h"

struct CameraEffectEntryRow;

/**
 * The parts of the effects of the camera (CameraEffects.h) that no 3.3.5 shake is like: a turn about an axis of the
 * camera, a move in a direction drawn by chance, as a noise or as a sine. The file says their numbers and nothing says
 * what some of them mean: the readings below are chosen, and `Chosen`, in CameraMotions.cpp, holds what is not in the row.
 *
 *  - a turn is in degrees; its directions 1, 2 and 3 are about the up, the side and the forward axis of the camera;
 *  - the axis of a turn of direction 0 and the way of a move of direction 0 or 1 are drawn, all as likely;
 *  - the movements 0 and 1 are a noise: a value drawn at each turn of its frequency, eased from one to the next;
 *  - the attenuation 0 is the same as 1.
 *
 * Different parts add up. One part that plays several times, as for a spell that hits many, counts once, by its
 * strongest: its copies share one wave and differ by their size alone, so the camera does not jump from one to the other.
 *
 * What they add is put on the camera once it is placed, for the frame that is drawn, and taken off before the client
 * moves it again: it keeps nothing of them.
 */
class CameraMotions {
    public:
    /// What the parts add for one frame.
    struct Offset {
        C3Vector turn; ///< about the forward, side and up axes of the camera, in radians
        C3Vector move; ///< in the world, in yards
    };

    static bool Plays(const CameraEffectEntryRow& part);

    /** Starts a part around a place of the world. */
    void Add(const CameraEffectEntryRow& part, const C3Vector& place, uint32_t now);
    void Clear() { this->m_count = 0; }
    bool Any() const { return this->m_count != 0; }

    /** What they add now for a camera at `eye`, at a share of their strength. Forgets those that are over. */
    Offset At(uint32_t now, const C3Vector& eye, float strength);

    /** Puts the offset on a camera. */
    void Put(const Offset& offset, C3Vector& position, C33Matrix& facing);
    /** Takes off what Put left, unless something else placed the camera since. */
    void TakeOff(C3Vector& position, C33Matrix& facing);

    private:
    /// The most at once: the one nearest its end leaves for a new one.
    static constexpr size_t MOST = 48;

    struct Playing {
        const CameraEffectEntryRow* part = nullptr;
        uint32_t start = 0;  ///< when its duration starts
        uint32_t length = 0; ///< milliseconds
        uint32_t clock = 0;  ///< when the wave starts, the same for all the copies of a part
        uint32_t seed = 0;   ///< of the noise, as `clock`
        C3Vector drawn;      ///< the way of a move or the axis of a turn, as `clock`
        C3Vector place;
        float size = 0.0f;   ///< of this frame
    };

    std::array<Playing, MOST> m_playing;
    size_t m_count = 0;
    bool m_isPut = false;
    C3Vector m_ownPosition;
    C33Matrix m_ownFacing;
    C3Vector m_putPosition;
    C33Matrix m_putFacing;
};
