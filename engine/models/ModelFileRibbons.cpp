#include "engine/models/ModelFileRibbons.h"
#include <algorithm>
#include <vector>
#include "engine/base/Jobs.h"
#include "engine/base/Profile.h"
#include "engine/graphics/device/CGxDevice.h"
#include "engine/graphics/device/FileRibbonRenderer.h"
#include "engine/graphics/device/WorldRenderer.h"
#include "engine/graphics/device/gpu-resources/CGxTex.h"
#include "engine/graphics/device/world-programs/Records.h"
#include "engine/graphics/particles/RibbonEmitter.h"
#include "engine/graphics/textures/Texture.h"
#include "engine/math/C3Vector.h"
#include "engine/math/C44Matrix.h"
#include "engine/models/M2Cache.h"
#include "engine/models/M2Model.h"
#include "engine/models/M2Scene.h"
#include "engine/models/M2Shared.h"
#include "engine/models/ModelDraws.h"
#include "engine/models/ModelFileParticles.h"
#include "engine/models/ModelFilePrograms.h"
#include "engine/models/data/ModelData.h"

namespace {

namespace Modern = ModernPrograms;

/// The flag of a material whose edge fades where it comes near what is behind it.
constexpr uint16_t SOFT_EDGE = 0x1000;

constexpr uint32_t NONE = 0xFFFFFFFF;

/** A ribbon of the pass that is drawn here, or not at all. */
struct Drawn {
    /// In the order of the pass.
    uint32_t place = 0;
    /// In the draws of the renderer, or NONE for a ribbon that shows nothing.
    uint32_t draw = NONE;
    CM2Shared* shared = nullptr;
};

/** Who draws the ribbons of a file: all of them the same, or a model would be half of one look and half of another. */
struct Choice {
    const CM2Shared* shared = nullptr;
    bool isHere = false;
};

uint32_t s_pass = 0;
uint32_t s_cursor = 0;
std::vector<Drawn> s_drawn;
std::vector<FileRibbonDraw> s_draws;
/// Of each draw.
std::vector<Modern::RibbonCut> s_cuts;
std::vector<Choice> s_choices;
std::vector<Modern::RibbonPiece> s_pieces;
std::vector<Modern::RibbonPart> s_parts;
std::vector<Modern::RibbonPoint> s_points;
std::vector<CRibbonEmitter::Edge> s_edges;
/// The log has its line.
bool s_said = false;

bool IsFileRibbon(const M2Element& element) {
    return element.m_type == M2_ELEMENT_RIBBON && element.m_model->m_shared->GetDraws().ribbons[element.index].newer;
}

Modern::Vector3 From(const C3Vector& eye, const C3Vector& place) {
    return { place.x - eye.x, place.y - eye.y, place.z - eye.z };
}

/// Until all of them are there it is not drawn: the first one alone may be the mask of the others.
bool HasTextures(const M2Element& element) {
    const CM2Model& model = *element.m_model;
    const ModelRibbon& ribbon = model.m_shared->GetDraws().ribbons[element.index];
    return std::ranges::all_of(ribbon.textures, [&](uint16_t texture) { return texture >= model.m_shared->m_textureCount || !model.m_textures[texture] || TextureIsLoaded(model.m_textures[texture]); });
}

/// How a texture of a ribbon lies on it: in its cell of the picture, then moved by the transform the file gives it.
Modern::RibbonLayer LayerOf(const CM2Model& model, const ModelRibbon& ribbon, const CAaRect& cell, uint32_t number) {
    const ModelData& data = model.m_shared->Model();
    const uint32_t flags = data.textures[ribbon.textures[number]].flags;
    Modern::RibbonLayer layer;
    layer.clampU = !(flags & ModelTexture::F_WRAP_U);
    layer.clampV = !(flags & ModelTexture::F_WRAP_V);
    Modern::Vector2 scale = { 1.0f, 1.0f };
    Modern::Vector2 move;

    if (const uint16_t transform = ribbon.textureTransforms[number]; transform < data.textureTransforms.size()) {
        const C44Matrix& matrix = model.m_textureMatrices[transform];
        scale = { matrix.a0, matrix.b1 };
        move = { matrix.d0, matrix.d1 };
    }

    // The cell has its first coordinate in y and its second in x.
    layer.scale = { (cell.maxY - cell.minY) * scale.x, (cell.maxX - cell.minX) * scale.y };
    layer.move = { cell.minY * scale.x + move.x, cell.minX * scale.y + move.y };
    return layer;
}

/// @return false for the ribbons of a file that the programs of the game have to draw
bool IsDrawnHere(FileRibbonRenderer& renderer, const CM2Shared& shared) {
    if (const auto known = std::ranges::find(s_choices, &shared, &Choice::shared); known != s_choices.end()) {
        return known->isHere;
    }

    const bool isHere = std::ranges::none_of(shared.GetDraws().ribbons, [&](const ModelRibbon& ribbon) {
        const uint32_t blend = ModelDraws::RibbonMaterial(shared.Model(), ribbon).blend;
        return blend > static_cast<uint32_t>(Modern::ModelBlend::AddedOver) || renderer.Refuses(Modern::RibbonTextures(ribbon.textures.size()), static_cast<Modern::ModelBlend>(blend));
    });
    s_choices.push_back({ &shared, isHere });
    return isHere;
}

/// @return false for a ribbon that has nothing to draw
bool MakeDraw(WorldRenderer& world, const M2Element& element, const C3Vector& eye, FileRibbonDraw& draw, Modern::RibbonCut& cut) {
    const CM2Model& model = *element.m_model;
    const ModelData& data = model.m_shared->Model();
    const ModelRibbon& ribbon = model.m_shared->GetDraws().ribbons[element.index];
    const ModelFileMaterial& material = ModelDraws::RibbonMaterial(data, ribbon);
    const CRibbonEmitter& emitter = *model.m_ribbonEmitters[element.index];

    if (ribbon.textures.empty()) {
        return false;
    }

    draw.look.textures = Modern::RibbonTextures(ribbon.textures.size());

    for (uint32_t i = 0; i < draw.look.textures; i++) {
        CGxTex* const texture = model.m_textures[ribbon.textures[i]] ? TextureGetGxTex(model.m_textures[ribbon.textures[i]], 0, nullptr) : nullptr;
        draw.textures[i] = texture ? world.TextureWord(texture) : 0;

        if (!(draw.textures[i] & GXVK_TEXTURE_NUMBER_MASK)) {
            return false;
        }

        draw.look.layers[i] = LayerOf(model, ribbon, emitter.GetTextureCell(), i);
    }

    draw.blend = static_cast<Modern::ModelBlend>(material.blend);
    draw.testsDepth = !(material.flags & ModelFileMaterial::F_NO_DEPTH_TEST);
    draw.writesDepth = !(material.flags & ModelFileMaterial::F_NO_DEPTH_WRITE);
    draw.look.softEdge = (material.flags & SOFT_EDGE) != 0;
    // The trail keeps the alphas it was born with. The model fades as a whole.
    const float fade = std::clamp(model.m_effectiveAlpha, 0.0f, 1.0f);
    draw.fades = fade * emitter.GetLeastAlpha() < CM2Model::WHOLE_ALPHA;
    // What is added whole is not faded by its alpha.
    const bool isAddedWhole = draw.blend == Modern::ModelBlend::AddedWhole || draw.blend == Modern::ModelBlend::AddedOver;

    emitter.GetEdges(s_edges);
    s_points.clear();

    for (const CRibbonEmitter::Edge& edge : s_edges) {
        const C44Matrix* const frame = model.m_frameOfReference;
        const C3Vector& colour = edge.tint.colour;
        const float alpha = edge.tint.alpha * fade;
        const float shown = isAddedWhole ? alpha : 1.0f;
        s_points.push_back({ { From(eye, frame ? edge.below * *frame : edge.below), From(eye, frame ? edge.above * *frame : edge.above) }, edge.age, { colour.x * shown, colour.y * shown, colour.z * shown, alpha } });
    }

    cut.firstPiece = static_cast<uint32_t>(s_pieces.size());
    cut.pieceCount = Modern::MakeRibbonCurve(s_points, emitter.GetLifeSpan(), s_pieces);
    return cut.pieceCount != 0;
}

} // namespace

uint32_t ModelFileRibbons::Write(const CM2Scene& scene, const C44Matrix& toView, std::span<const M2Element> elements, std::span<const uint32_t> order) {
    JOBS_ASSERT_SERIAL();
    s_pass++;
    s_cursor = 0;
    s_drawn.clear();
    s_draws.clear();
    s_cuts.clear();
    s_choices.clear();
    s_pieces.clear();
    s_parts.clear();

    if (std::ranges::none_of(order, [&](uint32_t element) { return IsFileRibbon(elements[element]); })) {
        return s_pass;
    }

    PROFILE_ZONE_N("M2 file ribbons");
    FileRibbonRenderer* const renderer = g_theGxDevicePtr->FileRibbons();
    WorldRenderer* const world = g_theGxDevicePtr->World();
    Modern::SceneFrame frame;
    ModelFilePrograms::WindowView ofWindow;

    // The setting of the particles is theirs too: both are the effects of the newer files.
    if (!renderer || !world || !ModelFileParticles::IsWanted() || !renderer->HasPrograms()) {
        return s_pass;
    }

    // No light, no lamp and no fog act on them: of a window they need the projection alone.
    if (scene.m_isWindow ? !ModelFilePrograms::FindWindowView(scene, toView, {}, ofWindow) : !renderer->HasFrame() || !ModelFilePrograms::FindFrame(scene, toView, frame)) {
        return s_pass;
    }

    // The places are taken from the eye, so that they are exact far from the middle of the world.
    const C3Vector eye(scene.m_viewInv.d0, scene.m_viewInv.d1, scene.m_viewInv.d2);

    for (uint32_t place = 0; place < order.size(); place++) {
        const M2Element& element = elements[order[place]];
        FileRibbonDraw draw;
        Modern::RibbonCut cut;

        if (!IsFileRibbon(element) || !IsDrawnHere(*renderer, *element.m_model->m_shared)) {
            continue;
        }

        Drawn& drawn = s_drawn.emplace_back(place, NONE, element.m_model->m_shared);

        if (HasTextures(element) && MakeDraw(*world, element, eye, draw, cut)) {
            drawn.draw = static_cast<uint32_t>(s_draws.size());
            s_draws.push_back(draw);
            s_cuts.push_back(cut);
        }
    }

    if (s_draws.empty()) {
        return s_pass;
    }

    // What is blended is drawn from the furthest to the nearest.
    Modern::CutRibbons(s_pieces, s_cuts, renderer->Room(), s_parts);
    C44Matrix view = scene.m_view;
    view.Translate(eye);
    FileRibbonView ribbons;
    ribbons.toView.m = { view.a0, view.a1, view.a2, view.a3, view.b0, view.b1, view.b2, view.b3, view.c0, view.c1, view.c2, view.c3, view.d0, view.d1, view.d2, view.d3 };
    ribbons.pieces = s_pieces;
    ribbons.parts = s_parts;
    ribbons.draws = s_draws;
    ribbons.cuts = s_cuts;
    ribbons.window = scene.m_isWindow ? &ofWindow.frame : nullptr;
    const uint32_t shown = renderer->Prepare(ribbons);
    const FileRibbonCounts counts = renderer->Counts();

    if (scene.m_isWindow) {
        ModelFilePrograms::NoteLateInWindow(counts.loading + counts.notReady);
    }

    if (shown && !s_said) {
        s_said = true;
        CGxDevice::Log("Models: ribbons of the newer files: %zu in a pass, %u drawn by the programs of the player's files, %u late, %u without programs, %u without memory or frame", s_draws.size(), counts.drawn, counts.loading, counts.refused, counts.notReady);
    }

    return s_pass;
}

bool ModelFileRibbons::Draw(uint32_t pass, uint32_t index) {
    // Another scene may be drawn in the middle of a pass, by the callback of a model.
    if (pass != s_pass) {
        return false;
    }

    while (s_cursor < s_drawn.size() && s_drawn[s_cursor].place < index) {
        s_cursor++;
    }

    if (s_cursor == s_drawn.size() || s_drawn[s_cursor].place != index) {
        return false;
    }

    const Drawn& drawn = s_drawn[s_cursor++];

    // The programs of the game would put its first texture alone on it, which may be the mask of the others: one that finds no room, or that
    // is on its way, is not drawn at all.
    if (drawn.draw != NONE) {
        g_theGxDevicePtr->FileRibbons()->Draw(drawn.draw);
    }

    drawn.shared->m_cache->LinkToSharedUpdateList(drawn.shared);
    return true;
}
