#include "game/spells/EffectModels.h"

#include <memory>
#include "engine/base/Status.h"
#include "engine/graphics/textures/Texture.h"
#include "engine/models/M2Model.h"
#include "engine/models/M2Scene.h"
#include "game/data/db2/CreatureLooks.h"
#include "game/data/db2/ItemLooks.h"
#include "game/data/db2/SpellVisualRows.h"
#include "game/entities/appearance/CharacterComponent.h"
#include "game/world/World.h"

namespace {

CM2Model* OfItem(uint32_t itemId) {
    const std::shared_ptr<const ItemLook> look = ItemLooks::OfItem(itemId);

    // The clothes of a body have no model of their own, and a piece moves with the bones of the body it is worn on.
    if (!look || look->models.empty() || look->models.front().isPiece) {
        return nullptr;
    }

    const ItemModel& item = look->models.front();
    CM2Model* const model = World::s_m2Scene->CreateModel(item.path.c_str(), 0);

    if (!model) {
        return nullptr;
    }

    for (const CharacterExtraTexture& one : item.textures) {
        CStatus status;

        if (HTEXTURE texture = TextureCreate(one.file.c_str(), CGxTexFlags(GxTex_LinearMipLinear, 1, 1, 0, 0, 0, 1), &status, 0)) {
            model->ReplaceTexture(one.type, texture);
            TextureClose(texture);
        }
    }

    return model;
}

CM2Model* OfCreature(uint32_t displayId, float* size) {
    const CreatureLook look = CreatureLooks::Find(static_cast<int32_t>(displayId));

    if (!look || CreatureLooks::ExtraOf(look.display)) {
        return nullptr;
    }

    CM2Model* const model = World::s_m2Scene->CreateModel(look.model->modelName, 0);

    if (model) {
        CCharacterComponent::ApplyMonsterGeosets(model, look.display);
        CCharacterComponent::ReplaceMonsterSkin(model, look.display, look.model);
        *size = look.display->modelScale * look.model->modelScale;
    }

    return model;
}

} // namespace

bool EffectModels::IsNamed(const SpellVisualEffectNameRow& name) {
    return name.type == SpellVisualEffectNameRow::TYPE_ITEM || name.type == SpellVisualEffectNameRow::TYPE_DISPLAY;
}

CM2Model* EffectModels::Create(const SpellVisualEffectNameRow& name, float* size) {
    *size = 1.0f;
    return name.type == SpellVisualEffectNameRow::TYPE_ITEM ? OfItem(name.genericId) : OfCreature(name.genericId, size);
}
