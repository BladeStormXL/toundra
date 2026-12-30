#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <span>
#include <vector>
#include "engine/models/M2Model.h"
#include "engine/base/Jobs.h"
#include "engine/graphics/device/CGxDevice.h"
#include "engine/graphics/device/Gx.h"
#include "engine/graphics/device/WorldRenderer.h"
#include "engine/graphics/device/gpu-resources/CGxBuf.h"
#include "engine/graphics/device/gpu-resources/CGxTex.h"
#include "engine/graphics/shader-effects/CShaderEffect.h"
#include "engine/graphics/textures/Texture.h"
#include "engine/models/M2Cache.h"
#include "engine/models/M2ModelGroup.h"
#include "engine/models/M2Scene.h"
#include "engine/models/ModelDraws.h"
#include "engine/models/ModelFilePrograms.h"
#include "engine/models/ModelGeometry.h"
#include "engine/models/ModelMaterials.h"
#include "engine/storm/storm.h"

// What is asked of a model for each of its draws: its parts and how much of them is seen, its materials, its buffers, its shadow.

void CModelBatchList::Add(CM2Model* model, uint32_t batchIndex) {
    if (this->m_count < this->m_maxCount) {
        this->m_batches[this->m_count].m_model = model;
        this->m_batches[this->m_count].m_batchIndex = batchIndex;
        this->m_batches[this->m_count++].m_count = 1;
        this->m_isSorted = false;
    }
}

bool CM2Model::CanGroupBatches() const {
    if (!(M2GetCacheFlags() & CM2Cache::CACHE_FLAGS::CACHE_BATCH_DOODADS) || !(this->m_runtimeFlags & M2_FLAGS::M2_UNKNOWN_10)) {
        return false;
    }

    const CM2Lighting* lighting = this->m_currentLighting;
    return !lighting || !lighting->m_lightCount;
}

BOOL CM2Model::IsBatchDoodadCompatible(const ModelBatch& batch) {
    return (batch.flags & ModelBatch::F_DRAWS_IN_GROUPS) && this->CanGroupBatches();
}

std::span<const ModelDrawnBatch> CM2Model::GetDrawnBatches() const {
    return this->m_optGeo ? this->m_optGeo->m_batches : this->m_shared->GetDraws().drawn.batches;
}

std::span<const ModelSection> CM2Model::GetDrawnSections() const {
    return this->m_optGeo ? std::span<const ModelSection>(this->m_optGeo->m_skinSections) : this->m_shared->GetSkin()->sections;
}

uint32_t CM2Model::GetDrawnPart(uint32_t batch) const {
    return this->m_optGeo ? this->m_optGeo->m_batchRanges[batch].m_first : batch;
}

bool CM2Model::IsBatchShown(const ModelBatch& batch) const {
    // The hidden parts are not among those that are joined.
    return this->m_optGeo || this->m_skinSections[batch.section];
}

/// @param weight  a number of ModelData::textureWeights, or ModelTextureStage::NONE
static float GetAlpha(const CM2Model& model, uint16_t color, uint16_t weight) {
    float alpha = model.m_alpha;

    if (color < model.m_shared->Model().colors.size()) {
        alpha *= model.m_colors[color].m_alphaTrack.m_currentValue;
    }

    return weight != ModelTextureStage::NONE ? alpha * model.m_textureWeights[weight].m_currentValue : alpha;
}

/// Whether the weight of the first texture is how much of the batch is seen. Where the textures fade into each other it is how much of the
/// first is left: the batch stays whole when the others have taken its place.
static bool FadesByFirstTexture(const ModelBatch& batch) {
    return batch.stageCount && (batch.flags & ModelBatch::F_STOCK_EFFECT || (batch.effect != ModelBatch::EFFECT_CROSSFADE && batch.effect != ModelBatch::EFFECT_MASKED_CROSSFADE));
}

float CM2Model::GetBatchAlpha(const ModelBatch& batch) const {
    return this->GetBatchAlpha(batch, this->m_shared->GetDraws());
}

float CM2Model::GetBatchAlpha(const ModelBatch& batch, const ModelDraws& draws) const {
    return GetAlpha(*this, batch.color, FadesByFirstTexture(batch) ? draws.drawn.stages[batch.firstStage].weight : ModelTextureStage::NONE);
}

float CM2Model::GetFileBatchAlpha(const ModelBatch& batch) const {
    return GetAlpha(*this, batch.color, FadesByFirstTexture(batch) ? this->m_shared->GetSkin()->stages[batch.firstStage].weight : ModelTextureStage::NONE);
}

float CM2Model::SightShare() const {
    float share = this->m_sightShare;

    for (const CM2Model* parent = this->m_attachParent; parent; parent = parent->m_attachParent) {
        share *= parent->m_sightShare;
    }

    return share;
}

bool CM2Model::IsBatchTransparent(const ModelData& data, const ModelBatch& batch, float alpha) {
    const uint32_t lowest = batch.layer <= batch.material ? batch.material - batch.layer : batch.material;
    return data.materials[lowest].blend > M2BLEND_ALPHA_KEY || alpha < CM2Model::WHOLE_ALPHA;
}

void CM2Model::UpdateMaterials(WorldRenderer& renderer) {
    JOBS_ASSERT_SERIAL();
    STORM_ASSERT(this->m_runtimeFlags & M2_FLAGS::M2_INITIALIZED);
    const uint32_t replacements = TextureReplacements();
    const int32_t frame = g_theGxDevicePtr->m_frameCount;

    if (this->m_materials && this->m_materialsFixed && this->m_materialReplacements == replacements) {
        this->m_materialsFrame = frame;
        return;
    }

    ModelMaterials& materials = this->m_shared->GetMaterials();
    const std::span<const ModelTexture> textures = this->m_shared->Model().textures;
    this->m_materialsFrame = -1;

    if (!this->m_materials || this->m_materialReplacements != replacements) {
        static std::vector<uint32_t> s_words;
        s_words.clear();

        for (const uint32_t place : materials.Textures()) {
            uint32_t& word = s_words.emplace_back(0);

            if (!this->m_textures[place]) {
                continue;
            }

            CGxTex* const texture = TextureGetGxTex(this->m_textures[place], 0, nullptr);
            word = texture ? renderer.TextureWord(texture) : 0;

            // It is on its way, or there is no number left for it: 0 would be black.
            if (!(word & GXVK_TEXTURE_NUMBER_MASK)) {
                return;
            }

            // Models of other files may share the texture and repeat it otherwise.
            word = WrapTextureWord(word, textures[place].flags & ModelTexture::F_WRAP_U, textures[place].flags & ModelTexture::F_WRAP_V);
        }

        if (!this->m_materials || !ModelMaterials::Matches(*this->m_materials, s_words)) {
            this->ReleaseMaterials();
            this->m_materials = materials.Acquire(renderer, s_words);

            if (!this->m_materials) {
                return;
            }
        }

        this->m_materialReplacements = replacements;
        this->m_materialsFixed = std::ranges::none_of(materials.Textures(), [&](uint32_t place) { return textures[place].kind && this->m_textures[place]; });
    }

    const bool settled = std::ranges::all_of(materials.Textures(), [&](uint32_t place) {
        // Those the file names are written once.
        if (!textures[place].kind || !this->m_textures[place]) {
            return true;
        }

        const CGxTex* const texture = TextureGetGxTex(this->m_textures[place], 0, nullptr);
        return texture && !texture->m_needsUpdate && texture->m_writtenFrame != frame;
    });
    this->m_materialsFrame = settled ? frame : -1;
}

ModelMaterial CM2Model::GetMaterial(uint32_t batch, const ModelSection& section) const {
    if (this->m_materialsFrame != g_theGxDevicePtr->m_frameCount) {
        return {};
    }

    // One made of several has what they share.
    return this->m_shared->m_materials->Find(*this->m_materials, this->GetDrawnPart(batch), section.boneInfluences);
}

bool CM2Model::SetBuffers() {
    if (!this->m_shared->SetBuffers()) {
        return false;
    }

    if (!this->m_optGeo) {
        return true;
    }

    CGxBuf* const buf = this->m_optGeo->m_indexBuf;

    if (!GxBufValid(buf)) {
        std::vector<uint16_t> indices;
        indices.reserve(buf->m_itemCount);
        const std::span<const ModelDrawnBatch> parts = this->m_shared->GetDraws().drawn.batches;
        const std::span<const uint16_t> source = this->m_shared->GetGeometry()->Indices();

        for (const M2BatchRange& range : this->m_optGeo->m_batchRanges) {
            for (uint32_t part = range.m_first; part <= range.m_last; part++) {
                const uint16_t number = parts[part].batch.section;

                if (this->m_skinSections[number]) {
                    const ModelSection& section = this->m_shared->GetSkin()->sections[number];
                    const std::span<const uint16_t> own = source.subspan(section.firstIndex, section.indexCount);
                    indices.insert(indices.end(), own.begin(), own.end());
                }
            }
        }

        STORM_ASSERT(indices.size() == buf->m_itemCount);
        GxBufData(buf, indices.data(), static_cast<uint32_t>(std::span(indices).size_bytes()), 0);

        if (!GxBufValid(buf)) {
            return false;
        }
    }

    g_theGxDevicePtr->PrimIndexPtr(buf);
    return true;
}

int32_t CM2Model::GetRegionBounds(const ModelSection& section, CAaBox& box, C44Matrix& matrix) {
    if (section.vertexCount < 4) {
        return 0;
    }

    const std::span<const ModelVertex> vertices = this->m_shared->GetGeometry()->Vertices().subspan(section.firstVertex, section.vertexCount);
    C44Matrix transform;
    C3Vector positions[4];
    C2Vector texCoords[4];

    box.b = C3Vector(FLT_MAX, FLT_MAX, FLT_MAX);
    box.t = C3Vector(-FLT_MAX, -FLT_MAX, -FLT_MAX);

    for (size_t i = 0; i < vertices.size(); i++) {
        const ModelVertex& vertex = vertices[i];

        if (!section.boneInfluences) {
            if (!i) {
                transform = this->m_boneMatrices[section.bone] * this->m_scene->m_viewInv;
            }
        } else if (!i || !M2SameBones(vertex, vertices[i - 1])) {
            M2BlendBoneMatrices(this->m_boneMatrices, vertex, &transform);

            transform *= this->m_scene->m_viewInv;
        }

        C3Vector position = vertex.position * transform;

        if (position.x < box.b.x) {
            box.b.x = position.x;
        }

        if (position.y < box.b.y) {
            box.b.y = position.y;
        }

        if (position.z < box.b.z) {
            box.b.z = position.z;
        }

        if (box.t.x < position.x) {
            box.t.x = position.x;
        }

        if (box.t.y < position.y) {
            box.t.y = position.y;
        }

        if (position.z > box.t.z) {
            box.t.z = position.z;
        }

        if (i < 3) {
            C44Matrix& view = this->m_scene->m_viewInv;
            positions[i].x = position.x - view.d0;
            positions[i].y = position.y - view.d1;
            positions[i].z = position.z - view.d2;
            texCoords[i] = vertex.texCoords[0];
        }
    }

    uint32_t low = positions[0].y < positions[1].y ? 0 : 1;

    if (positions[2].y <= positions[low].y) {
        low = 2;
    }

    uint32_t high = positions[1].y >= positions[0].y ? 1 : 0;

    if (positions[2].y >= positions[high].y) {
        high = 2;
    }

    uint32_t mid = 3 - high - low;

    if (fabsf(positions[low].y - positions[high].y) < 0.00000023841858f) {
        return 0;
    }

    float t = (positions[mid].y - positions[low].y) / (positions[high].y - positions[low].y);
    positions[3].x = (positions[high].x - positions[low].x) * t + positions[low].x;
    positions[3].y = (positions[high].y - positions[low].y) * t + positions[low].y;
    positions[3].z = (positions[high].z - positions[low].z) * t + positions[low].z;
    texCoords[3].x = (texCoords[high].x - texCoords[low].x) * t + texCoords[low].x;
    texCoords[3].y = (texCoords[high].y - texCoords[low].y) * t + texCoords[low].y;

    float scale = 1.0f / (positions[3].x - positions[mid].x);
    matrix.a0 = (texCoords[3].x - texCoords[mid].x) * scale;
    matrix.a1 = (texCoords[3].y - texCoords[mid].y) * scale;
    matrix.a2 = 0.0f;
    matrix.a3 = 0.0f;

    low = positions[1].x <= positions[0].x ? 1 : 0;

    if (positions[2].x <= positions[low].x) {
        low = 2;
    }

    high = positions[1].x >= positions[0].x ? 1 : 0;

    if (positions[2].x >= positions[high].x) {
        high = 2;
    }

    mid = 3 - high - low;

    if (fabsf(positions[low].x - positions[high].x) < 0.00000023841858f) {
        return 0;
    }

    t = (positions[mid].x - positions[low].x) / (positions[high].x - positions[low].x);
    positions[3].x = (positions[high].x - positions[low].x) * t + positions[low].x;
    positions[3].y = (positions[high].y - positions[low].y) * t + positions[low].y;
    positions[3].z = (positions[high].z - positions[low].z) * t + positions[low].z;
    texCoords[3].x = (texCoords[high].x - texCoords[low].x) * t + texCoords[low].x;
    texCoords[3].y = (texCoords[high].y - texCoords[low].y) * t + texCoords[low].y;

    scale = 1.0f / (positions[3].y - positions[mid].y);
    matrix.b0 = (texCoords[3].x - texCoords[mid].x) * scale;
    matrix.b1 = (texCoords[3].y - texCoords[mid].y) * scale;
    matrix.b2 = 0.0f;
    matrix.b3 = 0.0f;
    matrix.c0 = 0.0f;
    matrix.c1 = 0.0f;
    matrix.c2 = 0.0f;
    matrix.c3 = 0.0f;
    matrix.d0 = texCoords[0].x - matrix.a0 * positions[0].x - matrix.b0 * positions[0].y;
    matrix.d1 = texCoords[0].y - positions[0].x * matrix.a1 - positions[0].y * matrix.b1;
    matrix.d2 = 0.0f;
    matrix.d3 = 1.0f;

    return 1;
}

void CM2Model::RenderModelBatchesForProjectedTexture() {
    if (!this->EnsureInitialized()) {
        return;
    }

    CM2Shared* shared = this->m_shared;
    const ModelSkin& skin = *shared->GetSkin();

    if (skin.batches.empty() || !shared->SetBuffers()) {
        return;
    }

    const ModelDraws& draws = shared->GetDraws();
    const bool byFile = ModelFilePrograms::WasTaken(*this);

    for (const ModelBatch& batch : skin.batches) {
        // What nothing draws receives nothing: the texture would lie on a surface that is not there. One drawn as a part of another has
        // no answer of its own.
        const uint32_t drawn = draws.numbers[&batch - skin.batches.data()];

        if (!batch.layer && !(batch.flags & ModelBatch::F_NO_PROJECTED_TEXTURE_RECEIVE) && (byFile || drawn == ModelDraws::NONE || !draws.leftOut[drawn])) {
            const ModelSection& section = skin.sections[batch.section];

            CGxBatch gxBatch;
            gxBatch.m_primType = GxPrim_Triangles;
            gxBatch.m_start = section.firstIndex;
            gxBatch.m_count = section.indexCount;
            gxBatch.m_minIndex = 0;
            gxBatch.m_maxIndex = skin.vertexCount - 1;
            g_theGxDevicePtr->Draw(&gxBatch, 1);
        }
    }
}

void CM2Model::PlaceBonesEarly() {
    if (this->m_runtimeFlags & M2_FLAGS::M2_DRAW_ENABLED) {
        g_theGxDevicePtr->PlaceBonesEarly(this->m_bonePlace, this->m_boneMatrices, this->GetBoneCount());
    }
}

bool CM2Model::PlaceBones(const ModelSection& section, uint32_t& firstBone) {
    if (!g_theGxDevicePtr->PlaceBones(this->m_bonePlace, this->m_boneMatrices, this->GetBoneCount())) {
        return false;
    }

    // The program of a section that needs no bone reads the first one, whatever its vertices name.
    firstBone = this->m_bonePlace.first + (section.boneInfluences ? 0 : section.bone);
    return true;
}

void CM2Model::RenderBatchShadowMap(int32_t untextured, const ModelBatch& batch, const CModelBatchList& list, uint32_t index, const ModelSection& section, const ModelSection* prevSection) {
    // The program without bones is the one of the buildings, whose matrices already lead to the light. Those of a model lead to the
    // camera: drawn with it, a shadow would be where the camera was. A section that needs no bone is drawn by the one its vertices have.
    ModelSection named = section;
    named.boneInfluences = std::max<uint16_t>(section.boneInfluences, 1);

    // Chosen before the batch may be left out: the next one counts on it.
    if (!prevSection || named.boneInfluences != std::max<uint16_t>(prevSection->boneInfluences, 1)) {
        CShaderEffect::SetDefaultShaders(named.boneInfluences);
    }

    if (!untextured) {
        const uint16_t textureIndex = this->m_shared->GetDraws().FirstTexture(batch);

        if (textureIndex >= this->m_shared->Model().textures.size()) {
            return;
        }

        HTEXTURE texture = this->m_textures[textureIndex];

        if (!texture) {
            return;
        }

        CGxTex* gxTex = TextureGetGxTex(texture, 0, nullptr);

        if (!gxTex) {
            return;
        }

        g_theGxDevicePtr->RsSet(GxRs_Texture0, gxTex);
    }

    uint32_t total = list.m_batches[index].m_count;

    if (total > 1 && !this->m_shared->SetBuffers()) {
        return;
    }

    CGxBatch gxBatch;
    gxBatch.m_primType = GxPrim_Triangles;
    gxBatch.m_start = section.firstIndex;
    gxBatch.m_count = section.indexCount;
    gxBatch.m_minIndex = 0;
    gxBatch.m_maxIndex = static_cast<uint16_t>(this->m_shared->GetSkin()->vertexCount - 1);

    // A bone the vertices cannot name is the first of the draw, and they name the bone 0.
    DrawModelGroup(gxBatch, section.bone < MODEL_NAMED_BONES ? named : section, total, [&](uint32_t i) { return list.m_batches[index + i].m_model; });
}

void CM2Model::RenderModelBatchListShadowMap(int32_t untextured, const CModelBatchList& list) {
    const ModelSection* prevSection = nullptr;
    CM2Model* prevModel = nullptr;
    uint32_t i = 0;

    while (i < list.m_count) {
        CModelBatch* entry = &list.m_batches[i];
        CM2Model* model = entry->m_model;

        if (model != prevModel) {
            prevSection = nullptr;
            prevModel = model;

            if (entry->m_count == 1 && !model->SetBuffers()) {
                prevModel = nullptr;
                i++;
                continue;
            }
        }

        const ModelBatch& batch = model->GetDrawnBatches()[entry->m_batchIndex].batch;
        const ModelSection& section = model->GetDrawnSections()[batch.section];
        model->RenderBatchShadowMap(untextured, batch, list, i, section, prevSection);
        i += entry->m_count;
        prevSection = &section;
    }
}

void CM2Model::RenderModelBatchesShadowMap(const CModelBatchList& untextured, const CModelBatchList& textured) {
    GxRsSet(GxRs_BlendingMode, GxBlend_Opaque);
    CShaderEffect::SetAlphaRef(0.0f);
    CShaderEffect::SetDefaultShaders(0);
    CM2Model::RenderModelBatchListShadowMap(1, untextured);
    CShaderEffect::SetAlphaRef(0.50196081f);
    CShaderEffect::SetDefaultShaders(0);
    CM2Model::RenderModelBatchListShadowMap(0, textured);
}

/// The section a batch of a list draws.
static const ModelSection& GetSection(const CModelBatch& entry) {
    return entry.m_model->GetDrawnSections()[entry.m_model->GetDrawnBatches()[entry.m_batchIndex].batch.section];
}

bool SModelBatchLessThan::operator()(const CModelBatch& a, const CModelBatch& b) const {
    CM2Model* modelA = a.m_model;
    CM2Model* modelB = b.m_model;
    uint32_t batchA = a.m_batchIndex;
    uint32_t batchB = b.m_batchIndex;
    uint16_t influencesA = GetSection(a).boneInfluences;
    uint16_t influencesB = GetSection(b).boneInfluences;

    if (influencesA < influencesB) {
        return true;
    }

    if (influencesA > influencesB) {
        return false;
    }

    // A model with its own geometry shares it with no other.
    uint32_t geoA = modelA->m_optGeo ? modelA->m_number : 0;
    uint32_t geoB = modelB->m_optGeo ? modelB->m_number : 0;

    if (geoA < geoB) {
        return true;
    }

    if (geoA > geoB) {
        return false;
    }

    uint64_t sharedA = modelA->m_shared->GetSortKey();
    uint64_t sharedB = modelB->m_shared->GetSortKey();

    if (sharedA < sharedB) {
        return true;
    }

    if (sharedA > sharedB) {
        return false;
    }

    if (batchA != batchB) {
        return batchA < batchB;
    }

    return modelA->m_number < modelB->m_number;
}

/**
 * A batch with what SModelBatchLessThan reads through its model, for the sort not to follow the pointers again.
 */
struct CModelBatchList::Key {
    uint64_t m_influencesAndGeo; // The bones of a vertex, then the number of the model when it has its own geometry.
    uint64_t m_shared;
    uint64_t m_batchAndModel; // The batch, then the number of the model: no two are equal.
    CModelBatch m_batch;

    // CanCombineBatches() of the original.
    bool Matches(const Key& other) const {
        return this->m_influencesAndGeo == other.m_influencesAndGeo && this->m_shared == other.m_shared && this->m_batch.m_batchIndex == other.m_batch.m_batchIndex;
    }

    bool operator<(const Key& other) const {
        if (this->m_influencesAndGeo != other.m_influencesAndGeo) {
            return this->m_influencesAndGeo < other.m_influencesAndGeo;
        }

        if (this->m_shared != other.m_shared) {
            return this->m_shared < other.m_shared;
        }

        return this->m_batchAndModel < other.m_batchAndModel;
    }
};

void CModelBatchList::Optimize() {
    CModelBatchList* const list = this;
    CModelBatchList::Optimize({ &list, 1 });
}

void CModelBatchList::Optimize(std::span<CModelBatchList* const> lists) {
    JOBS_ASSERT_SERIAL();
    // Of each list. They only grow.
    static std::vector<std::vector<Key>> s_keys;

    if (s_keys.size() < lists.size()) {
        s_keys.resize(lists.size());
    }

    for (size_t i = 0; i < lists.size(); i++) {
        if (s_keys[i].size() < lists[i]->m_count) {
            s_keys[i].resize(lists[i]->m_count);
        }
    }

    Jobs::For(static_cast<uint32_t>(lists.size()), 1, [lists](uint32_t begin, uint32_t end) {
        for (uint32_t i = begin; i < end; i++) {
            lists[i]->Optimize(s_keys[i]);
        }
    });
}

void CModelBatchList::Optimize(std::vector<Key>& keys) {
    if (this->m_isSorted) {
        return;
    }

    this->m_isSorted = true;

    for (uint32_t i = 0; i < this->m_count; i++) {
        const CModelBatch& batch = this->m_batches[i];
        const CM2Model* model = batch.m_model;
        keys[i].m_influencesAndGeo = static_cast<uint64_t>(GetSection(batch).boneInfluences) << 32 | (model->m_optGeo ? model->m_number : 0);
        keys[i].m_shared = model->m_shared->GetSortKey();
        keys[i].m_batchAndModel = static_cast<uint64_t>(batch.m_batchIndex) << 32 | model->m_number;
        keys[i].m_batch = batch;
    }

#if defined(TOUNDRA_ASSERTIONS)
    std::sort(this->m_batches, this->m_batches + this->m_count, SModelBatchLessThan());
#endif

    std::sort(keys.begin(), keys.begin() + this->m_count);

    for (uint32_t i = 0; i < this->m_count;) {
        uint32_t j = i + 1;

        if (!keys[i].m_batch.m_model->m_optGeo) {
            while (j < this->m_count && keys[i].Matches(keys[j])) {
                j++;
            }
        }

        keys[i].m_batch.m_count = j - i;
        i = j;
    }

    for (uint32_t i = 0; i < this->m_count; i++) {
        STORM_ASSERT(this->m_batches[i].m_model == keys[i].m_batch.m_model && this->m_batches[i].m_batchIndex == keys[i].m_batch.m_batchIndex);
        this->m_batches[i] = keys[i].m_batch;
    }
}

void CM2Model::GatherModelBatchesShadowMap(CModelBatchList& untextured, CModelBatchList& textured) {
    if (!this->InitializeIfLoaded()) {
        return;
    }

    this->AnimateSM();

    const std::span<const ModelDrawnBatch> batches = this->GetDrawnBatches();
    const std::span<const ModelFileMaterial> materials = this->m_shared->Model().materials;
    // Drawn whole by the programs of the player's files, whatever those of the game have for it.
    const bool byFile = ModelFilePrograms::WasTaken(*this);

    for (uint32_t i = 0; i < batches.size(); i++) {
        const ModelBatch& batch = batches[i].batch;

        if (!this->IsBatchShown(batch) || (batch.flags & ModelBatch::F_PROJECTED_TEXTURE) || batch.layer) {
            continue;
        }

        // Paint has none either.
        if (byFile && ModelFilePrograms::IsLaid(*this->m_scene, *this->m_shared, this->GetDrawnPart(i))) {
            continue;
        }

        // What is not seen has no shadow.
        if (!byFile && this->m_shared->GetDraws().leftOut[this->GetDrawnPart(i)]) {
            continue;
        }

        // Nor has one that only a group draws, while the groups are off or the model fades: CM2Scene::MakeModelElements.
        if (!byFile && !this->m_shared->GetDraws().effects[this->GetDrawnPart(i)]
            && (!(this->m_scene->m_cache->m_flags & CM2Cache::CACHE_FLAGS::CACHE_GROUP_MODELS) || CM2Model::IsBatchTransparent(this->m_shared->Model(), batch, this->GetBatchAlpha(batch)))) {
            continue;
        }

        const ModelFileMaterial& material = materials[batch.material];

        if ((material.flags & ModelFileMaterial::F_NO_SHADOW_CAST) || (!(material.flags & ModelFileMaterial::F_BLENDED_SHADOW_CAST) && material.blend > M2BLEND_ALPHA_KEY)) {
            continue;
        }

        if (this->GetBatchAlpha(batch) >= 0.55f) {
            (material.blend ? textured : untextured).Add(this, i);
        }
    }

    for (CM2Model* child = this->m_attachList; child; child = child->m_attachNext) {
        if (!(child->m_runtimeFlags & M2_FLAGS::M2_ATTACHED_HIDDEN)) {
            child->GatherModelBatchesShadowMap(untextured, textured);
        }
    }
}
