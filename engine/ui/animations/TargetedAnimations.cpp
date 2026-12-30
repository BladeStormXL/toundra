#include "engine/ui/animations/TargetedAnimations.h"
#include <algorithm>
#include <memory>
#include <utility>
#include <vector>
#include "engine/ui/animations/CSimpleAlphaAnim.h"
#include "engine/ui/animations/CSimpleAnim.h"
#include "engine/ui/animations/CSimpleAnimGroup.h"
#include "engine/ui/frames/CScriptRegion.h"
#include "engine/ui/frames/CSimpleFrame.h"
#include "engine/ui/frames/CSimpleRender.h"
#include "engine/ui/regions/CSimpleTexture.h"

namespace {
    // The groups that play and hold a changed animation, in the order they began, and the regions they gave a look.
    std::vector<CSimpleAnimGroup*> s_playing;
    std::vector<CScriptRegion*> s_looks;

    bool IsPlaying(CSimpleAnimGroup& group) {
        return group.m_loopState != ANIM_LOOPSTATE_NONE && !group.IsDone();
    }

    /** One that still waits to start, or in a reversed loop is back before its start, changes nothing unless it is held there. */
    bool IsWaiting(const CSimpleAnim& animation) {
        if (animation.m_startDelay <= 0.0f) {
            return false;
        }

        if (animation.m_loopState == ANIM_LOOPSTATE_REVERSE) {
            return animation.m_elapsed > animation.m_endDelay + animation.m_duration;
        }

        return animation.m_elapsed < animation.m_startDelay;
    }

    /** It plays or is through: one a script stopped by itself is out of its order. */
    bool IsInOrder(const CSimpleAnim& animation) {
        return animation.m_playState != CSimpleAnim::ANIM_PLAY_STATE::STATE_STOPPED || animation.m_progressWithDelay >= 1.0f;
    }

    float ProgressOf(const CSimpleAnim& animation) {
        const bool hasStarted = animation.m_elapsed > 0.0f || animation.m_progressWithDelay > 0.0f;

        // Played by a script since the update of its frame: it stands at its start, or at its end when nothing lies between.
        if (!hasStarted) {
            constexpr float NO_TIME = 0.0000002f;
            const bool isReversed = animation.m_loopState == ANIM_LOOPSTATE_REVERSE;
            const bool isThrough = animation.m_duration < NO_TIME;
            return isReversed != isThrough ? 1.0f : 0.0f;
        }

        return animation.m_smoothProgress;
    }

    struct Laid {
        CSimpleAnim* animation;
        float progress;
        /// It waits for its start and stands at its first numbers.
        bool isHeld;
    };

    using AnimationList = TSList<SIMPLEANIMNODE, TSGetLink<SIMPLEANIMNODE>>;

    bool ChangesTheSame(const CSimpleAnim& one, const CSimpleAnim& other) {
        return one.m_targeted->target == other.m_targeted->target && one.m_targeted->change.property == other.m_targeted->change.property;
    }

    /**
     * Lays at their start those of an order that wait and are held there: on each target the first one to start, and none
     * where another of the order has begun.
     *
     * @param first  where the order begins in `laid`
     */
    void AddHeld(const AnimationList& list, std::vector<Laid>& laid, std::ptrdiff_t first) {
        const auto begun = static_cast<std::ptrdiff_t>(laid.size());

        for (SIMPLEANIMNODE* node = list.Head(); node; node = list.Next(node)) {
            CSimpleAnim& animation = *node->m_anim;

            if (!animation.m_targeted || !animation.m_targeted->change.isHeldAtStart || !IsInOrder(animation) || !IsWaiting(animation)) {
                continue;
            }

            const auto same = std::find_if(laid.begin() + first, laid.end(), [&](const Laid& one) { return ChangesTheSame(*one.animation, animation); });

            if (same == laid.end()) {
                laid.push_back({ &animation, 0.0f, true });
            } else if (same - laid.begin() >= begun && animation.m_startDelay < same->animation->m_startDelay) {
                same->animation = &animation;
            }
        }
    }

    /** The changed animations that hold now, those that began last at the end: what the stock ones are added in, by order and then by delay. */
    void AddLaid(CSimpleAnimGroup& group, std::vector<Laid>& laid) {
        const bool isReversed = group.m_loopState == ANIM_LOOPSTATE_REVERSE;
        const auto count = static_cast<int32_t>(group.m_animLists.Count());
        // A group that is over stands past its last order, or before its first one.
        const int32_t current = isReversed ? std::max(group.m_currentOrder, 0) : group.m_currentOrder;

        for (int32_t order = 0; order <= current && order < count; order++) {
            const auto* list = group.m_animLists[order];
            const auto first = static_cast<std::ptrdiff_t>(laid.size());
            bool hasHeld = false;

            for (SIMPLEANIMNODE* node = list->Head(); node; node = list->Next(node)) {
                CSimpleAnim& animation = *node->m_anim;

                if (!animation.m_targeted) {
                    continue;
                }

                if (order < current) {
                    laid.push_back({ &animation, 1.0f, false });
                } else if (IsWaiting(animation)) {
                    hasHeld = hasHeld || animation.m_targeted->change.isHeldAtStart;
                } else if (IsInOrder(animation)) {
                    laid.push_back({ &animation, ProgressOf(animation), false });
                }
            }

            if (hasHeld) {
                AddHeld(*list, laid, first);
            }

            std::ranges::stable_sort(laid.begin() + first, laid.end(), {}, [](const Laid& one) { return one.animation->m_startDelay; });
        }
    }

    /** One that waits holds nothing while the same is changed by one that has begun in another group. */
    bool GivesWay(const Laid& held, const std::vector<Laid>& laid) {
        return held.isHeld && std::ranges::any_of(laid, [&](const Laid& one) { return !one.isHeld && one.animation->m_group != held.animation->m_group && ChangesTheSame(*one.animation, *held.animation); });
    }

    void Attach(CSimpleAnim& animation, CScriptRegion* region) {
        animation.m_targeted->target = region;

        if (!region) {
            return;
        }

        if (!region->m_animated) {
            region->m_animated = std::make_unique<AnimatedTarget>();
        }

        region->m_animated->animations.push_back(&animation);
    }

    /** The next update shows the whole picture again. */
    void DropCell(const CSimpleAnim& animation) {
        CScriptRegion* region = animation.m_targeted ? animation.m_targeted->target : nullptr;

        if (region && region->m_animated->keeper == &animation) {
            region->DropKeptCell();
        }
    }

    void DropCells(CSimpleAnimGroup& group) {
        for (CSimpleAnim* animation = group.m_animations.Head(); animation; animation = group.m_animations.Next(animation)) {
            DropCell(*animation);
        }
    }

    void DropUnused(CScriptRegion& region) {
        if (region.m_animated && region.m_animated->animations.empty() && !region.m_animated->isActive) {
            region.m_animated.reset();
        }
    }

    void Detach(CSimpleAnim& animation) {
        DropCell(animation);
        CScriptRegion* region = std::exchange(animation.m_targeted->target, nullptr);

        if (region) {
            std::erase(region->m_animated->animations, &animation);
            // A look it left is taken away by the next update.
            DropUnused(*region);
        }
    }

    void KeepCells(const std::vector<Laid>& laid) {
        for (const auto& [animation, progress, isHeld] : laid) {
            const auto& [change, region, isOfGroup] = *animation->m_targeted;

            if (!region || change.property != AnimatedProperty::Frames) {
                continue;
            }

            AnimatedLook look;
            look.Lay(change, progress);
            AnimatedTarget& target = *region->m_animated;
            target.keptCell = look.cell;
            target.keeper = animation;

            // The group began and ended within one update.
            if (!target.isActive) {
                target.isActive = true;
                s_looks.push_back(region);
            }
        }
    }

    void KeepAlphas(CSimpleAnimGroup& group, const std::vector<Laid>& laid) {
        struct Kept {
            CScriptRegion* region;
            AnimatedLook::Numbers alpha;
            uint8_t own;
        };

        std::vector<Kept> kept;
        const bool hasStock = group.HasAnimOfType(CSimpleAlphaAnim::GetObjectType());

        // What the stock ones added is in the region already.
        if (hasStock) {
            kept.push_back({ group.m_region, {}, group.m_region->OwnAlpha(true) });
        }

        for (const auto& [animation, progress, isHeld] : laid) {
            const auto& [change, target, isOfGroup] = *animation->m_targeted;

            if (!target || change.property != AnimatedProperty::Alpha) {
                continue;
            }

            auto found = std::ranges::find(kept, target, &Kept::region);

            if (found == kept.end()) {
                found = kept.insert(found, { target, {}, target->OwnAlpha(false) });
            }

            AnimatedLook look;
            look.alpha = found->alpha;
            look.Lay(change, progress);
            found->alpha = look.alpha;
        }

        for (const auto& [region, alpha, own] : kept) {
            region->KeepAlpha(AlphaByte(alpha.Of(0, static_cast<float>(own) / 255.0f)));
        }
    }

    CScriptRegion* RegionOfGroup(const CSimpleAnim& animation) {
        CScriptRegion* region = animation.m_group ? animation.m_group->m_region : nullptr;
        return region && TargetedAnimations::HasProperty(*region, animation.m_targeted->change.property) ? region : nullptr;
    }

    void CountOne(CSimpleAnimGroup& group) {
        if (!group.m_targetedCount++ && group.m_loopState != ANIM_LOOPSTATE_NONE) {
            TargetedAnimations::GroupBegins(group);
        }
    }

    void CountOneLess(CSimpleAnimGroup& group) {
        if (!--group.m_targetedCount) {
            std::erase(s_playing, &group);
        }
    }

    /** The region of a group keeps its alpha while a stock alpha animation plays: that begins or ends with what the animation does. */
    class AlphaWatch {
        public:
        explicit AlphaWatch(CSimpleAnimGroup* group) : m_group(group), m_had(group && group->HasAnimOfType(CSimpleAlphaAnim::GetObjectType())) {}
        AlphaWatch(const AlphaWatch&) = delete;
        AlphaWatch& operator=(const AlphaWatch&) = delete;

        ~AlphaWatch() {
            if (!m_group || m_group->m_loopState == ANIM_LOOPSTATE_NONE) {
                return;
            }

            const bool has = m_group->HasAnimOfType(CSimpleAlphaAnim::GetObjectType());

            if (has && !m_had) {
                m_group->m_region->AnimActivated(m_group, 0, 1);
            } else if (!has && m_had) {
                m_group->m_region->AnimDeactivated(m_group, 0);
            }
        }

        private:
        CSimpleAnimGroup* m_group;
        bool m_had;
    };
}

bool TargetedAnimations::HasProperty(CScriptRegion& region, AnimatedProperty property) {
    if (region.IsA(CSimpleTexture::GetObjectType())) {
        return true;
    }

    if (region.IsA(CSimpleFontString::GetObjectType())) {
        return property == AnimatedProperty::Alpha || property == AnimatedProperty::Move || property == AnimatedProperty::Colour;
    }

    const bool isOfFrames = property == AnimatedProperty::Alpha || property == AnimatedProperty::Scale || property == AnimatedProperty::Move || property == AnimatedProperty::Turn;
    return isOfFrames && region.IsA(CSimpleFrame::GetObjectType());
}

void TargetedAnimations::Change(CSimpleAnim& animation, const AnimationChange& change, CScriptRegion* target) {
    const AlphaWatch watch(animation.m_group);

    if (animation.m_targeted) {
        Detach(animation);
    } else {
        animation.m_targeted = std::make_unique<TargetedAnimation>();

        if (animation.m_group) {
            CountOne(*animation.m_group);
        }
    }

    animation.m_targeted->change = change;
    animation.m_targeted->isOfGroup = !target;
    Attach(animation, target ? target : RegionOfGroup(animation));
}

void TargetedAnimations::GiveBack(CSimpleAnim& animation) {
    if (!animation.m_targeted) {
        return;
    }

    const AlphaWatch watch(animation.m_group);
    AnimationDies(animation);
    animation.m_targeted.reset();
}

void TargetedAnimations::SetGroupEnd(CSimpleAnimGroup& group, uint32_t end) {
    group.m_end = end;

    if (!(end & KEEP_FRAMES)) {
        DropCells(group);
    }
}

void TargetedAnimations::GiveBackGroups(CScriptRegion& region) {
    if (!region.m_animGroups) {
        return;
    }

    for (CSimpleAnimGroup* group = region.m_animGroups->Head(); group; group = region.m_animGroups->Next(group)) {
        SetGroupEnd(*group, 0);

        for (CSimpleAnim* animation = group->m_animations.Head(); animation; animation = group->m_animations.Next(animation)) {
            GiveBack(*animation);
        }
    }
}

void TargetedAnimations::Update() {
    if (s_playing.empty() && s_looks.empty()) {
        return;
    }

    // Kept between two updates for their memory only.
    static std::vector<Laid> s_laid;
    static std::vector<CScriptRegion*> s_changed;
    s_laid.clear();
    s_changed.clear();

    for (CScriptRegion* region : s_looks) {
        AnimatedTarget& target = *region->m_animated;
        std::swap(target.look, target.last);
        target.look.Clear();
        target.wasActive = true;
        target.isActive = false;
        s_changed.push_back(region);
    }

    s_looks.clear();
    std::erase_if(s_playing, [](CSimpleAnimGroup* group) { return group->m_loopState == ANIM_LOOPSTATE_NONE; });

    for (CSimpleAnimGroup* group : s_playing) {
        if (IsPlaying(*group)) {
            AddLaid(*group, s_laid);
        }
    }

    for (const Laid& laid : s_laid) {
        const TargetedAnimation& targeted = *laid.animation->m_targeted;
        CScriptRegion* region = targeted.target;

        if (!region || GivesWay(laid, s_laid)) {
            continue;
        }

        AnimatedTarget& target = *region->m_animated;

        if (!target.isActive) {
            target.isActive = true;
            s_looks.push_back(region);

            if (!target.wasActive) {
                target.last.Clear();
                s_changed.push_back(region);
            }
        }

        target.look.Lay(targeted.change, laid.progress);
    }

    // What keeps a cell had a look before: it is among those to change.
    for (CScriptRegion* region : s_changed) {
        AnimatedTarget& target = *region->m_animated;

        if (!target.keptCell) {
            continue;
        }

        if (!target.look.cell) {
            target.look.cell = target.keptCell;
        }

        if (!target.isActive) {
            target.isActive = true;
            s_looks.push_back(region);
        }
    }

    for (CScriptRegion* region : s_changed) {
        AnimatedTarget& target = *region->m_animated;
        region->OnAnimatedLook(target.isActive != target.wasActive || target.look != target.last);
        target.wasActive = false;
        DropUnused(*region);
    }
}

void TargetedAnimations::GroupBegins(CSimpleAnimGroup& group) {
    DropCells(group);
    std::erase(s_playing, &group);
    s_playing.push_back(&group);
}

void TargetedAnimations::GroupStops(CSimpleAnimGroup& group) {
    DropCells(group);
}

void TargetedAnimations::GroupEnds(CSimpleAnimGroup& group) {
    if (!group.m_end) {
        return;
    }

    std::vector<Laid> laid;
    AddLaid(group, laid);

    if (group.m_end & KEEP_FRAMES) {
        KeepCells(laid);
    }

    if (group.m_end & KEEP_ALPHA) {
        KeepAlphas(group, laid);
    }
}

void TargetedAnimations::AnimationMoves(CSimpleAnim& animation, CSimpleAnimGroup* from) {
    if (!animation.m_targeted) {
        return;
    }

    if (from) {
        CountOneLess(*from);
    }

    CountOne(*animation.m_group);

    if (animation.m_targeted->isOfGroup) {
        Detach(animation);
        Attach(animation, RegionOfGroup(animation));
    }
}

void TargetedAnimations::AnimationDies(CSimpleAnim& animation) {
    if (!animation.m_targeted) {
        return;
    }

    Detach(animation);

    if (animation.m_group) {
        CountOneLess(*animation.m_group);
    }
}

void TargetedAnimations::RegionDies(CScriptRegion& region) {
    if (!region.m_animated) {
        return;
    }

    for (CSimpleAnim* animation : region.m_animated->animations) {
        animation->m_targeted->target = nullptr;
    }

    if (region.m_animated->isActive) {
        std::erase(s_looks, &region);
    }

    region.m_animated.reset();
}
