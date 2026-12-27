#pragma once

#include <cstdint>
#include <windows.h>
#include "game/data/records/SpellVisualKitRec.h"
#include "game/entities/units/Types.h"
#include "game/entities/units/Unit.h"
#include "game/entities/units/UnitBehaviour.h"
#include "game/entities/units/UnitState.h"
#include "game/network/Types.h"

class CDataStore;
class CM2Model;
struct EmoteRow;

struct QUESTGIVEREMOTEQUEUE {
    uint32_t m_count;
    QUESTGIVEREMOTENODE* m_nodes;
};
BOOL Packet_SMSG_STANDSTATE_UPDATE(void* param, NETMESSAGE msgId, uint32_t time, CDataStore* msg);

class CAnimKitManager {
    public:
    uint32_t unknown_0000;
    uint8_t unknown_0004[2944];
    uint32_t unknown_0B84;
};

/** An animation a newer visual of a spell asks of a unit (NewerVisuals.h), and how it is played. */
struct AskedAnim {
    /// The speed of a pose. At 0 the engine plays the first moment of an animation, whatever the time it is told: so slow that
    /// a minute is six milliseconds of the animation, it stays where it was put.
    static constexpr float POSE = 0.0001f;

    uint32_t id = 0;     ///< an AnimationData row; 0: none
    float speed = 1.0f;  ///< below 0: backwards
    uint32_t time = 0;   ///< where in the animation it starts, in milliseconds
    bool whole = false;  ///< it takes the legs of who runs too

    bool operator==(const AskedAnim&) const = default;
};

/** Which animation a unit plays: standing, going, fighting, falling, dying, an emote. */
namespace Units {
    BOOL CanPlayEmote(Unit unit, const EmoteRow& emote, int32_t targeted, int32_t* standUp);

    inline UNITSTANDSTATE GetClientStandState(Unit unit) {
        return unit.Behaviour().m_getClientStandState(*unit);
    }
    BOOL ChooseRangedLoadAnim(Unit unit, uint32_t selectionMask, uint32_t* anim);
    bool IsStandStateSplitBody(Unit unit);
    BOOL ChooseSpecialIdleAnim(Unit unit, uint32_t selectionMask, uint32_t* anim);
    BOOL ChooseEmoteAnim(Unit unit, uint32_t selectionMask, uint32_t* anim);
    int32_t FindDefaultAnimForTier(Unit unit, int32_t tier, uint32_t* anim);
    int32_t OverrideAnimForFlying(Unit unit, uint32_t* anim);
    BOOL ChooseMovementAnim(Unit unit, uint32_t selectionMask, uint32_t* anim);
    bool AnimSuppressesMovement(Unit unit);
    BOOL ChooseSubmergeAnim(Unit unit, uint32_t selectionMask, uint32_t* anim);
    BOOL ChooseFallAnim(Unit unit, uint32_t* anim);
    void ChooseDefaultAnim(Unit unit, uint32_t& anim, BOOL force);
    void SetEmoteQueue(Unit unit, const QUESTGIVEREMOTENODE* list, uint32_t num);
    void PlayEmotes(Unit unit, const QUESTGIVEREMOTEQUEUE& emotes);
    BOOL ChooseLootAnim(Unit unit, uint32_t selectionMask, uint32_t* animId);
    void SetAnimType(Unit unit, uint8_t animTier);
    void RequestTalkEmote(Unit unit, TALKANIMATION index);
    void UpdateClientStandState(Unit unit, UNITSTANDSTATE standState);
    BOOL CanPlayTurnAnim(Unit unit);
    BOOL CanPlayEmoteAnim(Unit unit);
    void PlayFallLandAnimation(Unit unit, uint32_t oldFlags, int32_t jumping);
    BOOL ChooseDeathAnim(Unit unit, uint32_t selectionMask, uint32_t* anim, uint32_t* playbackFlags);
    /** @param asked  gets how a newer visual asks for the animation, when it is one that asks; here and below. May be null. */
    BOOL ChooseSpellVisualKitAnim(Unit unit, uint32_t selectionMask, uint32_t* anim, uint32_t* playbackFlags, AskedAnim* asked);
    /** What an aura of a newer visual holds the unit in (NewerVisuals::AuraAnim): after a cast and a channel, before a fight. */
    BOOL ChooseAuraAnim(Unit unit, uint32_t selectionMask, uint32_t* anim, AskedAnim* asked);
    /**
     * Whether an aura holds the upper body of a unit whose legs go or swim, as the loop of a cast does. Not a cast, not on
     * a mount, and only an animation that leaves the legs (AskedAnim::whole).
     */
    bool AuraHoldsTorso(Unit unit, AskedAnim* asked);
    /**
     * Whether an aura holds the whole body: an animation that takes the legs too, that the model has. It then takes the place
     * of all the unit would play but its death, its run, its casts and its swings too, as the state of a 3.3.5 visual does
     * (ApplyAttachmentAnimOverride). Not on a mount.
     */
    bool AuraHoldsBody(Unit unit, AskedAnim* asked);
    /**
     * Whether the model of the unit is read and has the animation, or another to play in its place. Not when all that is left
     * in its place is to stand.
     */
    bool ModelHasAnim(Unit unit, uint32_t anim);
    /** An aura came: the unit takes up what it holds it in, or does at the end of the cast it plays. */
    void UpdateAuraAnimation(Unit unit);
    /** The aura or the channel that held the unit in this animation is gone: where it still plays, the unit chooses again. */
    void EndHeldAnimation(Unit unit, uint32_t anim);
    BOOL ChooseCombatAnim(Unit unit, uint32_t selectionMask, uint32_t* anim, uint32_t* playbackFlags);
    BOOL ChooseShuffleAnim(Unit unit, uint32_t selectionMask, uint32_t* anim);
    BOOL ChooseStandStateAnim(Unit unit, uint32_t selectionMask, uint32_t* anim);
    BOOL HasAnim466(Unit unit);
    int32_t GetSpellVisualKitAnim(Unit unit, uint32_t* anim, SpellVisualKitRec::KIT_FLAGS* kitFlags, AskedAnim* asked);
    uint32_t ResolveAnimForModel(Unit unit, uint32_t animId, CM2Model* model);
    void PlayDeathAnimation(Unit unit, BOOL force);
    void UpdateBaseAnimation(Unit unit, uint32_t playbackFlags, int32_t flags);
    void PlayEmoteAnimation(Unit unit, uint32_t emote);
    void ProcessEmoteQueue(Unit unit);
    /** @param asked  gets how a newer visual asks for the animation; its id stays 0 when none does. May be null. */
    uint32_t ChooseAnimation(Unit unit, uint32_t selectionMask, uint32_t* playbackFlags, BOOL* usedDefault, AskedAnim* asked = nullptr);
    /** @param asked  how a newer visual asks for this animation; null for all others */
    void PlayBaseAnimation(Unit unit, uint32_t animId, int32_t playbackFlags, const AskedAnim* asked = nullptr);
    void CacheEmoteRecords();
    /** Shows what the emote played now names with it, for as long as it plays. Once its animation is started. */
    void ShowEmoteKitOnce(Unit unit, const EmoteRow& emote);
    /** Once a frame: starts and takes off what the emotes of the unit show. */
    void UpdateEmoteKit(Unit unit);
}
