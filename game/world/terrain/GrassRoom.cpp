#include "game/world/terrain/GrassRoom.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include "engine/graphics/device/modern-programs/Grass.h"
#include "game/world/terrain/GroundPlants.h"

uint32_t GrassRoom::MostPlantsUpTo(float distance) {
    // Those that are drawn grow with twice the logarithm. The rest is for what a chunk has before the eye is near enough for it.
    constexpr float GROWTH = 3.2f;
    return static_cast<uint32_t>(static_cast<float>(MOST_PLANTS) * (1.0f + GROWTH * std::log(std::max(distance / GROUND_PLANTS_NEAR, 1.0f))));
}

uint32_t GrassRoom::MostChunksUpTo(float distance) {
    // All around the eye, and half as many again for those that were left behind.
    const float across = 2.0f * distance / ModernPrograms::GRASS_CHUNK_SIDE + 2.0f;
    return std::max(static_cast<uint32_t>(across * across * 1.2f), MOST_CHUNKS);
}

bool GrassRoom::IsHeld(uint32_t now) {
    this->m_isHeld = this->m_isHeld && static_cast<int32_t>(now - this->m_heldUntil) < 0;
    this->m_isViewHeld = this->m_isViewHeld && this->m_isHeld;
    return this->m_isHeld;
}

uint32_t GrassRoom::MostPlants(uint32_t inView, float distance) const {
    const uint32_t most = MostPlantsUpTo(distance);

    if (!this->m_limit) {
        return most;
    }

    // A large view leaves less than a quarter: half of what it leaves is for the others then.
    const uint32_t beside = inView < this->m_limit ? inView + (this->m_limit - inView) / 2 : inView;
    return std::min(std::max(this->m_limit / 4 * 3, beside), most);
}

void GrassRoom::RefusePlants(uint32_t now, uint32_t kept, bool isAnyGone) {
    // An empty card that refuses says nothing about how many it has room for.
    this->m_limit = kept ? kept : this->m_limit;

    this->Hold(now, this->m_arePlantsRefused && !isAnyGone);
    this->m_arePlantsRefused = true;
    this->m_isCut = false;
}

void GrassRoom::RefuseFar(uint32_t now, uint32_t kept, float farthest) {
    constexpr float KEPT_SHARE = 0.9f;
    this->m_limit = kept ? kept : this->m_limit;
    this->HoldFar(now, farthest);
    // The fade starts past the farthest plants there are: nothing changes at once.
    const float around = farthest / GROUND_PLANTS_LATEST_FADE;
    this->m_reach = this->m_reach > 0.0f ? std::min(this->m_reach, around) : around;
    this->m_reachTo = std::max(std::min(this->m_reach, farthest) * KEPT_SHARE, GROUND_PLANTS_NEAR);
    this->m_reach = std::max(this->m_reach, this->m_reachTo);
}

void GrassRoom::CutFar(uint32_t now, float refused, float distance) {
    this->HoldFar(now, refused);
    this->m_reach = this->m_reachTo = std::max(distance, GROUND_PLANTS_NEAR);
}

float GrassRoom::ReachAt(uint32_t now, float asked) {
    const float passed = static_cast<float>(now - this->m_reachSeen);
    this->m_reachSeen = now;

    if (!(this->m_reach > 0.0f)) {
        return asked;
    }

    if (this->IsMakingRoom()) {
        this->m_reach = std::max(this->m_reach - passed * REACH_SPEED, this->m_reachTo);

        // The card is done with what went after a few frames.
        if (!this->IsMakingRoom()) {
            this->Hold(now, false);
        }
    } else {
        this->m_reach = std::min(this->m_reach + passed * REACH_SPEED, this->m_reachTo);
    }

    if (this->m_arePlantsRefused || this->m_isViewRefused) {
        // Not even what is nearer has its room.
        this->m_farAgain = now + this->m_farHeldFor;
    } else if (static_cast<int32_t>(now - this->m_farAgain) >= 0) {
        // Only here, once the last step had its time to be refused: a card that is short of a little would be asked for all again and again.
        if (this->m_reach >= asked) {
            this->m_reach = this->m_reachTo = 0.0f;
            this->m_farHeldFor = 0;
            this->m_hasStepped = false;
            return asked;
        }

        if (this->m_hasStepped && this->m_reachTo > this->m_farRefused) {
            this->m_farHeldFor = FIRST_FAR_HOLD;
        }

        constexpr float STEP = 1.1f;
        this->m_reachTo *= STEP;
        this->m_farAgain = now + this->m_farHeldFor;
        this->m_hasStepped = true;
    }

    return std::min(this->m_reach, asked);
}

void GrassRoom::RefuseView(uint32_t now) {
    this->Hold(now, this->m_isViewRefused);
    this->m_isViewHeld = this->m_isViewRefused = true;
    this->m_isCut = false;
}

void GrassRoom::Shorten(uint32_t now) {
    if (this->m_isHeld && static_cast<int32_t>(this->m_heldUntil - now) > static_cast<int32_t>(SHORT_HOLD)) {
        this->m_heldUntil = now + SHORT_HOLD;
    }
}

void GrassRoom::Accept(uint32_t now, bool isWhole) {
    this->m_isViewRefused = false;

    if (isWhole) {
        this->Shorten(now);
        this->m_heldFor = 0;
        this->m_arePlantsRefused = false;
    }
}

void GrassRoom::HoldFar(uint32_t now, float refused) {
    // Cut several times on the way to where there is room it is refused once.
    if (this->m_hasStepped || !this->m_farHeldFor) {
        this->m_farHeldFor = std::clamp(this->m_farHeldFor * 2, FIRST_FAR_HOLD, LONGEST_HOLD);
    }

    this->m_hasStepped = false;
    this->m_farRefused = std::max(refused, GROUND_PLANTS_NEAR);
    this->m_farAgain = now + this->m_farHeldFor;
    this->Hold(now, false);
    this->m_isCut = true;
}

void GrassRoom::Hold(uint32_t now, bool isLong) {
    if (isLong) {
        this->m_heldFor = std::clamp(this->m_heldFor * 2, FIRST_HOLD, LONGEST_HOLD);
    }

    this->m_heldUntil = now + (isLong ? this->m_heldFor : SHORT_HOLD);
    this->m_isHeld = true;
}
