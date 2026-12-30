#include "game/spells/NewerMissiles.h"
#include <algorithm>
#include "engine/math/C44Matrix.h"
#include "engine/math/cmath.h"
#include "engine/models/M2Model.h"
#include "game/data/db2/MissileRows.h"
#include "game/data/db2/SpellVisualRows.h"
#include "game/entities/effects/Effect_C.h"
#include "game/entities/objects/Object_C.h"
#include "game/entities/players/Player.h"
#include "game/entities/units/Unit.h"
#include "game/entities/units/UnitWeapons.h"
#include "game/world/World.h"

std::shared_ptr<CM2Model> NewerMissiles::Hold(Unit caster, int32_t attachment, const SpellVisualEffectNameRow& name, FileKey file, float seen) {
    CM2Model* const body = caster->GetObjectModel();

    if (attachment < 0 || file.IsEmpty() || !body || !body->IsLoaded(0, 0) || !body->HasAttachment(static_cast<uint32_t>(attachment))) {
        return nullptr;
    }

    CM2Model* const model = World::s_m2Scene->CreateModel(file, M2_MODEL_CREATE_FLAG_TEXTURE_PRIORITY_AND_DEFERRED_CANCEL);

    if (!model) {
        return nullptr;
    }

    const C44Matrix& world = body->m_worldTransform;
    const float bodySize = CMath::sqrt_(world.a0 * world.a0 + world.a1 * world.a1 + world.a2 * world.a2);
    const float size = CEffect::MissileScaleOf(name);
    model->SetWorldTransform(C3Vector(0.0f, 0.0f, 0.0f), -HALF_PI, bodySize > 0.0f ? size / bodySize : size);
    model->SetFadeAlpha(CEffect::OpacityOf(name) * seen);
    model->AttachToParent(body, static_cast<uint32_t>(attachment), nullptr, 0);

    return std::shared_ptr<CM2Model>(model, [](CM2Model* held) {
        if (held->m_attachParent) {
            held->DetachFromParent();
        }

        held->Release();
    });
}

std::shared_ptr<CM2Model> NewerMissiles::Take(RunningNewerVisuals& box, uint32_t spellId, const SpellVisualMissileRow& missile, C3Vector& from) {
    const auto found = std::find_if(box.held.begin(), box.held.end(), [&](const RunningNewerVisuals::Held& held) { return held.spellId == spellId && held.missile == &missile; });

    if (found == box.held.end()) {
        return nullptr;
    }

    std::shared_ptr<CM2Model> model = std::move(found->model);
    box.held.erase(found);

    if (model->m_attachParent && model->IsLoaded(0, 0)) {
        model->Animate();
        const C44Matrix placed = model->m_matrixF4 * model->m_scene->m_viewInv;
        from = C3Vector(placed.d0, placed.d1, placed.d2);
    }

    return model;
}

CM2Model* NewerMissiles::LetGo(std::shared_ptr<CM2Model>& held) {
    CM2Model* const model = held.get();

    if (model) {
        model->m_refCount++;
        held.reset();
    }

    return model;
}

void NewerMissiles::EndHold(RunningNewerVisuals& box, uint32_t spellId, bool failed) {
    if (failed) {
        std::erase_if(box.held, [spellId](const RunningNewerVisuals::Held& held) { return held.spellId == spellId; });
        return;
    }

    for (RunningNewerVisuals::Held& held : box.held) {
        held.castOver = held.castOver || held.spellId == spellId;
    }
}

CM2Model* NewerMissiles::WornWeapon(Unit unit, uint32_t slot, float* size) {
    if (!unit->IsA(TYPE_PLAYER)) {
        return Units::CreateItemModel(unit, slot, size);
    }

    static constexpr uint32_t WORN[] = { INVSLOT_MAINHAND, INVSLOT_OFFHAND, INVSLOT_RANGED };
    const CGUnitVirtualItem* const item = slot < std::size(WORN) ? Units::GetVirtualItem(unit, static_cast<VIRTUAL_MONSTER_SLOT>(slot), true) : nullptr;

    if (!item) {
        return nullptr;
    }

    const uint32_t displayId = Player::From(unit).PlayerData().playerVisibleItems[WORN[slot]].GetDisplayID();
    return displayId ? Units::CreateItemModel(unit, displayId, item->m_inventoryType, size) : nullptr;
}
