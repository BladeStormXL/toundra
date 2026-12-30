#pragma once

#include <cstdint>
#include <memory>
#include <span>
#include <vector>
#include "engine/math/C3Vector.h"
#include "game/entities/objects/WGUID.h"
#include "game/spells/Positioners.h"

class CEffect;
struct ChainTextures;
struct SpellChainRow;
struct SpellProceduralEffectRow;

namespace NewerVisuals {
struct Moment;
}

/**
 * The chains of the newer kits: lines of lightning, ropes and beams from one unit to others, drawn as the ones of the
 * 3.3.5 kits (Lightning.h). A kit asks for one by a procedure, which names a chain, or by a beam, which names a chain
 * and says where its ends are.
 *
 * Between whom. A chain starts at the caster of the spell. It goes to those the cast reached, in their order, or to the
 * place of the cast when it has one; to the unit the caster channels on; to the bearer of an aura; to the target of an
 * impact. Of several, each has its own chain from the caster or they follow one another, as the row says. The caster is
 * no target: when there is nobody else and no place, nothing shows.
 *
 * Where. The ends of a beam are at the attachments its row names, moved by the place of its matrix, or where its
 * positioner says. Those of a procedure are where the missiles of the visual leave and arrive. A model without the
 * attachment has the end at three quarters of its height.
 *
 * How long. A chain that lasts follows both units until the event that started it ends. Any other shows for the time its
 * own row gives. While one of its ends is not there it is not drawn.
 *
 * The chains are held by an effect of the unit the kit is on, so that they end with it: CEffect::m_newerChains.
 */
namespace NewerChains {

/// Where an end is on its unit.
struct End {
    int32_t attachment = -1; ///< -1: none
    C3Vector offset;         ///< from there, as the unit is turned
    Positioners::Place place;
};

/// What a kit asks for.
struct Asked {
    uint32_t chainId = 0;
    bool lasts = false;
    bool allFromSource = false;
    End source;
    End destination;
    WOWGUID from{};
    std::vector<WOWGUID> to; ///< in their order; none: to the place
    C3Vector place;
    float seen = 1.0f; ///< how much of the chain is seen
};

/// Whether a kit asks for a chain by this procedure.
bool IsChain(const SpellProceduralEffectRow& row);
/// What a chain procedure asks for. `inWorld`: the event is at a place.
Asked OfProcedure(const NewerVisuals::Moment& moment, const SpellProceduralEffectRow& row, bool inWorld);
/// What a beam asks for; its chain is 0 when the table lacks the beam or the chain.
Asked OfBeam(const NewerVisuals::Moment& moment, uint32_t beamId, bool inWorld);
/// The sounds of the chains that show with this one.
std::vector<uint32_t> SoundsOf(uint32_t chainId);

/// The chains an effect holds.
class Held {
    public:
    Held(CEffect& effect, Asked asked, uint32_t now);
    ~Held();
    Held(const Held&) = delete;
    Held& operator=(const Held&) = delete;

    /// Follows the ends. False when every chain had its time.
    bool Follow(uint32_t now);
    /// Takes the chains off the screen.
    void Hide();
    CEffect& Effect() const { return *this->m_effect; }
    /// Whether the data has a file for one of the chains at least.
    bool Draws() const { return !this->m_bolts.empty(); }
    bool Lasts() const { return this->m_asked.lasts; }

    /// A line from one end to the next, drawn as every chain that shows with the first.
    struct Line {
        WOWGUID from{};
        bool fromSource = false;
        WOWGUID to{}; ///< none: to the place
        uint32_t order = 0;
        C3Vector start;
        C3Vector end;
        bool drawn = false;
    };

    std::span<const Line> Lines() const { return this->m_lines; }

    private:
    struct Bolt {
        const SpellChainRow* row = nullptr;
        std::shared_ptr<const ChainTextures> textures;
        uint32_t line = 0;
        uint32_t id = 0; ///< in the manager of the bolts, while it shows
        bool shows = false;
        bool over = false;
    };

    CEffect* m_effect;
    Asked m_asked;
    uint32_t m_born;
    std::vector<Line> m_lines;
    std::vector<Bolt> m_bolts;
};

/** Gives the effect the chains. False when there is nobody to draw them to, or no file for any of them. */
bool Show(CEffect& effect, Asked asked, uint32_t now);
/** Once a frame, after the units moved: every chain follows its ends, and those that are over end their effect. */
void Tick(uint32_t now);
/** The world goes: what is drawn goes now, the effects with their units. */
void Clear();

} // namespace NewerChains
