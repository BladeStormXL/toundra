#include "engine/models/FarModels.h"
#include <algorithm>
#include <cmath>
#include <functional>
#include "engine/base/Jobs.h"
#include "engine/graphics/device/CGxDevice.h"
#include "engine/graphics/device/ModelRenderer.h"
#include "engine/graphics/device/WorldRenderer.h"
#include "engine/graphics/textures/Texture.h"
#include "engine/models/M2Cache.h"
#include "engine/models/M2Shared.h"
#include "engine/models/ModelDraws.h"
#include "engine/models/ModelFilePrograms.h"
#include "engine/models/ModelGeometry.h"
#include "engine/models/ModelStockShaders.h"

namespace Modern = ModernPrograms;

namespace {

/// The value of a track at the start of its first sequence.
template <class T>
T FirstValue(const ModelTrack<T>& track, const T& otherwise) {
    return track.sequences.empty() || track.sequences.front().values.empty() ? otherwise : track.sequences.front().values.front();
}

float Value(ModelFixed16 value) {
    return static_cast<float>(value.value) / 32767.0f;
}

const FarModelParts& PartsOf(CM2Shared& file) {
    if (file.m_farParts) {
        return *file.m_farParts;
    }

    const ModelData& data = file.Model();
    const ModelSkin& skin = *file.GetSkin();
    const ModelDrawnBatches& drawn = file.GetDraws().drawn;
    auto parts = std::make_shared<FarModelParts>();

    for (const ModelDrawnBatch& drawnBatch : drawn.batches) {
        const ModelBatch& batch = drawnBatch.batch;
        FarModelParts::Part part;
        part.material = ModelFilePrograms::MaterialOf(data, drawn, drawnBatch);

        if (batch.IsSheet() || part.material.blend > Modern::ModelBlend::CutOut || !part.material.writesDepth || IsRefusedShader(part.material.shader)) {
            continue;
        }

        const std::span<const ModelTextureStage> stages = drawn.Stages(batch);
        const auto weightOf = [&](size_t stage) {
            constexpr ModelFixed16 WHOLE = { 32767 };
            return stage < stages.size() && stages[stage].weight < data.textureWeights.size() ? Value(FirstValue(data.textureWeights[stages[stage].weight], WHOLE)) : 1.0f;
        };
        float alpha = 1.0f;

        for (uint32_t i = 0; i < part.state.weights.size(); i++) {
            part.state.weights[i] = weightOf(i);
        }

        if (batch.color < data.colors.size()) {
            const C3Vector colour = FirstValue(data.colors[batch.color].color, C3Vector(1.0f, 1.0f, 1.0f));
            part.state.colour = { colour.x, colour.y, colour.z };
            alpha = Value(FirstValue(data.colors[batch.color].alpha, ModelFixed16{ 32767 }));
        }

        const bool isCrossfade = batch.effect == ModelBatch::EFFECT_CROSSFADE || batch.effect == ModelBatch::EFFECT_MASKED_CROSSFADE;

        // The models that are near do not show it then either.
        if (alpha <= 0.0f || (!isCrossfade && part.state.weights[0] <= 0.0f)) {
            continue;
        }

        for (uint32_t i = 0; i < std::min<size_t>(stages.size(), part.textures.size()); i++) {
            part.textures[i] = stages[i].texture < data.textures.size() ? stages[i].texture : FarModelParts::NONE;
        }

        const ModelFileMaterial& settings = data.materials[batch.material];
        const ModelSection& section = skin.sections[batch.section];
        part.state.inRoom = settings.flags & ModelFileMaterial::F_NO_SHADOW_RECEIVE;
        part.culling = settings.flags & ModelFileMaterial::F_TWO_SIDED ? 0 : 1;
        part.depthTest = !(settings.flags & ModelFileMaterial::F_NO_DEPTH_TEST);
        part.firstIndex = section.firstIndex;
        part.indexCount = section.indexCount;
        parts->triangles += section.indexCount / 3;
        parts->parts.push_back(part);
    }

    file.m_farParts = std::move(parts);
    return *file.m_farParts;
}

/// @return false while one is on its way
bool FindWords(WorldRenderer& world, const CM2Shared& file, const FarModelParts::Part& part, std::array<uint32_t, Modern::MODEL_MAX_PICTURES>& words) {
    const std::span<const HTEXTURE> textures = file.GetTextures();

    for (uint32_t i = 0; i < part.textures.size(); i++) {
        const HTEXTURE texture = part.textures[i] < textures.size() ? textures[part.textures[i]] : nullptr;
        words[i] = 0;

        if (texture) {
            CGxTex* const image = TextureGetGxTex(texture, 0, nullptr);
            words[i] = image ? world.TextureWord(image) : 0;

            if (!(words[i] & GXVK_TEXTURE_NUMBER_MASK)) {
                return false;
            }
        }
    }

    return true;
}

} // namespace

uint32_t FarModels::StepOf(float share) {
    return std::max(static_cast<uint32_t>(std::ceil(std::clamp(share, 0.0f, 1.0f) * static_cast<float>(SHARE_STEPS))), 1u);
}

bool FarModels::IsReady(CM2Shared& file) {
    JOBS_ASSERT_SERIAL();
    ModelRenderer* const renderer = g_theGxDevicePtr->Models();
    WorldRenderer* const world = g_theGxDevicePtr->World();

    if (!renderer || !world || !renderer->HasPrograms()) {
        return false;
    }

    bool isReady = true;
    std::array<uint32_t, Modern::MODEL_MAX_PICTURES> words;

    // To the end, though one is missing: all are asked for.
    for (const FarModelParts::Part& part : PartsOf(file).parts) {
        const bool hasProgram = renderer->FindKind(part.material, Modern::ModelVertices::OneBone, false, ModelCover::Whole) == ModelRenderer::Kind::Ready;
        const bool hasPictures = FindWords(*world, file, part, words);
        isReady = isReady && hasProgram && hasPictures;
    }

    if (!isReady || PartsOf(file).parts.empty()) {
        return isReady;
    }

    // A model that was near left it in the list of the files whose buffers go when they are not used: what is drawn from here is used too, or
    // they would go between the culling and the draws.
    file.m_cache->LinkToSharedUpdateList(&file);
    return file.GetGeometry()->FillBuffers();
}

FarModels::Counts FarModels::Draw(const Modern::SceneFrame& frame, std::span<Copy> copies) {
    JOBS_ASSERT_SERIAL();
    static std::vector<ModelViewSurface> s_surfaces;
    static std::vector<Modern::ModelState> s_states;
    static std::vector<Modern::ModelPlacement> s_places;
    static std::vector<const C44Matrix*> s_bones;
    static std::vector<ModelRun> s_runs;
    static std::vector<ModelPart> s_parts;
    ModelRenderer* const renderer = g_theGxDevicePtr->Models();
    WorldRenderer* const world = g_theGxDevicePtr->World();
    Counts counts;

    if (!renderer || !world || copies.empty()) {
        return counts;
    }

    s_surfaces.clear();
    s_states.clear();
    s_places.clear();
    s_bones.clear();
    s_runs.clear();
    s_parts.clear();

    for (Copy& copy : copies) {
        copy.share = static_cast<float>(StepOf(copy.share)) / static_cast<float>(SHARE_STEPS);
    }

    std::ranges::sort(copies, [](const Copy& a, const Copy& b) { return a.file != b.file ? std::less<CM2Shared*>()(a.file, b.file) : a.share > b.share; });
    constexpr uint32_t MOST = ModelRenderer::MostCopies(1);
    CM2Shared* before = nullptr;
    uint32_t firstSurface = 0;

    for (size_t first = 0; first < copies.size();) {
        CM2Shared& file = *copies[first].file;
        const float share = copies[first].share;
        const std::vector<FarModelParts::Part>& parts = PartsOf(file).parts;
        size_t end = first;
        ModelRun run;
        run.firstCopy = static_cast<uint32_t>(s_places.size());

        while (end < copies.size() && copies[end].file == &file && copies[end].share == share && end - first < MOST) {
            Modern::ModelPlacement& place = s_places.emplace_back();
            place.bonesToView = true;
            s_bones.push_back(copies[end].toView);
            end++;
        }

        run.copyCount = static_cast<uint32_t>(end - first);

        if (before != &file) {
            before = &file;
            firstSurface = static_cast<uint32_t>(s_surfaces.size());

            for (const FarModelParts::Part& part : parts) {
                ModelViewSurface& surface = s_surfaces.emplace_back();
                std::array<uint32_t, Modern::MODEL_MAX_PICTURES> words;
                surface.material = part.material;
                FindWords(*world, file, part, words);
                std::ranges::copy(words, surface.textures.begin());
            }
        }

        for (uint32_t i = 0; i < parts.size(); i++) {
            const FarModelParts::Part& of = parts[i];
            ModelPart& part = s_parts.emplace_back();
            part.run = static_cast<uint32_t>(s_runs.size());
            part.surface = firstSurface + i;
            part.state = static_cast<uint32_t>(s_states.size());
            part.vertexBuffer = file.GetGeometry()->VertexBuffer();
            part.indices = file.GetGeometry()->IndexBuffer();
            part.firstIndex = of.firstIndex;
            part.indexCount = of.indexCount;
            part.culling = of.culling;
            part.depthTest = of.depthTest;
            s_states.push_back(of.state);
            s_states.back().drawnShare = share;
        }

        s_runs.push_back(run);
        first = end;
    }

    ModelView view;
    view.frame = frame;
    view.surfaces = s_surfaces;
    view.states = s_states;
    view.places = s_places;
    view.bones = s_bones;
    view.runs = s_runs;
    view.parts = s_parts;
    renderer->Prepare(view);

    for (uint32_t i = 0; i < s_parts.size(); i++) {
        if (renderer->CanDraw(i)) {
            if (!counts.draws++) {
                renderer->Begin();
            }

            renderer->Draw(i);
            counts.triangles += static_cast<uint64_t>(s_parts[i].indexCount / 3) * s_runs[s_parts[i].run].copyCount;
        }
    }

    counts.copies = static_cast<uint32_t>(copies.size());
    return counts;
}
