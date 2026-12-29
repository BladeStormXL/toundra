#include "game/app/ArrivalHold.h"
#include <chrono>
#include "engine/core/files/StorageFiles.h"
#include "engine/models/M2Model.h"
#include "engine/platform/TimeManager.h"
#include "engine/services/AsyncFile.h"
#include "game/app/LoadingScreen.h"
#include "game/entities/game-objects/GameObjects.h"
#include "game/entities/manager/ObjectMgrClient.h"
#include "game/entities/movement/Movement.h"
#include "game/entities/players/Player.h"
#include "game/entities/players/PlayerState.h"
#include "game/entities/units/UnitMoves.h"
#include "game/network/client-services/ClientServices.h"
#include "game/ui/framework/GameUI.h"
#include "game/ui/input/InputControl.h"
#include "game/world/World.h"
#include "game/world/buildings/MapObjDef.h"
#include "game/world/map/GroundArrival.h"
#include "game/world/map/MapBaseObj.h"
#include "game/world/map/MapLoad.h"

using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;
using GroundArrival::Lack;

namespace {

/// A server refuses to let somebody go who is in a fight.
constexpr Clock::duration ASK_AGAIN = 2s;
/// The way of one who moves that is looked at before the next look, in seconds.
constexpr float LOOK_AHEAD = 0.2f;

bool s_isHeld;
/// It enters the world, and is not shown without its body.
bool s_waitsForBody;
/// When the player who does not want to wait any more was last taken to the characters; never in this hold when it is 0.
Clock::time_point s_askedToLeave;

bool IsBodyMissing(Player player) {
    CM2Model* const model = player->GetObjectModel();
    return model && !model->IsLoaded(0, 1) && !model->IsRefused();
}

bool IsTransportMissing(WOWGUID guid, Lack lack) {
    const GameObject transport = GameObject::Find(guid);

    if (!transport) {
        return false;
    }

    CMapBaseObj* const object = GameObjects::GetMapObject(transport);

    // It has none before the server said what it is.
    if (!object) {
        return lack == Lack::NotMade;
    }

    if (object->GetType() & CMapBaseObj::Type_MapObjDef) {
        return GroundArrival::IsBuildingMissing(*static_cast<CMapObjDef*>(object), lack);
    }

    const CM2Model* const model = object->GetType() & CMapBaseObj::Type_DoodadDef ? static_cast<CMapStaticEntity*>(object)->model : nullptr;
    return model && GroundArrival::IsModelMissing(*model, lack);
}

/// Of the one the player moves: a creature it controls stands on ground too.
bool IsGroundMissing(Unit mover, Lack lack) {
    const CMovement_C* const movement = mover.State().m_movement;

    // The ground does not matter to one that is carried along a path, and it cannot be stopped.
    if (!movement || movement->IsSplineMover() || CGGameUI::m_inCinematic) {
        return false;
    }

    if (const WOWGUID transport{ mover->GetTransportGUID() }) {
        return IsTransportMissing(transport, lack);
    }

    const C3Vector place = mover->GetPosition();

    if (GroundArrival::IsGroundMissing(place, lack)) {
        return true;
    }

    if (movement->m_flags & MOVEMENTFLAG_SWIMMING_OR_FLYING_MASK) {
        return false;
    }

    return GroundArrival::IsFloorMissing(movement->m_flags & MOVEMENTFLAG_MOVING_MASK ? place + movement->m_moveDir * (movement->m_currentSpeed * LOOK_AHEAD) : place, lack);
}

Unit FindMover(Player player) {
    const Unit mover = Unit::Find(Units::s_activeMover);
    return mover ? mover : player;
}

/// Whether what the screen is up for is here and set in the world.
bool IsReady(Player player) {
    if (s_waitsForBody && IsBodyMissing(player)) {
        return false;
    }

    s_waitsForBody = false;
    return !IsGroundMissing(FindMover(player), Lack::NotMade);
}

void Hold() {
    s_isHeld = true;
    s_askedToLeave = {};

    if (LoadingScreenDrawing()) {
        return;
    }

    LoadingScreenEnable(CGGameUI::m_iCurrentMapID, true);
    // The keys that go up behind the loading screen are not seen. What was sent is kept, for its end to be sent too.
    const uint32_t time = OsGetAsyncTimeMs();
    CGInputControl::GetActive()->UnsetControlBit(INPUT_ALL & ~(INPUT_HALT_SENT_MASK | INPUT_ASCEND_DESCEND_PLAYER_SENT), time, 0);
    CGInputControl::GetActive()->UpdatePlayer(time, 1);
}

/// Back to the characters, for the player who does not want to wait. True while the server lets it go, or is still to be asked.
bool Leave() {
    ClientConnection* const connection = ClientServices::Connection();

    if (connection->CharacterLoggingOut()) {
        return true;
    }

    const Clock::time_point now = Clock::now();

    if (now - s_askedToLeave < ASK_AGAIN) {
        return false;
    }

    s_askedToLeave = now;
    connection->CharacterLogout(false, false);
    return true;
}

} // namespace

bool ArrivalHold::Begin() {
    // Who does not want to wait any more leaves the world, once the server has the character in it.
    if (!LoadingScreenGaveUp()) {
        Player player = ClntObjMgrGetActivePlayerObj();

        if (!StorageFiles::HasServer() || !AsyncFileReadComingCount() || !player || CGGameUI::m_inCinematic) {
            return false;
        }

        s_waitsForBody = true;

        if (IsReady(player)) {
            return false;
        }
    }

    Hold();
    return true;
}

void ArrivalHold::Update() {
    if (!StorageFiles::HasServer()) {
        return;
    }

    Player player = ClntObjMgrGetActivePlayerObj();

    if (!player) {
        return;
    }

    if (!s_isHeld) {
        // Another loading screen is of somebody who waits for something else.
        if (!AsyncFileReadComingCount() || LoadingScreenDrawing() || !IsGroundMissing(FindMover(player), Lack::OnItsWay)) {
            return;
        }

        Hold();
    }

    // The world is not drawn behind the screen, and only drawing it would set in it what came.
    World::Update(FindMover(player)->GetPosition());

    if (!(LoadingScreenGaveUp() && Leave()) && IsReady(player)) {
        ArrivalHold::End();
        LoadingScreenDisable();
        return;
    }

    LoadingScreenShowComing();
}

bool ArrivalHold::IsHeld() {
    return s_isHeld;
}

void ArrivalHold::End() {
    if (s_isHeld) {
        CMovement_C::TellTimeHeld();
    }

    s_isHeld = false;
    s_waitsForBody = false;
}
