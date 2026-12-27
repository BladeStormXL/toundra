#include "engine/ui/animations/AnimatedLook.h"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

uint8_t AlphaByte(float alpha) {
    return static_cast<uint8_t>(std::lround(std::clamp(alpha, 0.0f, 1.0f) * 255.0f));
}

C2Vector Placing::DirectionOf(float turns) {
    const float part = turns - std::floor(turns);
    const auto quarter = static_cast<int>(std::lround(part * 4.0f));
    const float rest = (part - static_cast<float>(quarter) * 0.25f) * 2.0f * std::numbers::pi_v<float>;
    float cos = std::cos(rest);
    float sin = std::sin(rest);

    for (int i = 0; i < quarter; i++) {
        const float before = cos;
        cos = -sin;
        sin = before;
    }

    return C2Vector(cos, sin);
}

C2Vector Placing::Of(const C2Vector& place) const {
    return C2Vector(corner.x + place.x * across.x + place.y * down.x, corner.y + place.x * across.y + place.y * down.y);
}

void Placing::ThenScale(const C2Vector& origin, float x, float y) {
    for (C2Vector* side : { &across, &down }) {
        side->x *= x;
        side->y *= y;
    }

    corner.x = origin.x + (corner.x - origin.x) * x;
    corner.y = origin.y + (corner.y - origin.y) * y;
}

void Placing::ThenTurn(const C2Vector& origin, float turns) {
    const C2Vector direction = DirectionOf(turns);
    const auto turned = [&direction](float x, float y) {
        return C2Vector(x * direction.x - y * direction.y, x * direction.y + y * direction.x);
    };
    across = turned(across.x, across.y);
    down = turned(down.x, down.y);
    const C2Vector from = turned(corner.x - origin.x, corner.y - origin.y);
    corner = C2Vector(origin.x + from.x, origin.y + from.y);
}

void Placing::ThenMove(float right, float up) {
    corner.x += right;
    corner.y -= up;
}

void AnimatedLook::Numbers::Add(const std::array<float, 4>& values, bool isAdded) {
    isUsed = true;

    if (!isAdded) {
        isReplaced = true;
        replaced = values;
        return;
    }

    for (std::size_t i = 0; i < values.size(); i++) {
        added[i] += values[i];
    }
}

void AnimatedLook::Lay(const AnimationChange& change, float progress) {
    std::array<float, 4> values;

    for (std::size_t i = 0; i < values.size(); i++) {
        values[i] = std::lerp(change.from[i], change.to[i], progress);
    }

    const Around around = { change.origin, { values[0], values[1] } };

    switch (change.property) {
        case AnimatedProperty::Alpha:
            alpha.Add(values, change.isAdded);
            break;
        case AnimatedProperty::Move:
            move.Add(values, change.isAdded);
            break;
        case AnimatedProperty::Coordinates:
            coordinates.Add(values, change.isAdded);
            break;
        case AnimatedProperty::Angles:
            angles.Add(values, change.isAdded);
            break;
        case AnimatedProperty::Colour:
            colour.Add(values, change.isAdded);
            break;
        case AnimatedProperty::Scale:
            if (change.isAdded) {
                addedScales.push_back(around);
            } else {
                scale = around;
            }

            break;
        case AnimatedProperty::Turn:
            if (change.isAdded) {
                addedTurns.push_back(around);
            } else {
                turn = around;
            }

            break;
        case AnimatedProperty::Frames: {
            // A step of the time that should fall on the start of a cell may come a rounding before it.
            constexpr float ROUNDING = 0.0001f;
            const float place = std::max(progress * static_cast<float>(change.frames) + ROUNDING, 0.0f);
            const uint32_t frame = std::min(static_cast<uint32_t>(place), change.frames - 1);
            cell = { frame % change.columns, frame / change.columns, change.columns, change.rows };
            break;
        }
    }
}

void AnimatedLook::Clear() {
    // The lists keep their room: the same is laid again at the next update.
    std::vector<Around> scales = std::move(addedScales);
    std::vector<Around> turns = std::move(addedTurns);
    scales.clear();
    turns.clear();
    *this = {};
    addedScales = std::move(scales);
    addedTurns = std::move(turns);
}

Placing AnimatedLook::PlacingIn(float width, float height, float unit, const Around& ownTurn) const {
    Placing placing;
    const auto point = [&](const Around& around) { return C2Vector(around.origin[0] * width, around.origin[1] * height); };

    if (scale) {
        placing.ThenScale(point(*scale), scale->amount[0], scale->amount[1]);
    }

    for (const Around& added : addedScales) {
        placing.ThenScale(point(added), added.amount[0], added.amount[1]);
    }

    const Around& held = turn ? *turn : ownTurn;
    placing.ThenTurn(point(held), held.amount[0]);

    for (const Around& added : addedTurns) {
        placing.ThenTurn(point(added), added.amount[0]);
    }

    if (move.isUsed) {
        placing.ThenMove(move.Of(0, 0.0f) * unit, move.Of(1, 0.0f) * unit);
    }

    return placing;
}
