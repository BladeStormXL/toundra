#include "game/world/camera/CameraMotions.h"
#include <algorithm>
#include <bit>
#include <cmath>
#include <span>
#include "engine/math/crandom.h"
#include "game/data/db2/CameraEffectRows.h"
#include "game/world/camera/CameraEffects.h"

// See CameraMotions.h.

namespace {

/// What is chosen, and in no row.
namespace Chosen {

/// Times the amplitude of the row, for the parts that are too slight to be noticed without it: a turn about an axis the row
/// names, a move of direction 0. A turn about a drawn axis and a move of direction 1 are as strong as their row says.
constexpr float STRENGTH = 5.0f;
constexpr float RADIANS_OF_TURN = 0.017453292f;
/// The most a frame turns the camera, in radians, and moves it, in yards, whatever the rows say.
constexpr float MOST_TURN = 20.0f * RADIANS_OF_TURN;
constexpr float MOST_MOVE = 10.0f;
/// No delay and no duration is longer, in seconds.
constexpr float LONGEST = 3600.0f;

} // namespace Chosen

uint32_t Milliseconds(float seconds) {
    return seconds > 0.0f ? static_cast<uint32_t>(std::lround(std::min(seconds, Chosen::LONGEST) * 1000.0f)) : 0;
}

/// Milliseconds from one moment to another of a clock that wraps.
int32_t Since(uint32_t from, uint32_t now) {
    return static_cast<int32_t>(now - from);
}

/// The value of the noise at a whole turn, -1 to 1.
float DrawnAt(int32_t turn, uint32_t seed) {
    uint32_t hash = static_cast<uint32_t>(turn) * 0x9E3779B1u ^ seed * 0x85EBCA77u;
    hash = (hash ^ (hash >> 15)) * 0x2C1B3C6Du;
    hash = (hash ^ (hash >> 12)) * 0x297A2D39u;
    hash ^= hash >> 15;
    return static_cast<float>(hash >> 8) * (2.0f / 16777215.0f) - 1.0f;
}

float Noise(float turns, uint32_t seed) {
    const float whole = std::floor(turns);
    const float share = turns - whole;
    const float ease = share * share * share * (share * (share * 6.0f - 15.0f) + 10.0f);
    // Past what a whole number holds there is no noise left to tell apart.
    const int32_t turn = std::fabs(whole) < 1.0e9f ? static_cast<int32_t>(whole) : 0;
    const float from = DrawnAt(turn, seed);
    return from + (DrawnAt(turn + 1, seed) - from) * ease;
}

float WaveOf(const CameraEffectEntryRow& part, float seconds, uint32_t seed) {
    const float turns = part.frequency * seconds + part.phase;

    if (part.movement == CameraEffectEntryRow::MOVEMENT_SINE) {
        return std::sin(TWO_PI * (turns - std::floor(turns)));
    }

    return Noise(turns, seed);
}

float StrengthOf(const CameraEffectEntryRow& part) {
    const bool drawnTurn = part.type == CameraEffectEntryRow::TYPE_TURN && part.direction == CameraEffectEntryRow::DIRECTION_DRAWN;
    const bool alsoDrawnMove = part.type == CameraEffectEntryRow::TYPE_MOVE && part.direction == CameraEffectEntryRow::DIRECTION_ALSO_DRAWN;
    return drawnTurn || alsoDrawnMove ? 1.0f : Chosen::STRENGTH;
}

/// Shorter when it is longer than `most`, its direction kept.
C3Vector Within(const C3Vector& offset, float most) {
    const float length = std::hypot(offset.x, offset.y, offset.z);
    return length > most ? offset * (most / length) : offset;
}

bool Same(const C33Matrix& left, const C33Matrix& right) {
    using Bits = std::array<uint32_t, 9>;
    return std::bit_cast<Bits>(left) == std::bit_cast<Bits>(right);
}

} // namespace

bool CameraMotions::Plays(const CameraEffectEntryRow& part) {
    const bool turns = part.type == CameraEffectEntryRow::TYPE_TURN && part.direction <= CameraEffectEntryRow::DIRECTION_ABOUT_FORWARD;
    const bool moves = part.type == CameraEffectEntryRow::TYPE_MOVE && part.direction <= CameraEffectEntryRow::DIRECTION_ALSO_DRAWN;
    const bool waves = part.movement == CameraEffectEntryRow::MOVEMENT_NOISE || part.movement == CameraEffectEntryRow::MOVEMENT_FAST_NOISE || part.movement == CameraEffectEntryRow::MOVEMENT_SINE;
    const bool fades = part.attenuation == CameraEffectEntryRow::ATTENUATION_DEFAULT || part.attenuation == CameraEffectEntryRow::ATTENUATION_LINEAR;
    return (turns || moves) && waves && fades && !part.flags && CameraEffects::HasNumbers(part) && Milliseconds(part.duration) && part.radiusMax > part.radiusMin && CameraEffects::HasPlayableCurve(part);
}

void CameraMotions::Add(const CameraEffectEntryRow& part, const C3Vector& place, uint32_t now) {
    Playing added;
    added.part = &part;
    added.start = now + Milliseconds(part.delay);
    added.length = Milliseconds(part.duration);
    added.clock = added.start;
    added.place = place;

    const std::span<Playing> playing = std::span(this->m_playing).first(this->m_count);
    const auto copy = std::ranges::find_if(playing, [&](const Playing& other) { return other.part == &part && Since(other.start, now) < static_cast<int32_t>(other.length); });

    if (copy == playing.end()) {
        added.seed = CRandom::uint32_(g_rndSeed);
        added.drawn = CRandom::C3Vector_(g_rndSeed);
    } else {
        added.seed = copy->seed;
        added.drawn = copy->drawn;
        added.clock = copy->clock;
    }

    if (this->m_count < MOST) {
        this->m_playing[this->m_count++] = added;
        return;
    }

    *std::ranges::min_element(playing, {}, [now](const Playing& other) { return Since(now, other.start + other.length); }) = added;
}

CameraMotions::Offset CameraMotions::At(uint32_t now, const C3Vector& eye, float strength) {
    for (size_t index = 0; index < this->m_count;) {
        Playing& playing = this->m_playing[index];
        const int32_t since = Since(playing.start, now);

        if (since >= static_cast<int32_t>(playing.length)) {
            playing = this->m_playing[--this->m_count];
            continue;
        }

        playing.size = since < 0 ? 0.0f
                                 : playing.part->amplitude * CameraEffects::CurveAt(*playing.part, static_cast<float>(since) / static_cast<float>(playing.length)) * CameraEffects::ReachAt(*playing.part, C3Vector::Distance(eye, playing.place));
        index++;
    }

    Offset offset;
    const std::span<const Playing> all = std::span(this->m_playing).first(this->m_count);

    for (size_t index = 0; index < all.size(); index++) {
        const Playing& playing = all[index];
        const CameraEffectEntryRow& part = *playing.part;
        const auto isCopy = [&](const Playing& other) { return other.part == &part; };

        if (std::ranges::any_of(all.first(index), isCopy)) {
            continue;
        }

        // The strongest of each side, for a curve that goes below zero.
        float most = 0.0f;
        float least = 0.0f;

        for (const Playing& other : all.subspan(index)) {
            if (isCopy(other)) {
                most = std::max(most, other.size);
                least = std::min(least, other.size);
            }
        }

        const float value = (most + least) * StrengthOf(part) * strength * WaveOf(part, static_cast<float>(Since(playing.clock, now)) * 0.001f, playing.seed);

        if (!std::isfinite(value)) {
            continue;
        }

        if (part.type == CameraEffectEntryRow::TYPE_MOVE) {
            offset.move += playing.drawn * value;
        } else if (part.direction == CameraEffectEntryRow::DIRECTION_DRAWN) {
            offset.turn += playing.drawn * (value * Chosen::RADIANS_OF_TURN);
        } else if (part.direction == CameraEffectEntryRow::DIRECTION_ABOUT_UP) {
            offset.turn.z += value * Chosen::RADIANS_OF_TURN;
        } else if (part.direction == CameraEffectEntryRow::DIRECTION_ABOUT_SIDE) {
            offset.turn.y += value * Chosen::RADIANS_OF_TURN;
        } else {
            offset.turn.x += value * Chosen::RADIANS_OF_TURN;
        }
    }

    offset.turn = Within(offset.turn, Chosen::MOST_TURN);
    offset.move = Within(offset.move, Chosen::MOST_MOVE);
    return offset;
}

void CameraMotions::Put(const Offset& offset, C3Vector& position, C33Matrix& facing) {
    this->m_ownPosition = position;
    this->m_ownFacing = facing;
    position += offset.move;

    // One turn about one axis: none of the three comes before another.
    if (const float angle = std::hypot(offset.turn.x, offset.turn.y, offset.turn.z); angle > 0.000001f) {
        facing.Rotate(angle, offset.turn * (1.0f / angle), true);
    }

    this->m_putPosition = position;
    this->m_putFacing = facing;
    this->m_isPut = true;
}

void CameraMotions::TakeOff(C3Vector& position, C33Matrix& facing) {
    if (this->m_isPut && position == this->m_putPosition && Same(facing, this->m_putFacing)) {
        position = this->m_ownPosition;
        facing = this->m_ownFacing;
    }

    this->m_isPut = false;
}
