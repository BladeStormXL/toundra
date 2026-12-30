#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <span>
#include <unordered_map>
#include <vector>
#include "engine/graphics/device/BuildingRenderer.h"
#include "engine/graphics/device/WorldRenderer.h"
#include "game/world/buildings/BuildingData.h"
#include "game/world/buildings/BuildingScene.h"

class CM2Lighting;
class CMapObj;
class CMapObjDef;
class CMapObjDefGroup;
class CMapObjGroup;

/** What the drawing keeps of a building from one frame to the next. The building owns it. */
struct BuildingDrawData {
    struct Material {
        MaterialNumber number;
        WorldPipeline pipeline;
        /// The textures of its record: one that comes back under another number needs another record.
        std::array<uint32_t, BuildingMaterial::MAX_TEXTURES> words = {};
        /// TextureReplacements when they were found: they hold until it changes.
        uint32_t replacements = 0;
        /// The frame the rest was found for.
        uint32_t frame = 0;
        /// All its textures are there.
        bool ready = false;
        /// GxVideoMemory::clock when they were last told to be in use.
        uint32_t marked = 0;
        /// Rows of parameters: the light it gives by itself, without and with the highlight of the building. 0 while there is none.
        std::array<uint32_t, 2> glow = {};
        /// Its places in the scene of the player's programs by BuildingScene::SurfaceUse::Number, and one more. 0 while it has none.
        std::array<uint32_t, BuildingScene::SurfaceUse::COUNT> surfaces = {};
    };

    BuildingDrawData() = default;
    /// The frames under way may still read the materials: the renderer waits for them.
    ~BuildingDrawData();
    BuildingDrawData(const BuildingDrawData&) = delete;
    BuildingDrawData& operator=(const BuildingDrawData&) = delete;

    /// One for each of the root.
    std::vector<Material> materials;
};

/**
 * Draws the newer buildings with the programs of the world (WorldRenderer.h), or with those of the player's files where the player has them.
 *
 * On the stock maps that CMap::DrawsNewer says it of, the programs of the player's files draw the stock buildings too, with the light
 * StockBuildingLight works out: whole groups only. One with a batch they have nothing for, and one whose programs are on their way, keep
 * those of the game, as do the stock buildings everywhere else. None of our own programs draws a stock building.
 *
 * The visible groups are gathered between Begin and End, which draws the solid surfaces in the order the groups came in. The ones that
 * are seen through write no depth, so what is drawn after them would cover them: they wait for DrawSeenThrough, and go from the
 * farthest group to the nearest. Inside a group the order of the file is kept, since some surfaces lie on others.
 *
 * What has no room or no memory is left out of the frame and asked again in the next one; one whose second stream has none is drawn
 * with the plain program. On the main thread.
 *
 * A frame does not wait for the program of a surface: until it is made, or where the card refuses it, the surface is drawn with a
 * plain one, which shows its first texture in the same light. One that is met during play may be left out for the frames the
 * plain one is made in.
 */
namespace BuildingDraw {

/** Has the programs of a newer building made, as soon as its root is read, the plain ones first. A stock one needs none. */
void Prepare(const BuildingRoot& root);

/** Waits for the plain programs of the buildings that were read, behind a loading screen. */
void FinishPlain();

/**
 * Whether the programs of the player's files are to draw a stock building, as far as they can: on the stock maps that CMap::DrawsNewer says it
 * of, until it is known that the player has none.
 */
bool TakesStock(const BuildingRoot& root);

/**
 * Before the visible groups, once the shadow maps are drawn and the view is set. Two views of a frame come one after the other, each whole:
 * Begin forgets what is left of the one before.
 *
 * @param isMirrored  the view is what the water mirrors, not that of the screen
 */
void Begin(bool isMirrored = false);

/**
 * The placed group the next calls of AddGroup are for. All three have to live until then.
 *
 * @param lighting     the lights that reach it
 * @param highlighted  whether the building is one the player points at
 */
void SetGroup(const CMapObjDef& def, CMapObjDefGroup& group, const CM2Lighting& lighting, bool highlighted);

/**
 * Whether two levels of detail of a group of a newer building can be shown one over the other, by the share of their pixels: only the
 * programs of the player's files do it. After SetGroup.
 */
bool CanFade();

/**
 * The next calls of AddGroup are for one of two levels of the group. The one that leaves is added first. SetGroup alone is for one that is
 * whole.
 *
 * @param share      how much of the pixels of its solid parts is drawn, in the prepass and in the colours. One of the two levels is whole:
 *                   what the player's programs do not draw is drawn for that one alone
 * @param paneShare  how much of what is seen through is seen, by its alpha. That of the other level is what lacks to 1. With 0 none of the
 *                   level is added
 */
void SetLevel(float share, float paneShare);

/**
 * Whether a level of a group of a newer building can come or go little by little now: its textures are there, and the player's programs for
 * parts that are whole and for those that are not. What is missing is asked for.
 *
 * @param level  as in CMapObj::GetGroupLevel, one that is read
 */
FadeState AskFade(CMapObj& building, uint32_t groupNum, uint32_t level);

/**
 * Adds what the current frustum sees of the group and was not added yet.
 *
 * @param index  0 for the first frustum of the group in this frame
 * @return       false when the group is not for these programs: the caller draws it
 */
bool AddGroup(CMapObjGroup& group, uint32_t index);

/**
 * Draws what was added, but for what is seen through.
 *
 * @return the placed groups that were taken by AddGroup and that these programs cannot draw in this view, until the next Begin: the caller
 *         draws them, as it would have when AddGroup says no, which it does from here on
 */
std::span<CMapObjDefGroup* const> End();

/**
 * Draws the rest, once: after the sky, the solid models and the liquids, and before the models that are seen through. Without
 * anything to draw it does nothing. What it was not called for is forgotten at the next Begin.
 */
void DrawSeenThrough();

/**
 * The scene the buildings of this view opened for the programs of the player's files, made ready for the frame being recorded: the models
 * of the view share it. From the first group of a view to the next Begin, or from End where the passes over the screen opened it.
 *
 * @return null when neither a building of the view nor the passes opened one
 */
BuildingScene* PrepareScene();
/// What the last Begin was told: the view is the one of a water that mirrors.
bool IsMirrored();

/** Of the last view. */
struct StockCounts {
    /// Of the stock buildings, with the programs of the player's files, and with those of the game.
    uint32_t groups = 0;
    uint32_t left = 0;
    /// Those of the groups that were taken.
    uint32_t batches = 0;
    /// Why groups were left: a way to mix that these programs do not have, no memory, and a program or a picture on its way or refused.
    uint32_t otherBlend = 0;
    uint32_t noMemory = 0;
    uint32_t notReady = 0;
};

const StockCounts& LastStockCounts();

/**
 * The solid surfaces of the parts of a file (CMapObj::ReadPart), as they are drawn wherever the building stands: found once, and again when a
 * texture has another number or a buffer is another one.
 */
class FarParts {
    public:
    /// Before they are drawn in a frame: the buffers are there, and the textures are told to be in use. The textures of all parts are there
    /// (CMapObj::HasPartTextures). @return false without memory
    bool Find(std::span<const std::unique_ptr<CMapObjGroup>> parts);

    private:
    friend class FarPicture;

    struct Buffers {
        CGxBuf* vertices = nullptr;
        CGxBuf* indices = nullptr;
        CGxBuf* firstColors = nullptr;
        CGxBuf* layers = nullptr;

        bool operator==(const Buffers&) const = default;
    };

    struct Surface {
        const BuildingMaterial* material = nullptr;
        BuildingDrawData::Material* drawn = nullptr;
        std::array<uint32_t, BuildingMaterial::MAX_TEXTURES> words = {};
    };

    bool m_isFound = false;
    /// TextureReplacements when the words were found.
    uint32_t m_replacements = 0;
    std::vector<Buffers> m_buffers;
    std::vector<Surface> m_surfaces;
    /// BuildingPart::surface is a place in m_surfaces.
    std::vector<BuildingPart> m_parts;
};

/**
 * The buildings that are far away: in a scene of their own beside that of the view, once the view is drawn, with the programs of the player's
 * files alone. Those of one file are drawn at once. What is seen through is left out.
 */
class FarPicture {
    public:
    /**
     * @param toClip  as for BuildingScene::ShowFar
     * @param places  how many SetPlace gives
     */
    void Open(const C44Matrix& toView, const C44Matrix* toClip, uint32_t places);
    /// Any thread. @param toWorld  of the building, relative to the camera
    void SetPlace(uint32_t place, const C44Matrix& toWorld) { this->m_scene.SetPlace(place, toWorld); }
    /// Once for each file that is drawn. @return what Add is given for it
    uint32_t AddFile(const FarParts& file);
    /**
     * Adds a file at some places, one after the other: 1 to ModernPrograms::BUILDING_MAX_PLACEMENTS.
     *
     * @param name   what they are, never read: the same address is the same from one frame to the next, and no other draw of the frame has it
     * @param share  how much of its pixels is drawn, 0 to 1
     */
    void Add(const FarParts& file, uint32_t number, const void* name, uint32_t firstPlace, uint32_t count, float share);
    /// Makes the scene ready and draws what was added. The models that are far share the scene from here on. @return the triangles
    uint64_t Draw();
    /// Once those are drawn: the view goes on with the scene it had. After each Draw.
    void Close();
    const ModernPrograms::BuildingFrame& Frame() const { return this->m_scene.Frame(); }

    private:
    BuildingScene m_scene;
    std::vector<BuildingPart> m_parts;
    /// The light of outside.
    uint32_t m_outside = 0;
    /// The scene of the view, while this one is drawn.
    const BuildingScene* m_before = nullptr;
};

/** For the tools: false has the client's own programs draw the newer buildings too, as far as they can. */
void SetEnabled(bool enabled);

/** For the tools: false leaves the programs of the player's files out. */
void UsePlayersPrograms(bool use);

} // namespace BuildingDraw
