#include "game/extensions/Common.h"
#include <algorithm>
#include <cstring>
#include <iterator>
#include <vector>
#include "engine/console/ConsoleVar.h"
#include "engine/models/M2Model.h"
#include "engine/platform/TimeManager.h"
#include "game/app/LoadingScreen.h"
#include "game/data/Tables.h"
#include "game/data/db2/AnimationRows.h"
#include "game/data/db2/Animations.h"
#include "game/data/records/SpellVisualKitRec.h"
#include "game/entities/manager/ObjectMgrClient.h"
#include "game/entities/movement/Movement.h"
#include "game/entities/objects/Object_C.h"
#include "game/entities/objects/Types.h"
#include "game/entities/players/PlayerSpells.h"
#include "game/entities/units/Types.h"
#include "game/entities/units/Unit.h"
#include "game/entities/units/UnitAnimation.h"
#include "game/entities/units/UnitAnimationKinds.h"
#include "game/entities/units/UnitBehaviour.h"
#include "game/entities/units/UnitFight.h"
#include "game/entities/units/UnitFrame.h"
#include "game/entities/units/UnitKeyBones.h"
#include "game/entities/units/UnitMount.h"
#include "game/entities/units/UnitNamePlate.h"
#include "game/entities/units/UnitReplacedAnims.h"
#include "game/entities/units/UnitState.h"
#include "game/entities/units/Units.h"
#include "game/entities/vehicles/VehiclePassenger_C.h"
#include "game/entities/vehicles/Vehicle_C.h"
#include "game/ui/chat/ChatFrame.h"
#include "game/ui/framework/GameUI.h"
#include "game/ui/framework/WorldFrame.h"

// The table "speaker": a character speaks, gestures, plays an animation, shows an effect, for this player alone. The functions of the client
// that do it refuse in silence: here each reason is looked for first, and told.

namespace ExtensionTables {
    bool g_speaks;

    static constexpr int DONE = 1;
    static constexpr int NOT_SERVED = 0;
    // The last animation 3.3.5 has.
    static constexpr uint32_t LAST_STOCK_ANIM = ANIM_FLY_CARRIED_2H;
    static constexpr uint32_t KIT_WINDOW_MS = 1000;
    // What the body does that the client does not cut.
    static constexpr uint32_t UNCUT_MARKS = UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_LIFT_OFF_OR_LAND | UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_KNOCKDOWN | UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_ANIM_TIER_TRANSITION | UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_FULL_BODY_ACTION;

    // By EXT_BUBBLE_SAY to EXT_BUBBLE_MONSTER_YELL.
    static constexpr int32_t BUBBLES[] = { CHAT_MSG_SAY, CHAT_MSG_YELL, CHAT_MSG_PARTY, CHAT_MSG_MONSTER_SAY, CHAT_MSG_MONSTER_YELL };
    static_assert(std::size(BUBBLES) == EXT_BUBBLE_MONSTER_YELL);

    // By EXT_GESTURE_TALK to EXT_GESTURE_SHOUT.
    static constexpr TALKANIMATION GESTURES[] = { TALKANIM_TALK, TALKANIM_QUESTION, TALKANIM_EXCLAMATION, TALKANIM_SHOUT };
    static_assert(std::size(GESTURES) == EXT_GESTURE_SHOUT);

    // ---- What was asked for

    // The last animation a unit was asked for, one a unit. It is dropped once it is seen that it plays no more.
    struct Asked {
        WOWGUID unit;
        uint32_t animation = 0;
        uint32_t played = INVALID_ANIMATION; // what the model has for it, or for what the client went on with at its end
        bool isPlay = false;                 // by `play`: given back when the interface goes
    };

    struct KitShown {
        WOWGUID unit;
        uint32_t time = 0;
    };

    static std::vector<Asked> s_asked;
    static std::vector<KitShown> s_kits;
    // The unit a function of the table acts on now.
    static WOWGUID s_called;

    static void Refresh() {
        g_speaks = !s_asked.empty() || s_called.m_guid;
    }

    // While one lives, a function of the table acts on the unit.
    class Call {
        const WOWGUID m_outer = s_called;

        public:
        explicit Call(Unit unit) {
            s_called = unit.Guid();
            Refresh();
        }

        ~Call() {
            s_called = this->m_outer;
            Refresh();
        }

        Call(const Call&) = delete;
        Call& operator=(const Call&) = delete;
    };

    static bool IsLoaded(Unit unit) {
        return unit->m_worldModel && unit->m_worldModel->IsLoaded(0, 0);
    }

    static bool IsFormOf(CM2Model* model, uint32_t playing, uint32_t played) {
        return playing != INVALID_ANIMATION && (playing == played || playing == model->ResolveSequenceFallback(played));
    }

    static bool HasOnBone(CM2Model* model, uint32_t bone, uint32_t played) {
        return IsFormOf(model, model->GetBoneSequenceId(bone), played);
    }

    static bool HasOnTorso(Unit unit, uint32_t played) {
        const int32_t split = unit.State().m_animation.m_splitBone;
        return split != -1 && HasOnBone(unit->m_worldModel, split, played);
    }

    // The unit plays it, on its torso or on its body, or waits for its file.
    static bool IsPlayed(const Asked& asked) {
        const Unit unit = Unit::Find(asked.unit);
        return unit && IsLoaded(unit) && (HasOnTorso(unit, asked.played) || HasOnBone(unit->m_worldModel, M2_KEY_BONE_NONE, asked.played) || Units::IsAnimWaiting(unit, asked.played));
    }

    static void DropEnded() {
        std::erase_if(s_asked, [](const Asked& asked) { return !IsPlayed(asked); });
        Refresh();
    }

    // What the unit was asked for and still plays; null when it does something else by now.
    static const Asked* AskedOf(Unit unit) {
        const auto found = std::ranges::find(s_asked, unit.Guid().m_guid, [](const Asked& asked) { return asked.unit.m_guid; });

        if (found == s_asked.end()) {
            return nullptr;
        }

        if (IsPlayed(*found)) {
            return &*found;
        }

        s_asked.erase(found);
        Refresh();
        return nullptr;
    }

    static void Forget(WOWGUID unit) {
        std::erase_if(s_asked, [unit](const Asked& asked) { return asked.unit == unit; });
        Refresh();
    }

    bool SpeaksWork(const Unit& unit) {
        return IsSpeakerCallWork(unit) || AskedOf(unit);
    }

    bool IsSpeakerCallWork(const Unit& unit) {
        return s_called == unit.Guid();
    }

    // ---- Why not

    // The code of an addon runs, or something runs for it.
    static bool IsForScript() {
        return lua_tainted || lua_hostaside;
    }

    static bool IsInWorld() {
        return Unit::Find(ClntObjMgrGetActivePlayer()) && CGWorldFrame::GetActive() && !LoadingScreenDrawing();
    }

    // The unit, or why there is none.
    static int FindUnit(uint64_t guid, Unit& unit) {
        if (!IsInWorld()) {
            return EXT_REFUSED_MOMENT;
        }

        unit = Unit::Find(WOWGUID{ guid });
        return unit ? DONE : EXT_REFUSED_NO_UNIT;
    }

    // The same for one that may be made to do something.
    static int FindActor(uint64_t guid, Unit& unit) {
        const int answer = FindUnit(guid, unit);
        return answer == DONE && (unit->m_obj->m_type & TYPE_PLAYER) && !Units::IsActivePlayer(unit) ? EXT_REFUSED_PLAYER : answer;
    }

    static int FindSpeaker(uint64_t guid, Unit& unit) {
        return IsForScript() ? EXT_REFUSED_SCRIPT : FindActor(guid, unit);
    }

    static bool IsDead(Unit unit) {
        return Units::IsDeadOrAttachmentDying(unit) || Units::IsDeadOrGhost(unit) || (unit.Fields().unitDynamicFlags & UNIT_DYNAMIC_FLAGS::UNIT_DYNFLAG_DEAD);
    }

    static bool Fights(Unit unit) {
        return Units::IsInCombat(unit) || (unit.Fields().unitFieldFlags & UNIT_FLAGS::UNIT_FLAG_IN_COMBAT);
    }

    static bool IsMovedBySeat(Unit unit) {
        const CVehiclePassenger_C* const passenger = unit.State().m_vehiclePassenger;
        uint32_t ofSeat;
        return passenger && (passenger->OverridesModelAnimation() || passenger->PickHighPriorityAnimation(ANIM_SELECTION_FLAGS::ALL, &ofSeat));
    }

    static bool IsMovedAsVehicle(Unit unit) {
        return Units::GetVehicleRec(unit) && unit.State().m_vehicle->HasHighPriorityAnim();
    }

    // What the client itself has the body do and does not cut.
    static bool DoesUncut(Unit unit) {
        const uint32_t marks = unit.State().m_animation.m_animFlags;
        return unit.Fields().unitChannelSpell || (marks & (UNIT_ANIM_FLAGS::UNIT_ANIM_FLAG_CASTING | UNCUT_MARKS));
    }

    static bool IsBusy(Unit unit, uint32_t animation) {
        if (DoesUncut(unit) || unit->GetObjectModel()->m_lastAnimTime || IsMovedBySeat(unit) || IsMovedAsVehicle(unit)) {
            return true;
        }

        // The mount has the body.
        if (Units::Mount(unit).m_model && (IsFullBodyAnim(animation) || !IsUpperBodyAnim(animation))) {
            return true;
        }

        // A blow waits for the one before it.
        return IsMeleeAttackAnim(animation) && IsMeleeAttackAnim(Units::GetCurrentTorsoAnimId(unit)) && !AskedOf(unit);
    }

    static bool HasAnimation(Unit unit, uint32_t animation) {
        if (animation >= ANIM_COUNT) {
            return false;
        }

        const bool isThere = animation <= LAST_STOCK_ANIM ? Units::ModelHasAnim(unit, animation) : unit->m_worldModel->HasSequence(Units::ReplacementOf(unit, animation)) != 0;
        return isThere && !IsDeadOrDyingAnim(Units::FormOf(unit, animation));
    }

    static uint32_t Playing(Unit unit) {
        if (const Asked* const asked = AskedOf(unit)) {
            return asked->animation;
        }

        const uint32_t playing = Units::GetCurrentTorsoAnimId(unit);
        return playing != INVALID_ANIMATION ? playing : ANIM_STAND;
    }

    static bool Plays(Unit unit, uint32_t animation) {
        return Playing(unit) == animation || Units::IsPlayOf(unit, Units::GetTorsoSequenceId(unit), animation);
    }

    // The reasons `emote` and `play` share. The animation is no death.
    static int WhyNotAnimation(Unit unit, uint32_t animation) {
        if (!IsLoaded(unit) || !unit->GetObjectModel() || !unit->GetObjectModel()->IsLoaded(0, 0) || !(unit->m_modelFlags & OBJECT_MODEL_FLAGS::OBJECT_MODEL_FLAG_POST_INITED) || (unit->m_modelFlags & OBJECT_MODEL_FLAGS::OBJECT_MODEL_FLAG_POST_REENABLE_PENDING)) {
            return EXT_REFUSED_NOT_LOADED;
        }

        if (!HasAnimation(unit, animation)) {
            return EXT_REFUSED_UNKNOWN;
        }

        if (IsDead(unit)) {
            return EXT_REFUSED_DEAD;
        }

        if (Fights(unit)) {
            return EXT_REFUSED_COMBAT;
        }

        return IsBusy(unit, animation) ? EXT_REFUSED_BUSY : DONE;
    }

    // ---- What it does

    // What the model took for the animation just asked for; INVALID_ANIMATION when the body did not take it.
    static uint32_t TakenFor(Unit unit, uint32_t animation) {
        for (const uint32_t playing : { Units::GetTorsoSequenceId(unit), unit->m_worldModel->GetBoneSequenceId(M2_KEY_BONE_NONE) }) {
            if (playing != INVALID_ANIMATION && Units::IsPlayOf(unit, playing, animation)) {
                return playing;
            }
        }

        for (const StartedAnim& started : unit.State().m_animation.m_started) {
            if (started.asked == animation && Units::IsAnimWaiting(unit, started.played)) {
                return started.played;
            }
        }

        return INVALID_ANIMATION;
    }

    static void TakeOffTorso(Unit unit, uint32_t played) {
        if (HasOnTorso(unit, played)) {
            Units::UnsetKeyBoneSequence(unit, unit->m_worldModel, unit.State().m_animation.m_splitBone, TRUE, TRUE, FALSE);
        }
    }

    // The marks hold back what comes next until the end of what the client does itself. Nothing waits for what was only asked for: least
    // of all a death.
    static void LeaveNoMark(Unit unit, uint32_t animation) {
        const uint32_t behavior = GetAnimBehaviorId(animation);

        // This one is of a jump the unit does, and is not set by its animation.
        if (behavior != ANIM_JUMP_START) {
            Units::ClearAnimMarks(unit, behavior, true);
        }
    }

    static int Start(Unit unit, uint32_t animation, bool isPlay) {
        const Call call(unit);
        const Asked* const found = AskedOf(unit);
        const Asked before = found ? *found : Asked();

        // What was asked for before gives way.
        if (found) {
            TakeOffTorso(unit, before.played);
        }

        const AskedAnim asked{ .id = animation, .lasts = true };
        Units::PlayBaseAnimation(unit, animation, ANIM_PLAY_FLAGS::PLAY_NONE, &asked);
        const uint32_t played = TakenFor(unit, animation);

        if (played == INVALID_ANIMATION) {
            return EXT_REFUSED_BUSY;
        }

        LeaveNoMark(unit, animation);
        LeaveNoMark(unit, played);

        // A blow goes on above the legs of a walk, as it does in a fight: not one that was only asked for.
        if (found && played != before.played) {
            TakeOffTorso(unit, before.played);
        }

        Forget(unit.Guid());
        DropEnded();
        s_asked.push_back({ unit.Guid(), animation, played, isPlay });
        return DONE;
    }

    // What the unit does by its own state: it stands, sits, goes, plays the emote the server holds it in.
    static bool IsOfItsState(Unit unit, uint32_t animation) {
        uint32_t flags = ANIM_PLAY_FLAGS::PLAY_NONE;
        AskedAnim asked;
        return Units::ChooseAnimation(unit, ANIM_SELECTION_FLAGS::ALL, &flags, nullptr, &asked) == animation;
    }

    void SpeakerBaseEnd(const Unit& unit, CM2Model* model, uint32_t bone, uint32_t sequence) {
        const Call call(unit);
        const Asked* const found = AskedOf(unit);

        // The end of the legs of a walk under it.
        if (!found || model != unit->m_worldModel || !IsFormOf(model, sequence, found->played)) {
            Units::OnBaseAnimEnd(unit, model, bone, sequence);
            return;
        }

        Asked asked = *found;
        Units::OnBaseAnimEnd(unit, model, bone, sequence);
        const StartedAnim next = unit.State().m_animation.m_started[0];
        Forget(asked.unit);

        // Who sat down stays there or gets up, who danced dances on: until the unit does something of its own.
        if (next.asked && !IsOfItsState(unit, next.asked)) {
            asked.played = next.played;
            s_asked.push_back(asked);
        }
    }

    static int ApiBubble(uint64_t guid, uint32_t type, const char* text) {
        if (!OnMainThread()) {
            return NOT_SERVED;
        }

        if (type < EXT_BUBBLE_SAY || type > EXT_BUBBLE_MONSTER_YELL || !text || !*text || strnlen(text, EXT_BUBBLE_BYTES) == EXT_BUBBLE_BYTES) {
            return EXT_REFUSED_ARGUMENT;
        }

        Unit unit;

        if (const int answer = FindSpeaker(guid, unit); answer != DONE) {
            return answer;
        }

        const CVar* const setting = type == EXT_BUBBLE_PARTY ? g_chatBubblesPartyCVar : g_chatBubblesCVar;

        if (!setting->m_intValue) {
            return EXT_REFUSED_SETTING;
        }

        const C3Vector away = unit->GetPosition() - Unit::Find(ClntObjMgrGetActivePlayer())->GetPosition();
        const float farthest = g_chatBubbleMaxDistanceCVar->m_floatValue;

        if (away.x * away.x + away.y * away.y + away.z * away.z > farthest * farthest) {
            return EXT_REFUSED_FAR;
        }

        if (unit.State().m_namePlate) {
            return EXT_REFUSED_NAME_PLATE;
        }

        if (IsDead(unit)) {
            return EXT_REFUSED_DEAD;
        }

        if (!unit->m_worldObject) {
            return EXT_REFUSED_NOT_LOADED;
        }

        Units::ChatBubbleShow(unit, BUBBLES[type - EXT_BUBBLE_SAY], text);
        return DONE;
    }

    static int Emote(Unit unit, const EmoteRow* emote) {
        if (!emote) {
            return EXT_REFUSED_UNKNOWN;
        }

        const int32_t animation = Emotes::AnimationOf(*emote);

        if (animation < 0) {
            return EXT_REFUSED_UNKNOWN;
        }

        if (IsDeadOrDyingAnim(animation)) {
            return EXT_REFUSED_ARGUMENT;
        }

        if (const int answer = WhyNotAnimation(unit, animation); answer != DONE) {
            return answer;
        }

        const bool plays = Plays(unit, animation);

        // One that has the unit stand while it stands is only what it shows with it.
        if (plays && (animation != ANIM_STAND || !emote->visualKitId)) {
            return EXT_REFUSED_PLAYING;
        }

        const int answer = plays ? DONE : Start(unit, animation, false);

        if (answer == DONE) {
            Units::ShowEmoteKitOnce(unit, *emote);
        }

        return answer;
    }

    static int ApiGesture(uint64_t guid, uint32_t kind) {
        if (!OnMainThread()) {
            return NOT_SERVED;
        }

        if (kind < EXT_GESTURE_TALK || kind > EXT_GESTURE_SHOUT) {
            return EXT_REFUSED_ARGUMENT;
        }

        Unit unit;

        if (const int answer = FindSpeaker(guid, unit); answer != DONE) {
            return answer;
        }

        if ((unit.State().m_movement->m_flags & MOVEMENTFLAG_SWIMMING) || Units::GetClientStandState(unit) == UNIT_SLEEPING) {
            return EXT_REFUSED_STATE;
        }

        return Emote(unit, Units::TalkEmote(GESTURES[kind - EXT_GESTURE_TALK]));
    }

    static int ApiEmote(uint64_t guid, uint32_t emote) {
        if (!OnMainThread()) {
            return NOT_SERVED;
        }

        Unit unit;
        const int answer = FindSpeaker(guid, unit);
        return answer == DONE ? Emote(unit, Emotes::Find(emote)) : answer;
    }

    // Whether another unit may play one more animation of `play`.
    static bool HasPlaceFor(Unit unit) {
        DropEnded();
        return std::ranges::count_if(s_asked, [unit](const Asked& asked) { return asked.isPlay && asked.unit != unit.Guid(); }) < EXT_PLAYS_MOST;
    }

    static int ApiPlay(uint64_t guid, uint32_t animation) {
        if (!OnMainThread()) {
            return NOT_SERVED;
        }

        if (IsDeadOrDyingAnim(animation)) {
            return EXT_REFUSED_ARGUMENT;
        }

        Unit unit;
        int answer = FindSpeaker(guid, unit);

        if (answer == DONE) {
            answer = WhyNotAnimation(unit, animation);
        }

        if (answer != DONE) {
            return answer;
        }

        if (Plays(unit, animation)) {
            return EXT_REFUSED_PLAYING;
        }

        return HasPlaceFor(unit) ? Start(unit, animation, true) : EXT_REFUSED_FULL;
    }

    static void End(Unit unit, uint32_t played) {
        const Call call(unit);
        Forget(unit.Guid());
        Units::EndPlayedAnimation(unit, played);
    }

    static int ApiGiveBack(uint64_t guid, uint32_t animation) {
        if (!OnMainThread()) {
            return NOT_SERVED;
        }

        if (IsDeadOrDyingAnim(animation)) {
            return EXT_REFUSED_ARGUMENT;
        }

        Unit unit;

        if (const int answer = FindActor(guid, unit); answer != DONE) {
            return answer;
        }

        if (!IsLoaded(unit)) {
            return EXT_REFUSED_NOT_LOADED;
        }

        if (Playing(unit) != animation || DoesUncut(unit)) {
            return EXT_REFUSED_OTHER;
        }

        const Asked* const asked = AskedOf(unit);
        End(unit, asked ? asked->played : Units::GetTorsoSequenceId(unit));
        return DONE;
    }

    static int ApiPlaying(uint64_t guid, uint32_t* animation) {
        if (!OnMainThread()) {
            return NOT_SERVED;
        }

        if (!animation) {
            return EXT_REFUSED_ARGUMENT;
        }

        Unit unit;

        if (const int answer = FindUnit(guid, unit); answer != DONE) {
            return answer;
        }

        if (!IsLoaded(unit)) {
            return EXT_REFUSED_NOT_LOADED;
        }

        *animation = Playing(unit);
        return DONE;
    }

    // Counts the kit when it may be shown.
    static bool TakeKit(Unit unit) {
        const uint32_t now = OsGetAsyncTimeMs();
        std::erase_if(s_kits, [now](const KitShown& shown) { return now - shown.time >= KIT_WINDOW_MS; });
        const auto ofUnit = std::ranges::count_if(s_kits, [unit](const KitShown& shown) { return shown.unit == unit.Guid(); });

        if (s_kits.size() >= EXT_KITS_OF_ALL || ofUnit >= EXT_KITS_OF_UNIT) {
            return false;
        }

        s_kits.push_back({ unit.Guid(), now });
        return true;
    }

    static int ApiKit(uint64_t guid, uint32_t kit, uint32_t flags) {
        if (!OnMainThread()) {
            return NOT_SERVED;
        }

        if (flags) {
            return EXT_REFUSED_ARGUMENT;
        }

        Unit unit;

        if (const int answer = FindSpeaker(guid, unit); answer != DONE) {
            return answer;
        }

        const SpellVisualKitRec* const row = g_table<SpellVisualKitRec>.Find(kit);

        if (!row) {
            return EXT_REFUSED_UNKNOWN;
        }

        // Whoever wears an effect of such a row counts as dying.
        if (IsDeadOrDyingAnim(row->m_animID)) {
            return EXT_REFUSED_ARGUMENT;
        }

        if (IsDead(unit)) {
            return EXT_REFUSED_DEAD;
        }

        if (Fights(unit) || Fights(Unit::Find(ClntObjMgrGetActivePlayer()))) {
            return EXT_REFUSED_COMBAT;
        }

        if (!TakeKit(unit)) {
            return EXT_REFUSED_FULL;
        }

        const Call call(unit);
        PlaySpellVisuaKitData data(nullptr, row, SPELL_VISUAL_KIT_IMPACT);
        data.m_playAnim = FALSE;
        unit->PlaySpellVisualKit(data);
        return DONE;
    }

    // ---- The end

    void SpeakerGiveBackWork() {
        DropEnded();
        // Taken whole: what a unit does next may ask about it.
        const std::vector<Asked> all = std::exchange(s_asked, {});
        Refresh();

        for (const Asked& asked : all) {
            // An emote goes on, but not on the character of the player: at each turn of a dance the client would tell the server of its weapons.
            if (const Unit unit = Unit::Find(asked.unit); unit && (asked.isPlay || Units::IsActivePlayer(unit))) {
                End(unit, asked.played);
            }
        }
    }

    const ext_speaker_api g_speaker = {
        sizeof(ext_speaker_api),
        EXT_SPEAKER_VERSION,
        ApiBubble,
        ApiGesture,
        ApiEmote,
        ApiPlay,
        ApiGiveBack,
        ApiPlaying,
        ApiKit,
    };

    void SpeakerForget() {
        StopServing();
        SpeakerGiveBackWork();
        s_kits.clear();
    }
}
