#include "game/app/ArrivalHold.h"
#include <chrono>
#include <optional>
#include "engine/core/files/StorageFiles.h"
#include "engine/math/C3Vector.h"
#include "engine/models/M2Model.h"
#include "engine/platform/TimeManager.h"
#include "engine/services/AsyncFile.h"
#include "game/app/ClientStorage.h"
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
/// As often it is asked. It refuses for as long as somebody falls, and who is held in the air falls until the ground is here.
constexpr uint32_t MOST_ASKED = 3;
/// A server that agrees lets somebody go after 20 seconds.
constexpr Clock::duration LET_GO = 30s;
/// The way of one who walks that is looked at before the next look, in seconds.
constexpr float LOOK_AHEAD = 0.2f;
/// How much higher the ground may be after a yard: one walks up to 50 degrees.
constexpr float STEEPEST = 1.2f;

/// Where somebody was about to walk, and how much higher or lower the ground may be there.
struct Brink {
    C3Vector place;
    float rise;
};

bool s_isHeld;
/// Another loading screen is up, of a change of map.
bool s_isTransfer;
/// It enters the world, and is not shown without its body.
bool s_waitsForBody;
/// It was put where it is, and what is around was not all known yet.
bool s_isArriving;
/// It is held before it.
std::optional<Brink> s_brink;
/// When the player who does not want to wait any more was last taken to the characters, and how often in this hold.
Clock::time_point s_askedToLeave;
uint32_t s_timesAsked;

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

    if (!object) {
        return lack == Lack::NotMade && GameObjects::IsTemplateComing(transport);
    }

    if (object->GetType() & CMapBaseObj::Type_MapObjDef) {
        return GroundArrival::IsBuildingMissing(*static_cast<CMapObjDef*>(object), lack);
    }

    const CM2Model* const model = object->GetType() & CMapBaseObj::Type_DoodadDef ? static_cast<CMapStaticEntity*>(object)->model : nullptr;
    return model && GroundArrival::IsModelMissing(*model, lack);
}

/// The files do not come for now: one goes on playing with what is here.
bool HasObstacle() {
    return ClientStorage::GetObstacle() != ClientStorage::Obstacle::None;
}

/// Not when the files do not come and there is land below: one goes on without the bridge.
bool IsFloorAwaited(const C3Vector& feet, float rise, bool mayGuess, Lack lack) {
    return GroundArrival::IsFloorMissing(feet, rise, mayGuess, lack) && !(HasObstacle() && GroundArrival::IsLandBelow(feet));
}

/// Of the one the player moves: a creature it controls stands on ground too.
bool IsGroundMissing(Unit mover, Lack lack) {
    if (GroundArrival::IsMapMissing()) {
        return true;
    }

    const CMovement_C* const movement = mover.State().m_movement;

    // The ground does not matter to one that is carried along a path, and it cannot be stopped.
    if (!movement || movement->IsSplineMover() || CGGameUI::m_inCinematic) {
        return false;
    }

    if (const WOWGUID transport{ mover->GetTransportGUID() }) {
        return IsTransportMissing(transport, lack);
    }

    const C3Vector place = mover->GetPosition();

    // What is not read is as a wall to who walks: one that stands on something does not fall there.
    if (GroundArrival::IsGroundMissing(place, lack) && !(HasObstacle() && GroundArrival::HasFloor(place))) {
        return true;
    }

    if (movement->m_flags & MOVEMENTFLAG_SWIMMING_OR_FLYING_MASK) {
        return false;
    }

    return s_brink ? IsFloorAwaited(s_brink->place, s_brink->rise, false, lack) : s_isArriving && IsFloorAwaited(place, 0.0f, true, lack);
}

/// Whether somebody is about to walk onto a floor that is still on its way. Who jumps or falls is left alone.
bool IsAtBrink(Unit mover) {
    const CMovement_C* const movement = mover.State().m_movement;

    if (!movement || movement->IsSplineMover() || CGGameUI::m_inCinematic || mover->GetTransportGUID() || !(movement->m_flags & MOVEMENTFLAG_HORIZONTAL_MOVE_MASK) || (movement->m_flags & (MOVEMENTFLAG_FALL_MASK | MOVEMENTFLAG_SWIMMING_OR_FLYING_MASK))) {
        return false;
    }

    const float way = movement->m_currentSpeed * LOOK_AHEAD;
    const Brink brink = { mover->GetPosition() + movement->m_moveDir * way, way * STEEPEST };

    if (!IsFloorAwaited(brink.place, brink.rise, false, Lack::OnItsWay)) {
        return false;
    }

    s_brink = brink;
    return true;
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
    s_timesAsked = 0;

    if (LoadingScreenDrawing()) {
        return;
    }

    LoadingScreenEnable(CGGameUI::m_iCurrentMapID, true);
    // The keys that go up behind the loading screen are not seen. What was sent is kept, for its end to be sent too.
    const uint32_t time = OsGetAsyncTimeMs();
    CGInputControl::GetActive()->UnsetControlBit(INPUT_ALL & ~(INPUT_HALT_SENT_MASK | INPUT_ASCEND_DESCEND_PLAYER_SENT), time, 0);
    CGInputControl::GetActive()->UpdatePlayer(time, 1);
}

/// Back to the characters, for the player who does not want to wait. True while the server lets it go, or is still to be asked. When it
/// does not let it go, the player leaves the realm.
bool Leave() {
    ClientConnection* const connection = ClientServices::Connection();

    const Clock::duration waited = Clock::now() - s_askedToLeave;

    if (s_timesAsked > MOST_ASKED || (connection->CharacterLoggingOut() && (!s_timesAsked || waited < LET_GO))) {
        return true;
    }

    if (waited < ASK_AGAIN) {
        return false;
    }

    s_askedToLeave = Clock::now();

    if (++s_timesAsked > MOST_ASKED || connection->CharacterLoggingOut()) {
        s_timesAsked = MOST_ASKED + 1;
        connection->Disconnect();
    } else {
        connection->CharacterLogout(false, false);
    }

    return true;
}

} // namespace

bool ArrivalHold::Begin() {
    ArrivalHold::Arrive();

    // Who does not want to wait any more leaves the world, once the server has the character in it.
    if (!LoadingScreenGaveUp()) {
        Player player = ClntObjMgrGetActivePlayerObj();

        if (!StorageFiles::HasServer() || !player || CGGameUI::m_inCinematic || !(AsyncFileReadComingCount() || GroundArrival::IsMapMissing())) {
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

void ArrivalHold::Arrive() {
    s_isArriving = true;
    s_brink.reset();
}

void ArrivalHold::Update() {
    if (!StorageFiles::HasServer() || s_isTransfer) {
        return;
    }

    Player player = ClntObjMgrGetActivePlayerObj();

    if (!player) {
        return;
    }

    if (!s_isHeld) {
        // Another loading screen is of somebody who waits for something else.
        if (LoadingScreenDrawing()) {
            return;
        }

        const Unit mover = FindMover(player);

        if (!(AsyncFileReadComingCount() || GroundArrival::IsMapMissing()) || !(IsGroundMissing(mover, Lack::OnItsWay) || IsAtBrink(mover))) {
            s_isArriving = s_isArriving && IsGroundMissing(mover, Lack::NotMade);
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
    s_isTransfer = false;
    s_waitsForBody = false;
    s_isArriving = false;
    s_brink.reset();
}

void ArrivalHold::BeginTransfer() {
    s_isTransfer = s_isHeld;
}

bool ArrivalHold::EndTransfer() {
    s_isTransfer = false;
    return s_isHeld;
}
