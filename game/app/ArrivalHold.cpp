#include "game/app/ArrivalHold.h"
#include "engine/core/files/StorageFiles.h"
#include "engine/models/M2Model.h"
#include "engine/platform/TimeManager.h"
#include "engine/services/AsyncFile.h"
#include "game/app/LoadingScreen.h"
#include "game/entities/manager/ObjectMgrClient.h"
#include "game/entities/movement/Movement.h"
#include "game/entities/players/Player.h"
#include "game/entities/players/PlayerState.h"
#include "game/network/client-services/ClientServices.h"
#include "game/ui/framework/GameUI.h"
#include "game/ui/input/InputControl.h"
#include "game/world/World.h"
#include "game/world/map/GroundArrival.h"

namespace {

bool s_isHeld;
/// It enters the world, and is not shown without its body.
bool s_waitsForBody;

bool IsBodyHere(Player player) {
    CM2Model* const model = player->GetObjectModel();
    return !model || model->IsLoaded(0, 1) || model->IsRefused();
}

bool IsGroundHere(Player player) {
    CMovement_C* const movement = player.State().m_movement;

    // Where something carries it the ground does not matter, and it cannot be stopped.
    return !movement || movement->IsSplineMover() || player->GetTransportGUID() || CGGameUI::m_inCinematic || GroundArrival::IsGroundHere(player->GetPosition());
}

bool IsReady(Player player) {
    if (s_waitsForBody && !IsBodyHere(player)) {
        return false;
    }

    s_waitsForBody = false;
    return IsGroundHere(player);
}

} // namespace

bool ArrivalHold::Begin() {
    // Who does not want to wait any more leaves the world, once the server has the character in it.
    if (!LoadingScreenGaveUp()) {
        Player player = ClntObjMgrGetActivePlayerObj();

        if (!StorageFiles::HasServer() || !AsyncFileReadComingCount() || !player) {
            return false;
        }

        s_waitsForBody = true;

        if (IsReady(player)) {
            return false;
        }
    }

    s_isHeld = true;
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
        if (IsGroundHere(player)) {
            return;
        }

        s_isHeld = true;
        LoadingScreenEnable(CGGameUI::m_iCurrentMapID, true);
        // The keys that go up behind the loading screen are not seen.
        const uint32_t time = OsGetAsyncTimeMs();
        CGInputControl::GetActive()->UnsetControlBit(INPUT_ALL, time, 0);
        CGInputControl::GetActive()->UpdatePlayer(time, 1);
    }

    if (LoadingScreenGaveUp()) {
        // Asked again when the server refuses it, as in a fight.
        ClientServices::Connection()->CharacterLogout(false, false);
    } else if (IsReady(player)) {
        s_isHeld = false;
        LoadingScreenDisable();
        return;
    }

    LoadingScreenShowComing();
}

bool ArrivalHold::IsHeld() {
    return s_isHeld;
}

void ArrivalHold::End() {
    s_isHeld = false;
    s_waitsForBody = false;
}
