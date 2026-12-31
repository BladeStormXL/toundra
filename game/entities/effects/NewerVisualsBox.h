#pragma once

#include <cstdint>
#include <memory>
#include <utility>
#include <vector>
#include "engine/math/C3Vector.h"
#include "game/entities/objects/WGUID.h"
#include "game/spells/SpellDensity.h"

class CM2Model;
class CMissile;
struct AnimKitSegmentRow;
struct SpellVisualEventRow;
struct SpellVisualKitModelAttachRow;
struct SpellVisualMissileRow;
struct SpellVisualRow;

/**
 * What the newer visuals of a unit have still to do: the box of its entity for them, beside the one of its effects.
 * A unit has none while nothing waits. It points at the rows of the tables, and at no effect: those are in the list of
 * the object they are on, and a missile finds its own there by its tag. What it does hold is the path of a missile in
 * flight, with a reference to its model and its sound, and the missile a caster holds while it casts. The box
 * goes with the entity: what waited in it then never happens, the sound stops and the missile held is gone.
 */
struct RunningNewerVisuals {
    /// A start or an end put off: by the delay of an event, or by the delay of one model of a kit.
    struct Later {
        uint32_t due = 0; ///< on the clock of the frames, in milliseconds
        bool end = false;
        const SpellVisualRow* visual = nullptr; ///< null: the kit of an emote, on the unit itself
        const SpellVisualMissileRow* missile = nullptr;
        const SpellVisualEventRow* event = nullptr;
        const SpellVisualKitModelAttachRow* attach = nullptr; ///< this model alone, null: the whole kit
        SpellDensity::Played kit;                             ///< what plays for the kit of the event, for a start
        uint32_t spellId = 0;
        WOWGUID caster{};
        WOWGUID target{};
        std::vector<WOWGUID> struck; ///< all the cast reached, for the kits of a cast
        bool hasPlace = false;
        C3Vector place;
        WOWGUID transport{};
    };

    /// Whom the spell reached when a missile lands.
    struct Struck {
        WOWGUID guid{};
        bool missed = false;
        bool reflected = false; ///< missed, and sent back at the caster
        int32_t reason = 0;     ///< MISS_REASON, when it was missed
    };

    /// A missile the unit holds while it casts: it shows on the unit, and is the one that flies then.
    struct Held {
        uint32_t spellId = 0;
        const SpellVisualMissileRow* missile = nullptr; ///< the one that shows, which another may have asked for in its place
        std::shared_ptr<CM2Model> model; ///< on the model of the unit, which it leaves with the last who shares it
        bool castOver = false;           ///< the cast went: without a flight for it by the next frame, it goes
    };

    /// A missile in flight from this unit.
    struct Flight {
        uint32_t tag = 0; ///< the tag of the effect that is its model, 0: it has none
        const SpellVisualRow* visual = nullptr;
        const SpellVisualMissileRow* missile = nullptr;
        float seen = 1.0f; ///< how much of its model, 0: it flies without
        uint32_t spellId = 0;
        WOWGUID target{}; ///< whom it follows, none: it flies to a place
        C3Vector from; ///< the end at the caster, and `to` the one at the target, whichever of the two it leaves
        C3Vector to;
        uint32_t start = 0;
        uint32_t duration = 0;
        uint32_t last = 0;            ///< the frame before
        float ahead = 0.0f;           ///< what the script of its motion made it gain on that time, in milliseconds
        std::shared_ptr<CMissile> led; ///< its path and its sound, which end with the flight; none: it has neither
        std::shared_ptr<CM2Model> held; ///< the model it had while it was held, until it is shown in flight
        bool over = false;          ///< it arrived
        bool leads = false;         ///< the first missile of a set: what happens on arrival happens with it
        bool flightOfCast = false;  ///< it starts and ends what the cast shows once for its flight
        bool impactOfCast = false;  ///< its impact shows what the cast shows once for its impact
        bool impactLeft = false;    ///< of one that goes on: nobody showed that yet
        std::vector<Struck> struck; ///< on whom it has an impact
        std::vector<Struck> next;   ///< to whom it goes on from there, one after the other (SPELL_ATTR4_BOUNCY_CHAIN_MISSILES)
        bool goesOn = false;        ///< it comes from another target: `from` is where it reached that one
        uint32_t ammoDisplayId = 0; ///< the look of the ammunition of the cast, 0: none
        uint32_t ammoInventoryType = 0;
    };

    /// A channel of this unit: whom it started on and what it shows, for its end. The next cast of the spell may show another visual.
    struct Channel {
        uint32_t spellId = 0;
        WOWGUID target{};
        const SpellVisualRow* visual = nullptr;
        bool over = false; ///< it ended, and the unit is still to leave the animation it had it in
    };

    /// What the emotes of this unit show: a kit for the emote it holds, one for the emote it plays once.
    struct Emotes {
        uint32_t held = 0; ///< a SpellVisualKit row, 0: none
        uint32_t once = 0;
        uint32_t onceAnim = 0;           ///< the animation it is shown with, and ends with
        uint32_t onceUntil = 0;          ///< on the clock of the frames: it ends then at the latest
        uint32_t next = 0;               ///< the kit of an emote whose animation is asked for and does not play yet
        uint32_t nextAnim = 0;
        uint32_t nextUntil = 0;          ///< not playing by then, the animation was not let through
        const CM2Model* model = nullptr; ///< the model of the unit they were started on

        bool Nothing() const { return !this->held && !this->once && !this->next; }
        bool Shows(uint32_t kitId) const { return kitId && (this->held == kitId || this->once == kitId); }
    };

    /// A kit of animations that plays on the unit for a cast, a channel or an aura, or once: UnitAnimKits.h.
    struct Chain {
        enum Of : uint8_t { CAST, CHANNEL, AURA, ONCE };

        Of of = CAST;
        uint32_t spellId = 0;
        uint32_t kitId = 0;
        const AnimKitSegmentRow* segment = nullptr; ///< the one that plays or waits for its start; null: the kit is over
        uint32_t kitStart = 0;                      ///< the time of the frame it started in (FrameTime), in milliseconds
        uint32_t started = 0;                       ///< when the segment started, or will
        uint32_t plays = 0;                         ///< how many times it still plays its animation, when it ends with it
        uint32_t shownId = 0;                       ///< the animation the unit was last told of
        bool waits = false;                         ///< the segment starts after a delay
        bool changed = false;                       ///< the unit is still to be told
        bool over = false;                          ///< it rests on its segment, or has none left
        bool stays = false;                         ///< its round takes no time: it stays where it is
        bool seen = false;                          ///< the unit has been in the animation of the segment
        bool moved = false;                         ///< something of the round was seen, or took time
        bool gone = false;                          ///< what asked for it ended, and the unit is still to leave it
        // Of a chain that is played once (ONCE).
        bool keeps = false;                         ///< the animation of a cast that went (Units::PlayAnimationOfVisual)
        bool paused = false;                        ///< the segment waits for the end of a swing of the unit, and the times of the kit with it
        uint32_t pausedAt = 0;                      ///< up to when the times were put off for it
        int32_t castId = 0;                         ///< the cast the unit is in, 0: none; another one takes the place of the kit
        uint8_t castCount = 0;
        uint32_t met = 0;                           ///< what the unit did when the segment asked for nothing or was not let through
        int32_t swing = 0;                          ///< the swing that waited then
        std::vector<std::pair<uint32_t, uint32_t>> starts; ///< the place of each segment that started, and when
    };

    std::vector<Later> later;
    std::vector<Held> held;
    std::vector<Flight> flights;
    std::vector<Channel> channels;
    std::vector<Chain> chains;
    Emotes emotes;

    bool HoldsNone() const {
        return this->later.empty() && this->held.empty() && this->flights.empty() && this->channels.empty() && this->chains.empty() && this->emotes.Nothing();
    }
};
