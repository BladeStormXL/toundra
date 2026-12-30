#pragma once

#include <cstdint>
#include <windows.h>
#include "engine/math/geometry/CAaBox.h"
#include "game/entities/units/Unit.h"
#include "game/network/Types.h"

class CDataStore;
class Player;
class CM2Model;
class CreatureSoundDataRec;
struct CharacterSubject;
struct CreatureDisplayRow;
struct CreatureModelRow;

BOOL Packet_SMSG_FORCE_DISPLAY_UPDATE(void* param, NETMESSAGE msgId, uint32_t time, CDataStore* msg);
BOOL Packet_SMSG_MIRRORIMAGE_DATA(void* param, NETMESSAGE msgId, uint32_t time, CDataStore* msg);

/** The body of a unit: the model its shape, its race or its costume means, its size, its parts. */
namespace Units {
    int32_t InitializeExtendedDisplay(Unit unit, Player player, BOOL hasDisplayInfo);
    void ApplyGuildTabard(int32_t guildId, const WOWGUID& guid, void* param, bool apply);
    void OnReceiveMirrorImageDataFromServer(Unit unit, CDataStore* msg);
    BOOL HasBakedNpcTexture(Unit unit);
    void RequestMirrorImageData(Unit unit);
    const CreatureModelRow* GetModelData(Unit unit);
    BOOL UsesNpcBakedTexture(Unit unit);
    uint32_t GetVoiceSex(Unit unit);
    float GetStandHeight(Unit unit);
    CAaBox GetStandBox(Unit unit);
    /**
     * The box of the model the unit stands as, not scaled: its mount, if it has one, else its body. It needs that model.
     *
     * The file of a newer model has a box around all its animations, twenty yards wide for some characters; its row holds the box of
     * the body. A 3.3.5 model is measured by its file, as in the original game.
     */
    CAaBox GetBodyBox(Unit unit);
    /// The same without its mount. Of a body that is loaded.
    CAaBox GetOwnBodyBox(Unit unit);
    /// How large its body is drawn, on a mount too.
    float GetOwnBodyScale(Unit unit);
    void UpdateSelectionRadius(Unit unit);
    void SetCharacterModel(Unit unit, CM2Model* model);
    float GetModelScale(Unit unit, uint32_t displayId);
    float GetScaledModelScale(Unit unit, const CreatureDisplayRow* displayInfo, const CreatureModelRow* modelData, float* modelScale);
    float GetModelScale(Unit unit, const CreatureDisplayRow* displayInfo, const CreatureModelRow* modelData);
    int32_t UpdateUnitCollisionBox(Unit unit, int32_t skipFitCheck, BOOL force);
    int32_t InitializeComponent(Unit unit);

    /// Sees whether the model the unit loaded can be drawn here, and takes its look again when the look means another
    /// model now. False when that is not known yet.
    bool SettleLook(Unit unit);

    /// The look the unit asks CreatureLooks for: the one of its shape, else the one its data names.
    int32_t GetLookId(Unit unit);

    /// The model of a look, for this unit: the choices of a player may put another body in its place.
    const CreatureModelRow* ModelOfLook(Unit unit, const CreatureDisplayRow& display);
    int32_t DisplayInfoNeedsUpdate(Unit unit);
    void UpdateCritterDisplay(Unit unit);
    void UpdateModelScale(Unit unit, const CreatureModelRow* modelRec);
    const CreatureSoundDataRec* GetSoundData(Unit unit);

    /// A player in the world follows its choices. One in the look of somebody else is Disguised, and who is no player nobody's.
    CharacterSubject SubjectOf(Unit unit);
    void SettleLookLater(WOWGUID guid);
}
