#include "game/world/visibility/MirrorHeight.h"
#include <algorithm>
#include <cmath>
#include <iterator>

namespace {

/// Nobody sees the last hundredth of a yard, and a flat water is to have its own height.
float Slide(float from, float to, float left) {
    constexpr float ARRIVED = 0.01f;
    const float rest = (from - to) * left;
    return std::fabs(rest) < ARRIVED ? to : to + rest;
}

} // namespace

bool MirrorHeight::Reaches(float mirror, const WaterLevel& level) {
    return std::fabs(level.height - mirror) <= REACH + (level.isHeld ? HOLD : 0.0f);
}

WaterLevel MirrorHeight::Middle(std::span<WaterLevel> levels, float share) {
    std::ranges::sort(levels, {}, &WaterLevel::height);
    WaterLevel all;

    for (const WaterLevel& level : levels) {
        all.covered += level.covered;
    }

    float passed = 0.0f;

    for (const WaterLevel& level : levels) {
        all.height = level.height;
        passed += level.covered;

        if (passed >= all.covered * share) {
            break;
        }
    }

    return all;
}

WaterLevel MirrorHeight::Gather(std::span<const WaterLevel> sheets, float near) {
    this->m_reached.clear();
    std::ranges::copy_if(sheets, std::back_inserter(this->m_reached), [near](const WaterLevel& sheet) { return sheet.covered > 0.0f && Reaches(near, sheet); });
    return Middle(this->m_reached);
}

std::optional<float> MirrorHeight::Choose(std::span<const WaterLevel> sheets, double now) {
    if (this->m_target && now - this->m_time > FORGET_SECONDS) {
        this->m_target.reset();
        this->m_rivalSince.reset();
    }

    const WaterLevel held = this->m_target ? this->Gather(sheets, *this->m_target) : WaterLevel();
    const WaterLevel* most = nullptr;

    for (const WaterLevel& sheet : sheets) {
        const bool isHeld = held.covered > 0.0f && Reaches(*this->m_target, sheet);

        if (!isHeld && sheet.covered > (most ? most->covered : 0.0f)) {
            most = &sheet;
        }
    }

    const WaterLevel rival = most ? this->Gather(sheets, most->height) : WaterLevel();

    if (!(held.covered > 0.0f) && !(rival.covered > 0.0f)) {
        return std::nullopt;
    }

    bool isRival = !(held.covered > 0.0f);

    if (isRival || rival.covered < held.covered * MORE) {
        this->m_rivalSince.reset();
    } else {
        this->m_rivalSince = this->m_rivalSince.value_or(now);
        isRival = now - *this->m_rivalSince >= RIVAL_SECONDS;
    }

    if (isRival) {
        this->m_rivalSince.reset();
    }

    const float target = isRival ? rival.height : held.height;

    const bool jumps = !this->m_target || std::fabs(target - this->m_height) > SLIDES;
    this->m_left = jumps ? 0.0f : static_cast<float>(std::exp(-std::max(now - this->m_time, 0.0) / SLIDE_SECONDS));
    this->m_height = Slide(this->m_height, target, this->m_left);
    this->m_target = target;
    this->m_time = now;
    return this->m_height;
}

float MirrorHeight::Cut(std::span<WaterLevel> pieces) {
    const WaterLevel low = Middle(pieces, UNDER_CUT);
    const float wanted = low.covered > 0.0f ? std::clamp(this->m_height - low.height, 0.0f, REACH) : 0.0f;
    this->m_cut = Slide(this->m_cut, wanted, this->m_left);
    return this->m_cut;
}
