#pragma once

#include <cstdint>
#include <span>
#include "engine/math/C3Vector.h"

/**
 * Levels of detail: which one a model or a group of a building is shown at, by its distance. The settings have the names of the newer
 * client. Only the newer files have such levels: nothing here is asked for a stock one.
 *
 * What is known: what the number of a model says (Factor), how many levels there are, which emitters stop. The steps of the distances are
 * a guess, and so is the whole of the culling by size: all the guesses are in DetailLevels.cpp, marked so.
 *
 * But for Register and Read, the functions only count: any thread may call them.
 */
namespace DetailLevels {

struct Values {
    float doodadLodScale;
    float entityLodDist;
    float entityLodOffset;
    float entityLodDensity;
    float entityShadowFadeScale;
    float lodObjectCullSize;
    float lodObjectCullDist;
    float lodObjectMinSize;
    float lodObjectFadeScale;
    float lodObjectSizeScale;
    float wmoLodDist;
    float wmoLodDistScale;
    float wmoLodStep;
    float terrainLodDist;
    float terrainLodDiv;
    float horizonStart;
    float horizonClip;
};

struct Setting {
    const char* name;
    const char* help;
    float Values::*place;
    /// How far it goes: past the ends there is nothing to see of it, or nothing left.
    float least;
    float most;
    /// What it is when no level of GraphicsQuality gives it a value.
    float standard = 0.0f;
};

/// All of them. What the levels of quality give them is in GraphicsQuality.
std::span<const Setting> Settings();

/// The values of the highest quality: the defaults of this client.
const Values& Defaults();

/// Makes the settings of the client: once.
void Register();

/// The values of the settings now, on the main thread; the defaults before Register. The distances of the levels are for what is seen now:
/// see SetEnlargement.
const Values& Read();

/**
 * How many times as large as at the usual angle of the camera everything is on the screen, 1 before the first call. The levels change that
 * many times as far away, so that what has the same size on the screen has the same detail. What is left out for its size (ShareSeen) is told
 * its size already.
 */
void SetEnlargement(float times);

enum class Kind : uint8_t {
    /// Creatures, players, what they carry, effects, the objects of the game.
    Entity,
    /// What the map and the buildings are furnished with.
    Doodad,
};

/// The density of a model whose factor is 1, as the defaults have it.
constexpr float COMMON_DENSITY = 740.0f;

/// How far the levels of a model are from one another, for one of a common density.
/// @param density  the triangles for a square yard its file gives; 0 when it gives none
/// @param common   Values::entityLodDensity
float Factor(float density, float common = COMMON_DENSITY);

/**
 * Who looks. A frame may have several views of the same objects, a mirror or a map of the shadows beside the picture: each asks with its own,
 * and the answer is its own too. What an object keeps (CM2Model::m_shared, CMapObjDefGroup::detailLevel, how much of it fades) is what the
 * main view shows, and no other view may write it.
 */
struct View {
    C3Vector eye;
    /// How many levels coarser this view shows everything than the picture does at that distance: none for the main one.
    uint32_t coarser = 0;
};

/**
 * @param distance  from the eye of the view, in yards
 * @param count     how many levels the model has, the whole one too
 * @param shown     the level the same view shows it at: it comes back to a finer one only when it is well inside of it. 0 for a view that
 *                  keeps nothing from one frame to the next
 * @return          below count; 0 is the whole model
 */
uint32_t ModelLevel(const Values& values, const View& view, Kind kind, float density, float distance, uint32_t count, uint32_t shown);

/// The same for a group of a building.
uint32_t GroupLevel(const Values& values, const View& view, float distance, uint32_t count, uint32_t shown);

/**
 * Whether the file of a level of a group holds other groups too. The last level of some buildings is the whole building in the file of one
 * group, and the others have no file for it: drawn beside them, all of them would be there twice.
 *
 * @param bottom, top  the box of the group alone, as its file says
 * @param corners      those of the file of the level
 */
bool HoldsOtherGroups(const C3Vector& bottom, const C3Vector& top, std::span<const C3Vector> corners);

/// The levels of the ground of a newer map: 0 is the full tile, the others are those of its coarse file, the finest first.
constexpr uint32_t GROUND_LEVELS = 5;

/// The same for a square of the ground, among GROUND_LEVELS.
/// @param distance  to the nearest place of the square
uint32_t GroundLevel(const Values& values, const View& view, float distance, uint32_t shown);

/**
 * The change of an object from one level to another, for the main view: for a while both are drawn, the one that comes over the one that
 * leaves, so that nobody sees it. One change at a time: another level has to wait for its end, but the way back is taken at once.
 */
struct LevelFade {
    /// In seconds: no change is slower, whatever is asked.
    static constexpr float LONGEST = 10.0f;
    /// In seconds: what has not come by then may never come, and the wrong level would stay.
    static constexpr float LONGEST_WAIT = 2.0f;

    /// While it fades: the level that goes away.
    uint32_t leaving = 0;
    /// How far the change is, by the time alone, from 0 to 1; 1 when nothing fades.
    float share = 1.0f;
    /// For how long a change has waited for what it needs, in seconds.
    float waited = 0.0f;

    bool IsFading() const {
        return share < 1.0f;
    }

    /// How much is drawn of the level that comes: in the first half it goes over the other, which is whole.
    float Coming() const {
        return share < 0.5f ? share * 2.0f : 1.0f;
    }

    /// And of the one that leaves: in the second half it goes from the other, which is whole.
    float Leaving() const {
        return share < 0.5f ? 1.0f : 2.0f - share * 2.0f;
    }

    /**
     * @param shown     the level it is shown at, or is on its way to
     * @param level     the one it should have, which can be drawn
     * @param isSeen    it was drawn in the frame before, and the change can be shown. Else it changes at once
     * @return          the level it is shown at from now on, or is on its way to
     */
    uint32_t Change(uint32_t shown, uint32_t level, bool isSeen);

    /// @param length  of a whole change, in seconds; 0 or less for none, LONGEST at most
    void Advance(float seconds, float length);

    /**
     * Each frame, before Change.
     *
     * @param isMissing  something the change needs is on its way
     * @return           whether it has to wait. Past LONGEST_WAIT it no longer does: then it is to be made at once
     */
    bool Waits(bool isMissing, float seconds);
};

/**
 * The flag of the bones whose emitters give nothing at a level, or 0.
 *
 * @param particleBoneLevels  of the file, one for each level; empty when it has none
 */
uint32_t MutedBoneFlag(std::span<const uint8_t> particleBoneLevels, uint32_t level);

/**
 * How much is seen of an object of a newer map, from 0, not at all, to 1: it goes away once it is small on the screen.
 *
 * @param size           across, in yards
 * @param linesPerYard   how high a yard is on the screen at one yard, in lines of a picture that has REFERENCE_LINES
 */
float ShareSeen(const Values& values, float size, float distance, float linesPerYard);

/// The sizes on the screen are those of a picture this high, whatever the screen.
constexpr float REFERENCE_LINES = 1080.0f;

} // namespace DetailLevels
