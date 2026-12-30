#include "game/spells/NewerChains.h"
#include <algorithm>
#include <cmath>
#include <utility>
#include "engine/base/HookPoint.h"
#include "engine/math/C44Matrix.h"
#include "engine/models/M2Model.h"
#include "game/data/Tables.h"
#include "game/data/db2/ChainRows.h"
#include "game/data/db2/SpellVisualRows.h"
#include "game/data/records/SpellVisualKitRec.h"
#include "game/data/records/SpellVisualRec.h"
#include "game/entities/effects/Effect_C.h"
#include "game/entities/manager/ObjectMgrClient.h"
#include "game/entities/objects/Object_C.h"
#include "game/entities/units/Unit.h"
#include "game/entities/units/UnitLook.h"
#include "game/entities/units/UnitState.h"
#include "game/spells/Lightning.h"
#include "game/spells/NewerVisuals.h"
#include "game/spells/SpellVisuals.h"

namespace {

using Asked = NewerChains::Asked;
using Event = SpellVisualEventRow::Event;

/// Bits of the fourth value of a chain procedure. A 3.3.5 kit has them as its third and fourth values.
enum ChainBits : uint32_t {
    CHAIN_LASTS = 0x1,
    CHAIN_ALL_FROM_SOURCE = 0x2,
};

/// All there are, in no order.
std::vector<NewerChains::Held*> s_held;

CGObject_C* ObjectOf(WOWGUID guid) {
    return guid ? ClntObjMgrObjectPtr(guid, TYPE_OBJECT, __FILE__, __LINE__) : nullptr;
}

Unit UnitOf(CGObject_C* object) {
    return object && (object->m_obj->m_type & TYPE_UNIT) ? Unit::From(object) : nullptr;
}

/// Where an end is now; false when its unit is not there.
HOOK_KEPT
bool PointOf(WOWGUID guid, const NewerChains::End& end, C3Vector& point) {
    CGObject_C* object = ObjectOf(guid);

    if (!object) {
        return false;
    }

    Unit unit = UnitOf(object);
    const bool rides = unit && unit.State().m_vehiclePassenger;
    CM2Model* model = object->m_worldModel;
    const bool stands = model && model->IsLoaded(0, 0) && (model->m_runtimeFlags & M2_FLAGS::M2_WORLD_TRANSFORM_VALID);
    const auto has = [&](int32_t attachment) { return stands && attachment >= 0 && model->HasAttachment(static_cast<uint32_t>(attachment)); };

    C3Vector offset = end.offset;

    if (has(end.place.from)) {
        offset = offset + end.place.offset;
        point = model->GetAttachmentPosition(static_cast<uint32_t>(end.place.from));

        if (has(end.place.to)) {
            point = point + (model->GetAttachmentPosition(static_cast<uint32_t>(end.place.to)) - point) * end.place.share;
        }
    } else if (has(end.attachment)) {
        point = model->GetAttachmentPosition(static_cast<uint32_t>(end.attachment));
    } else {
        point = rides ? object->GetModelPosition() : object->GetPosition();
        point.z += unit ? Units::GetStandHeight(unit) * 0.75f : 0.0f;
    }

    if (offset.x != 0.0f || offset.y != 0.0f || offset.z != 0.0f) {
        C44Matrix turned = rides ? object->GetModelMatrix() : object->GetMatrix();
        turned.d0 = 0.0f;
        turned.d1 = 0.0f;
        turned.d2 = 0.0f;
        point = point + offset * turned;
    }

    return std::isfinite(point.x) && std::isfinite(point.y) && std::isfinite(point.z);
}

/// Whom the chain goes to (NewerChains.h).
void Aim(const NewerVisuals::Moment& moment, bool inWorld, Asked& asked) {
    asked.from = moment.caster;
    asked.place = moment.place;
    const bool ofCast = moment.event == Event::EVENT_CAST;
    const std::vector<WOWGUID> one = { moment.target };
    const std::vector<WOWGUID>& reached = ofCast && !moment.struck.empty() ? moment.struck : one;
    std::ranges::copy_if(reached, std::back_inserter(asked.to), [&](WOWGUID guid) { return guid && guid != moment.caster; });

    // An area ties itself to nobody.
    if (asked.to.empty() && moment.event == Event::EVENT_AREA_START) {
        asked.chainId = 0;
        return;
    }

    if (moment.hasPlace) {
        const bool eachTarget = moment.visual && (moment.visual->flags & SPELL_VISUAL_FLAG_ONE_MISSILE_OR_BEAM_PER_TARGET) && !asked.to.empty();

        if (inWorld || (ofCast && !eachTarget)) {
            asked.to.clear();
        }

        return;
    }

    // An aura the caster bears himself, for as long as it channels.
    if (Unit caster = asked.to.empty() ? UnitOf(ObjectOf(moment.caster)) : nullptr) {
        const WOWGUID channelled = caster.Fields().unitFieldChannelObject;

        if (channelled && channelled != moment.caster && caster.Fields().unitChannelSpell == static_cast<int32_t>(moment.spellId)) {
            asked.to.push_back(channelled);
        }
    }

    if (asked.to.empty()) {
        asked.chainId = 0;
    }
}

/// The rows of the chain a newer row names. Without newer chains there are none: a 3.3.5 one of the same number may be another.
std::vector<const SpellChainRow*> RowsOf(uint32_t chainId) {
    return g_table<SpellChainRow>.NewerRows().empty() ? std::vector<const SpellChainRow*>() : CLightning::ChainsOf(chainId);
}

C3Vector OffsetOf(uint32_t matrixId) {
    const TransformMatrixRow* matrix = matrixId ? g_table<TransformMatrixRow>.Find(matrixId) : nullptr;
    return matrix ? C3Vector(matrix->position[0], matrix->position[1], matrix->position[2]) : C3Vector();
}

} // namespace

bool NewerChains::IsChain(const SpellProceduralEffectRow& row) {
    return row.type == SPELL_VISUAL_CHAR_PROC_CHAIN_LIGHTNING || row.type == SPELL_VISUAL_CHAR_PROC_CHAIN_LIGHTNING_12 || row.type == SpellProceduralEffectRow::TYPE_CHAIN;
}

Asked NewerChains::OfProcedure(const NewerVisuals::Moment& moment, const SpellProceduralEffectRow& row, bool inWorld) {
    Asked asked;
    asked.chainId = row.value[0] > 0.0f && row.value[0] < 1.0e9f ? static_cast<uint32_t>(row.value[0]) : 0;
    const uint32_t bits = row.value[3] > 0.0f && row.value[3] < 256.0f ? static_cast<uint32_t>(row.value[3]) : 0;
    asked.lasts = (bits & CHAIN_LASTS) != 0;
    asked.allFromSource = (bits & CHAIN_ALL_FROM_SOURCE) != 0;

    if (const SpellVisualRow* visual = moment.visual) {
        const float (&leaves)[3] = visual->missileCastOffset;
        const float (&arrives)[3] = visual->missileImpactOffset;
        asked.source = { visual->missileAttachment, C3Vector(leaves[0], leaves[1], leaves[2]), Positioners::Of(visual->missileCastPositionerId) };
        asked.destination = { visual->missileDestinationAttachment, C3Vector(arrives[0], arrives[1], arrives[2]), Positioners::Of(visual->missileImpactPositionerId) };
    }

    Aim(moment, inWorld, asked);
    return asked;
}

Asked NewerChains::OfBeam(const NewerVisuals::Moment& moment, uint32_t beamId, bool inWorld) {
    Asked asked;

    if (const BeamEffectRow* beam = g_table<BeamEffectRow>.Find(beamId)) {
        asked.chainId = beam->chainId;
        asked.lasts = (beam->flags & BeamEffectRow::FLAG_LASTS) != 0;
        asked.allFromSource = (beam->flags & BeamEffectRow::FLAG_ALL_FROM_SOURCE) != 0;
        asked.source = { beam->sourceAttachment, OffsetOf(beam->sourceMatrixId), Positioners::Of(beam->sourcePositionerId) };
        asked.destination = { beam->destinationAttachment, OffsetOf(beam->destinationMatrixId), Positioners::Of(beam->destinationPositionerId) };
        Aim(moment, inWorld, asked);
    }

    return asked;
}

std::vector<uint32_t> NewerChains::SoundsOf(uint32_t chainId) {
    std::vector<uint32_t> sounds;

    for (const SpellChainRow* chain : RowsOf(chainId)) {
        if (chain->soundKitId && std::ranges::find(sounds, chain->soundKitId) == sounds.end()) {
            sounds.push_back(chain->soundKitId);
        }
    }

    return sounds;
}

NewerChains::Held::Held(CEffect& effect, Asked asked, uint32_t now) : m_effect(&effect), m_asked(std::move(asked)), m_born(now) {
    const std::vector<WOWGUID>& to = this->m_asked.to;

    for (uint32_t order = 0; order < std::max<size_t>(to.size(), 1); order++) {
        Line line;
        line.fromSource = !order || this->m_asked.allFromSource;
        line.from = line.fromSource ? this->m_asked.from : to[order - 1];
        line.to = to.empty() ? WOWGUID() : to[order];
        line.order = order;
        this->m_lines.push_back(line);
    }

    for (const SpellChainRow* row : RowsOf(this->m_asked.chainId)) {
        const std::shared_ptr<const ChainTextures> textures = ChainTextures::Of(*row);

        for (uint32_t line = 0; textures && line < this->m_lines.size(); line++) {
            Bolt bolt;
            bolt.row = row;
            bolt.textures = textures;
            bolt.line = line;
            this->m_bolts.push_back(bolt);
        }
    }

    s_held.push_back(this);
}

NewerChains::Held::~Held() {
    this->Hide();
    std::erase(s_held, this);
}

void NewerChains::Held::Hide() {
    for (Bolt& bolt : this->m_bolts) {
        if (bolt.shows) {
            SpellVisualsLightning().Remove(bolt.id);
            bolt.shows = false;
        }
    }
}

HOOK_KEPT // draws the chains
bool NewerChains::Held::Follow(uint32_t now) {
    for (Line& line : this->m_lines) {
        line.end = this->m_asked.place;
        line.drawn = PointOf(line.from, line.fromSource ? this->m_asked.source : this->m_asked.destination, line.start) && (!line.to || PointOf(line.to, this->m_asked.destination, line.end));
    }

    CLightningManager& bolts = SpellVisualsLightning();
    const uint32_t age = now - this->m_born;
    bool left = false;

    for (Bolt& bolt : this->m_bolts) {
        Line& line = this->m_lines[bolt.line];
        const uint64_t start = this->m_asked.lasts ? 0 : bolt.row->delay + static_cast<uint64_t>(std::clamp(bolt.row->delayBetween, 0.0f, 1.0e6f)) * line.order;
        bolt.over = bolt.over || (!this->m_asked.lasts && age >= start + bolt.row->duration);

        if (bolt.over) {
            if (bolt.shows) {
                bolts.Remove(bolt.id);
                bolt.shows = false;
            }

            continue;
        }

        left = true;

        if (age < start) {
            continue;
        }

        if (!bolt.shows && line.drawn) {
            bolt.id = bolts.Add(nullptr, nullptr, bolt.row);
            bolts.GetTempPtr(bolt.id)->SetTextures(bolt.textures);
            bolt.shows = true;

            if (this->m_asked.seen < 1.0f) {
                bolts.GetTempPtr(bolt.id)->SetSeen(this->m_asked.seen);
            }
        }

        if (bolt.shows) {
            if (line.drawn) {
                bolts.Move(bolt.id, &line.start, &line.end);
            }

            bolts.SetBoltVisible(bolt.id, line.drawn);
        }
    }

    return left;
}

bool NewerChains::Show(CEffect& effect, Asked asked, uint32_t now) {
    if (!asked.chainId) {
        return false;
    }

    effect.m_newerChains = std::make_unique<Held>(effect, std::move(asked), now);
    return effect.m_newerChains->Draws();
}

HOOK_KEPT
void NewerChains::Tick(uint32_t now) {
    std::vector<CEffect*> over;

    for (Held* held : s_held) {
        if (!held->Follow(now)) {
            over.push_back(&held->Effect());
        }
    }

    // This takes the chains off the list.
    for (CEffect* effect : over) {
        effect->MoveToDestroyList();
    }
}

void NewerChains::Clear() {
    for (Held* held : s_held) {
        held->Hide();
    }

    s_held.clear();
}
