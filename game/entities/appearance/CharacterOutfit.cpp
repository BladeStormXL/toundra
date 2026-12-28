#include "game/entities/appearance/CharacterOutfit.h"
#include "engine/models/M2Model.h"
#include "game/data/Types.h"
#include "game/data/db2/CharacterLooks.h"
#include "game/data/db2/CharacterRows.h"
#include "game/data/db2/CreatureLooks.h"
#include "game/data/dbc/DBClient.h"
#include "game/entities/appearance/CharacterComponent.h"
#include "game/entities/units/Types.h"

// See CharacterOutfit.h.

namespace {

CCharacterComponent* Begin(CM2Model& model, ComponentData& data) {
    CCharacterComponent* component = CCharacterComponent::AllocComponent();
    // The component lets go of it.
    model.m_refCount++;
    data.model2 = &model;
    component->Init(&data, nullptr);
    return component;
}

} // namespace

bool CharacterOutfit::IsKnown() const {
    return g_chrRacesDB.GetRecord(static_cast<int32_t>(this->look.m_raceID)) && this->look.m_sexID < UNITSEX_NONE;
}

CCharacterComponent* CharacterOutfits::Dress(CM2Model& model, const CreatureModelRow* body, const CharacterOutfit& outfit) {
    ComponentData data;
    data.SetPreferences(&outfit.look);
    data.body = body;

    if (outfit.isOwn) {
        data.flags |= ComponentData::DATA_FLAGS::HIGH_RESOLUTION;
    }

    CCharacterComponent::ValidateComponentData(&data, COMPONENT_CONTEXT_1);
    CCharacterComponent* component = Begin(model, data);

    for (size_t i = 0; i < outfit.items.size(); i++) {
        if (const int32_t display = static_cast<int32_t>(outfit.items[i]); display > 0) {
            component->AddItemBySlot(CharacterOutfit::SLOTS[i], display, 0);
        }
    }

    return component;
}

CCharacterComponent* CharacterOutfits::DressByRow(CM2Model& model, const CreatureModelRow* body, const CreatureExtraRow& extra) {
    ComponentData data;
    data.body = body;

    if (!CharacterLooks::CanDress(extra, body) || !data.SetCreature(extra)) {
        return nullptr;
    }

    data.preferences.m_classId = CLASS_WARRIOR;
    CCharacterComponent* component = Begin(model, data);
    const auto items = CreatureLooks::ItemsOf(extra, body);

    for (size_t i = 0; i < items.size(); i++) {
        if (items[i]) {
            component->AddItem(static_cast<ITEM_SLOT>(i), items[i], 0);
        }
    }

    return component;
}

CCharacterComponent* CharacterOutfits::Bare(CM2Model& model, const CreatureModelRow* body) {
    const CharacterModelRow* character = CharacterLooks::OfBody(body);

    if (!character) {
        return nullptr;
    }

    ComponentData data;
    data.preferences.m_raceID = CharacterLooks::RaceOf(*character);
    data.preferences.m_sexID = character->sexId;
    data.body = body;
    return Begin(model, data);
}

CCharacterComponent* CharacterOutfits::DressDisplay(CM2Model& model, const CreatureDisplayRow& display, const CreatureModelRow& body, const CharacterOutfit* outfit) {
    if (outfit) {
        return Dress(model, &body, *outfit);
    }

    const CreatureExtraRow* const extra = CreatureLooks::ExtraOf(&display);
    return extra ? DressByRow(model, &body, *extra) : Bare(model, &body);
}

void CharacterOutfits::TakeOff(CCharacterComponent*& component) {
    if (component) {
        component->LeaveBody();
        CCharacterComponent::FreeComponent(component);
        component = nullptr;
    }
}
