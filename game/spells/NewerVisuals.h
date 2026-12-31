#pragma once

#include <cstdint>
#include <string>
#include <vector>
#include "engine/math/C3Vector.h"
#include "game/entities/effects/NewerVisualsBox.h"
#include "game/entities/objects/WGUID.h"

class CGObject_C;
class Unit;
class SpellRec;
struct AskedAnim;
struct SpellVisualRow;
struct SpellVisualMissileRow;
enum MISS_REASON : int32_t;

/**
 * The visuals of spells of the newer tables, played from their own rows.
 *
 * A newer visual is a list of events. An event starts a kit at a moment of the spell (the start of the cast, the
 * cast, the flight of a missile, the impact, the aura, the channel, an area) on the caster, on the target or at a
 * place, and names the moment that ends it. A kit is a list of effects: a model put on the body, a sound, an
 * animation of the unit, a shake of the camera (game/world/camera/CameraEffects.h), an effect on the surface of the unit (MaterialEffects.h). The missiles of a visual are the rows of its set. Each is read where it is played, from the
 * row itself: no 3.3.5 record is made, asked or changed, and a visual the newer table does not have stays a 3.3.5
 * visual, played whole by the code written for it. `Plays` is the one place where the choice between the two is made. A spell may
 * have several newer ones: ChosenVisuals.h says which one a cast shows.
 *
 * A model of a kit is an effect in the list of the object it is on, as the models of 3.3.5 kits are, and it keeps the
 * rows it came from. What has to happen later (a start after a delay, the flight of a missile) waits in a box of the
 * entity of the object and goes with it.
 *
 * The end of an effect. An effect an event started ends, whichever comes first:
 *  - at the moment the event names as its end;
 *  - when the event names no such moment, or names "one shot": at the end of its own animation or sound. A looped
 *    sound has no such end: it ends at the moment that closes the one that started it (the end of the cast for the
 *    start of the cast, of the aura, of the channel, of the area, of the flight), and is not played when nothing
 *    closes its start;
 *  - when the cast fails, for all that the start of the cast started;
 *  - with the object that holds it, and when the client clears the effects of the spell on it, as it does for any
 *    effect.
 * `Ends`, in NewerVisuals.cpp, is that rule.
 *
 * On whom, and how often. A row for the caster at the impact or for an aura is the one of the caster who is himself hit
 * or himself bears the aura; everyone else has the row for the target. When a visual has no other row for its impact
 * than one for the caster, it shows on him, once for the cast. A row at a place shows once for the cast, whatever the
 * number of people hit. An aura shows once on its bearer, whoever gave it, for as long as one of them lasts. What a
 * channel shows is on the one who channels. `Concerns` and `TargetTypeOf`, in NewerVisuals.cpp, are that rule.
 *
 * A missile. Its model is a file, or what the caster has: the weapon of a hand, the ranged one, the ammunition of the
 * cast; a caster who has none throws nothing, and the spell still arrives. A visual may show it on the caster from the
 * start of the cast (SpellVisualRow::FLAG_HOLDS_MISSILE): the same model flies then. It flies straight, or on the path
 * of its motion (MissileMotions.h), whose script may also turn it, size it, change its speed and ask for several, and
 * over the ground when its row asks for it: at a height, down slopes no faster than it drops, then to its target. The
 * sound of a missile, of each one when there are several, flies with it and lasts as long as its flight: it goes round
 * whether or not its kit says so. The path and that sound are those of the 3.3.5 missiles (CMissile).
 *
 * Where a missile leaves and lands is an attachment, or what a positioner says when it is read (Positioners.h) and the model has the
 * attachments it names. A row may have it fly from the target to the caster. Of a spell whose missiles bounce, as the 3.3.5 ones
 * do, one goes to the first target, and on from each to the next, whose impact comes when it is reached.
 *
 * A chain or a beam goes from the caster to others: NewerChains.h. One for an aura is of who gave the aura, and ends
 * with his: a unit that bears the same aura of two casters is tied to both.
 *
 * Models that come down over an area, as the arrows of a volley, are over the circle the spell reaches: AreaModels.h. A kit on a unit has
 * no such place, and leaves them out.
 *
 * What the player asks to see less of. When a kit or a missile starts, SpellDensity.h says whether it shows whole, less visible, not at all, or
 * whether another one plays in its place. What is not shown still sounds, moves its unit and arrives.
 *
 * What the tables ask and the client cannot do is left out, counted by reason and named once in the console: the
 * types of effect whose table the data does not have, a model or a sound that is not there, a place the model of the
 * unit lacks. The rest of the kit plays.
 *
 * An animation of a kit is a row that names two of them, one that is played once at the start of a cast or of a channel
 * and one that is held after it, or a kit of animations in place of both. For a cast, a channel or an aura the segments of a
 * kit play one after the other, each to its end, and the one that lasts as long as the kit is held: UnitAnimKits.h. What
 * follows that one is played once when the cast, the channel or the aura is over, if the unit had come to it. What is played
 * once has the first segment alone. A segment has a speed, below 0 to run backwards, 0 to stand still in a pose. `AskedBy`, in
 * NewerVisuals.cpp, is that rule. The one held for a cast or a
 * channel comes before the one of an aura, and all of them after a fall, a swim or a run, which leave them the upper body. An
 * aura whose animation is of the whole body, which the bones of its kit say (`UnitAnimKits::AskedOf`), comes before all but a death.
 */
namespace NewerVisuals {

/// Why something a newer visual asks for shows nothing.
enum Reason : uint32_t {
    REASON_TARGET_KIND,      ///< an event on a kind of target that is not known
    REASON_NO_OBJECT,        ///< the object the event is on is not there
    REASON_KIT_MISSING,      ///< the kit of an event has no row
    REASON_KIT_EMPTY,        ///< a kit without any effect
    REASON_EFFECT_TABLE,     ///< a type of effect whose table the data does not have
    REASON_EFFECT_TYPE,      ///< a type of effect that is not known
    REASON_ROW_MISSING,      ///< an effect names a row its table does not have
    REASON_MODEL_KIND,       ///< the model of an item, of a look of creature or of what the caster has cannot be made
    REASON_MODEL_MISSING,    ///< the file of a model is not in the data
    REASON_ATTACHMENT,       ///< the model of the object has no such attachment
    REASON_SOUND_MISSING,    ///< the sounds of the data have no such sound, or it has no file
    REASON_SOUND_NO_END,     ///< a looped sound that nothing would end
    REASON_ANIMATION,        ///< an animation the client does not have
    REASON_ANIMATION_KIT,    ///< a kit of animations the data does not have
    REASON_ANIMATION_NEXT,   ///< an animation after another of its kit whose end is not known
    REASON_ANIMATION_BONES,  ///< the bones a kit of animations moves: the animation says whether it takes the legs
    REASON_ANIMATION_BESIDE, ///< an animation of a kit that starts by itself: one plays at a time, those that follow one another
    REASON_ANIMATION_POSE,   ///< a pose played once, whose end is not known: its animation is played
    REASON_PROCEDURE,        ///< a procedure of a kind the client does not play for a newer kit, at a place, or that nothing would end
    REASON_CHAIN,            ///< a chain with nobody and no place to go to, or without a file
    REASON_CAMERA,           ///< a part of an effect of the camera whose numbers are not understood: CameraEffects.h
    REASON_MISSILE_MODEL,    ///< a missile without a model that can be shown, or of a weapon its caster does not have
    REASON_SURFACE,          ///< an effect on the surface of a model at a place, that nothing would end, or without its pictures
    NUM_REASONS
};

/// What was played and what was left out since the start of the program.
struct Counts {
    uint32_t events = 0;     ///< event rows whose kit was started
    uint32_t models = 0;
    uint32_t sounds = 0;
    uint32_t animations = 0;
    uint32_t shakes = 0;     ///< parts of effects of the camera
    uint32_t procedures = 0;
    uint32_t surfaces = 0;   ///< effects on the surface of a model: MaterialEffects.h
    uint32_t chains = 0;     ///< by a procedure or by a beam
    uint32_t rains = 0;      ///< models that come down over an area: AreaModels.h
    uint32_t missiles = 0;
    uint32_t ended = 0;      ///< effects ended by a moment
    uint32_t later = 0;      ///< starts and ends put off by a delay
    uint32_t leftOut[NUM_REASONS] = {};
    /// Played, but not all the rows ask: a model placed without its positioner, a missile flown without its motion.
    uint32_t withoutPositioner = 0;
    uint32_t withoutMotion = 0;
};

const char* ReasonName(Reason reason);
const Counts& Counted();
/// The counts as lines of text, one for each number that is not 0.
std::string Describe();

/** The newer visual of this id, null when the newer table does not have it. */
const SpellVisualRow* Find(int32_t visualId);
/** Whether the spell is played from the newer tables: they have a visual it names. Else it is played by its 3.3.5 visual. */
bool Plays(const SpellRec* spell);
/** The one newer visual the spell names by itself, without those it chooses from; null when the newer table does not have it. */
const SpellVisualRow* Of(const SpellRec* spell);
/** Whether the player asks for less blood and the spell has a visual for that. */
bool ShowsLessBlood(const SpellRec& spell);

/// One moment of a spell, for Start and End.
struct Moment {
    const SpellVisualRow* visual = nullptr;
    uint32_t spellId = 0;
    uint32_t event = 0;        ///< SpellVisualEventRow::Event
    WOWGUID caster{};
    WOWGUID target{};
    const SpellVisualMissileRow* missile = nullptr; ///< for an impact: the missile that landed, null without one
    std::vector<WOWGUID> struck; ///< for a cast: all it reached, in their order
    bool hasPlace = false;
    C3Vector place;
    WOWGUID transport{};
    bool failed = false;       ///< for End: the cast failed
    bool ofCast = true;        ///< for Start: what the cast shows once is part of it, false after the first target
    bool ofEmote = false;      ///< the kit of an emote, without a visual
    bool auraComes = false;    ///< for Start: the unit gets the aura now, it did not come into sight with it
};

/** Starts the kits of the events of the visual that start at this moment. */
void Start(const Moment& moment);
/** Ends what the rule of the end says this moment ends. */
void End(const Moment& moment);

// ---- The moments of the client.

void PrecastStart(Unit caster, const SpellRec* spell, WOWGUID target);
void PrecastEnd(Unit caster, int32_t spellId, WOWGUID target, bool failed);

/// What the cast of a spell hit and missed, for Go.
struct GoTargets {
    const WOWGUID* hits = nullptr;
    uint32_t hitCount = 0;
    const WOWGUID* misses = nullptr;
    const MISS_REASON* missReasons = nullptr;    ///< one for each miss
    const MISS_REASON* reflectResults = nullptr; ///< one for each miss
    uint32_t missCount = 0;
    bool missesFirst = false; ///< the misses come before the hits
    bool hasPlace = false;
    C3Vector place;
    WOWGUID transport{};
    uint32_t ammoDisplayId = 0; ///< the look of the ammunition the cast used, 0: none
    uint32_t ammoInventoryType = 0;
};

/** The cast went: the kits of the cast, the missiles, and the impact at once when the spell has no speed. */
void Go(Unit caster, const SpellRec* spell, const GoTargets& targets);
/** @param comes  the unit gets the aura now: what it had when it came into sight is held without what opens it */
void AuraStart(Unit unit, const SpellRec* spell, WOWGUID caster, bool comes);
/** @param last  the unit has no other aura of this spell: what the aura shows ends */
void AuraEnd(Unit unit, const SpellRec* spell, WOWGUID caster, bool last);
void ChannelStart(Unit caster, const SpellRec* spell, WOWGUID target);
void ChannelEnd(Unit caster, int32_t spellId);
/**
 * An area begins. Its object updates no effect itself and may be without any model: its effects are among those no
 * object holds, and know the area as their starter.
 */
void AreaStart(CGObject_C* area, const SpellRec* spell);
/** The area leaves, for good or out of sight: what it started ends, each model with its own end when it has one. */
void AreaEnd(CGObject_C* area);
/**
 * The animation a unit holds now while it casts or channels a spell of a newer visual: of a kit whose segments follow one another,
 * the one it has come to.
 *
 * @param casting   true for the cast, false for the channel
 * @return          false when the visual asks for none
 */
bool CastingAnim(Unit unit, const SpellRec* spell, bool casting, AskedAnim* anim);
/** The animation the unit plays once before that one, or alone when the visual asks for no other; false when none. */
bool OpeningAnim(Unit unit, const SpellRec* spell, bool casting, AskedAnim* anim);
/**
 * The animation the unit holds for its auras of newer visuals: read from the auras it shows now, so that it comes with
 * the unit and goes with the aura. When several ask for one, the aura in the last place of the unit's list has it.
 * Until the end of the one that opens it (UnitAnimation::m_openingAura), that one.
 *
 * @return          false when no aura asks for one
 */
bool AuraAnim(Unit unit, AskedAnim* anim);
/**
 * The cast or the channel that held the unit is over: its kit closes when it says how, and the unit leaves what it still plays
 * of it.
 */
void EndHeld(Unit unit, const SpellRec* spell, bool casting);
/** An animation of the unit reached its end: a kit whose segment ends with it goes on. */
void AnimEnded(Unit unit, uint32_t sequenceId);
/** Whether the cast, the channel or an aura of the unit asks for this animation of its model, to open or to hold. */
bool Asks(Unit unit, uint32_t sequenceId);

/**
 * The kits of the emotes of a unit. A kit an emote names is no spell: it is shown on the unit itself, its models and its
 * looped sounds last until it is taken off, and its animation is the one of the emote (Units::ChooseEmoteAnim).
 * Units::UpdateEmoteKit says when.
 */
RunningNewerVisuals::Emotes EmotesOf(Unit unit);
/**
 * Makes the unit show these kits and no other of an emote. One that is already shown stays as it is, and is shown once
 * when both emotes name it; on another model than before, all start again.
 */
void ShowEmotes(Unit unit, const RunningNewerVisuals::Emotes& wanted);
/** The animation a kit asks its unit to hold; false when it asks for none the client has. */
bool KitAnim(uint32_t kitId, uint32_t* anim);

/** Once a frame: the starts and the ends that waited, the missiles in flight. */
void Tick();

/**
 * The object leaves the sight of the player, whole, and may return: what it still had to do is dropped. Its effects
 * are cleared by the object itself, those of its auras too: they start again when it returns with its auras.
 */
void Gone(CGObject_C* object);

// ---- For checks.

/**
 * How many effects of newer visuals the object holds now, or started when it is an area; `lasting`: only those that do
 * not end by themselves.
 */
uint32_t EffectsOn(const CGObject_C* object, bool lasting);
/** How many objects have something waiting now. */
uint32_t Waiting();

} // namespace NewerVisuals
