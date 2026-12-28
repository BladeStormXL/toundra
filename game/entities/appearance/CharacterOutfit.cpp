#include "game/entities/appearance/CharacterOutfit.h"
#include "engine/models/M2Model.h"
#include "game/data/Tables.h"
#include "game/data/Types.h"
#include "game/data/db2/CharacterLooks.h"
#include "game/data/db2/CharacterRows.h"
#include "game/data/db2/CreatureLooks.h"
#include "game/data/dbc/DBClient.h"
#include "game/data/records/ChrRacesRec.h"
#include "game/data/records/ItemDisplayInfoRec.h"
#include "game/entities/appearance/CharacterComponent.h"
#include "game/entities/effects/CDrawBowString.h"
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

void PutOn(CCharacterComponent& component, const std::array<uint32_t, CharacterOutfit::SLOTS.size()>& items) {
    for (size_t i = 0; i < items.size(); i++) {
        if (const int32_t display = static_cast<int32_t>(items[i]); display > 0) {
            component.AddItemBySlot(CharacterOutfit::SLOTS[i], display, 0);
        }
    }
}

void Hold(CM2Model& model, INVENTORY_SLOTS slot, const CharacterClothes::Weapon& weapon) {
    ItemDisplayInfoRec row;

    if (!weapon.display || !g_itemDisplayInfoDB.GetRecord(static_cast<int32_t>(weapon.display), &row) || !*row.m_modelName[0]) {
        return;
    }

    const bool isInRight = weapon.type == INVTYPE_RANGEDRIGHT || weapon.type == INVTYPE_THROWN;
    const MODEL_ATTACHMENT_ID link = CCharacterComponent::AddHandItem(&model, &row, slot, SHEATHE_NONE, false, weapon.type == INVTYPE_SHIELD, isInRight, 0);

    if (weapon.type == INVTYPE_RANGED) {
        CharacterOutfits::StringBow(model, link);
    }
}

void DrawString(CM2Model* bow, void*) {
    if (bow->HasEvent(M2_EVENT_ID::WeaponTop_WTT) && bow->HasEvent(M2_EVENT_ID::WeaponBottom_WTB)) {
        bow->m_runtimeFlags |= M2_FLAGS::M2_UNKNOWN_20;
        bow->m_drawCallback = &CDrawBowString::GlueDrawBowStringCB;
        bow->m_drawArg = nullptr;
    }
}

} // namespace

bool CharacterOutfit::IsKnown() const {
    return g_table<ChrRacesRec>.Find(static_cast<int32_t>(this->look.m_raceID)) && this->look.m_sexID < UNITSEX_NONE;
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
    PutOn(*component, outfit.items);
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

void CharacterOutfits::Wear(CCharacterComponent*& component, const CharacterClothes& clothes) {
    CM2Model& model = *component->m_data.model2;

    if (component->m_data.flags & ComponentData::DATA_FLAGS::NPC_SKIN) {
        ComponentData bare;
        bare.preferences = component->m_data.preferences;
        bare.body = component->m_data.body;
        bare.creature = component->m_data.creature;
        bare.flags |= component->m_data.flags & ComponentData::DATA_FLAGS::HIGH_RESOLUTION;
        // As a creature whose clothes are seen through: it keeps a skin and a face that no player may have.
        CCharacterComponent::ValidateComponentData(&bare, COMPONENT_CONTEXT_2);
        TakeOff(component);
        component = Begin(model, bare);
        EmptyHands(model);
    } else {
        Undress(*component);
    }

    PutOn(*component, clothes.items);

    for (size_t i = 0; i < clothes.weapons.size(); i++) {
        Hold(model, CharacterClothes::WEAPON_SLOTS[i], clothes.weapons[i]);
    }
}

void CharacterOutfits::Undress(CCharacterComponent& component) {
    for (uint32_t i = 0; i < NUM_ITEM_SLOT; i++) {
        component.RemoveItem(static_cast<ITEM_SLOT>(i));
    }

    if (component.m_data.model2) {
        EmptyHands(*component.m_data.model2);
    }
}

void CharacterOutfits::EmptyHands(CM2Model& model) {
    CCharacterComponent::RemoveHandItem(&model, INVSLOT_MAINHAND, SHEATHE_NONE, false);
    CCharacterComponent::RemoveHandItem(&model, INVSLOT_OFFHAND, SHEATHE_NONE, false);
    CCharacterComponent::RemoveHandItem(&model, INVSLOT_OFFHAND, SHEATHE_NONE, true);
    CCharacterComponent::RemoveHandItem(&model, INVSLOT_RANGED, SHEATHE_NONE, false);
}

void CharacterOutfits::StringBow(CM2Model& model, MODEL_ATTACHMENT_ID link) {
    for (CM2Model* attached = model.m_attachList; attached; attached = attached->m_attachNext) {
        if (attached->m_attachmentId == static_cast<uint32_t>(link)) {
            attached->SetLoadedCallback(&DrawString, nullptr);
            return;
        }
    }
}

void CharacterOutfits::TakeOff(CCharacterComponent*& component) {
    if (component) {
        component->LeaveBody();
        CCharacterComponent::FreeComponent(component);
        component = nullptr;
    }
}
