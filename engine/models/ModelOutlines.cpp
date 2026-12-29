#include "engine/models/ModelOutlines.h"
#include <algorithm>
#include <vector>
#include "engine/base/Jobs.h"
#include "engine/graphics/device/CGxDevice.h"
#include "engine/graphics/textures/Texture.h"
#include "engine/models/M2Model.h"
#include "engine/models/M2Scene.h"
#include "engine/models/ModelDraws.h"
#include "engine/models/ModelFilePrograms.h"
#include "engine/models/ModelGeometry.h"

namespace {

/// Less of a part than this has no line, as it has no shadow.
constexpr float LEAST_ALPHA = 0.55f;

/// Used again from one frame to the next.
std::vector<OutlineThing> s_things;
std::vector<OutlinePart> s_parts;
std::vector<OutlineBones> s_bones;

/// The bones of a model for a section, once for all sections that name the same.
uint32_t BonesOf(const CM2Model& model, const ModelSection& section, uint32_t firstOfModel) {
    // A bone its vertices cannot name is the first one they are given, and they name the first.
    const uint32_t skipped = !section.boneInfluences && section.bone >= MODEL_NAMED_BONES ? section.bone : 0;
    const C44Matrix* const matrices = model.m_boneMatrices + skipped;
    const auto known = std::find_if(s_bones.begin() + firstOfModel, s_bones.end(), [matrices](const OutlineBones& bones) { return bones.matrices == matrices; });

    if (known == s_bones.end()) {
        // The vertices name no more than these.
        s_bones.push_back({ matrices, std::min(model.GetBoneCount() - skipped, MODEL_NAMED_BONES) });
        return static_cast<uint32_t>(s_bones.size() - 1);
    }

    return static_cast<uint32_t>(known - s_bones.begin());
}

void GatherParts(CM2Model& model) {
    ModelGeometryStore* const geometry = model.m_shared->GetGeometry();

    // Without its buffers it is not drawn either.
    if (!geometry || !(model.m_optGeo ? model.SetBuffers() : geometry->FillBuffers())) {
        return;
    }

    const uint32_t firstBones = static_cast<uint32_t>(s_bones.size());
    const std::span<const ModelDrawnBatch> batches = model.GetDrawnBatches();
    const ModelDraws& draws = model.m_shared->GetDraws();
    const bool byFile = ModelFilePrograms::WasTaken(model);

    for (uint32_t i = 0; i < batches.size(); i++) {
        const ModelBatch& batch = batches[i].batch;
        const uint32_t part = model.GetDrawnPart(i);

        // A batch with a layer lies on the one that has the same triangles, and paint on what is under it.
        if (!model.IsBatchShown(batch) || batch.layer || (batch.flags & ModelBatch::F_PROJECTED_TEXTURE) || (byFile ? ModelFilePrograms::IsLaid(*model.m_scene, *model.m_shared, part) : draws.leftOut[part])) {
            continue;
        }

        const ModelFileMaterial& material = model.m_shared->Model().materials[batch.material];

        // Light and smoke have no edge.
        if (material.blend > M2BLEND_ALPHA_KEY || model.GetBatchAlpha(batch) < LEAST_ALPHA) {
            continue;
        }

        const ModelSection& section = model.GetDrawnSections()[batch.section];
        OutlinePart drawn;

        if (material.blend == M2BLEND_ALPHA_KEY) {
            const uint16_t place = draws.FirstTexture(batch);
            const HTEXTURE texture = place < model.m_shared->Model().textures.size() ? model.m_textures[place] : nullptr;
            drawn.cutOut = texture ? TextureGetGxTex(texture, 0, nullptr) : nullptr;

            // On its way: whole it would be another shape.
            if (!drawn.cutOut) {
                continue;
            }
        }

        drawn.vertexBuffer = geometry->VertexBuffer();
        drawn.indices = model.m_optGeo ? model.m_optGeo->m_indexBuf : geometry->IndexBuffer();
        drawn.firstIndex = section.firstIndex;
        drawn.indexCount = section.indexCount;
        drawn.blendsBones = section.boneInfluences > 1;
        drawn.bones = BonesOf(model, section, firstBones);
        s_parts.push_back(drawn);
    }
}

void Gather(CM2Model& model) {
    // Its bones are those of this frame only when it is among the models to draw.
    if ((model.m_runtimeFlags & M2_FLAGS::M2_INITIALIZED) && model.m_shownStamp == model.m_scene->m_frameStamp && !(model.m_runtimeFlags & M2_FLAGS::M2_CULLED)) {
        GatherParts(model);
    }

    if (!(model.m_runtimeFlags & M2_FLAGS::M2_INITIALIZED)) {
        return;
    }

    for (CM2Model* child = model.m_attachList; child; child = child->m_attachNext) {
        if (!child->IsOnOtherUnit() && !model.IsAttachmentHidden(child)) {
            Gather(*child);
        }
    }
}

} // namespace

bool ModelOutlines::Draw(std::span<const Line> lines, bool sortsByDepth) {
    JOBS_ASSERT_SERIAL();
    OutlineRenderer* const renderer = lines.empty() ? nullptr : g_theGxDevicePtr->Outlines();

    if (!renderer) {
        return false;
    }

    s_things.clear();
    s_parts.clear();
    s_bones.clear();

    for (const Line& line : lines) {
        if (!line.model || line.strength <= 0.0f || s_things.size() == MAX_OUTLINES) {
            continue;
        }

        const uint32_t first = static_cast<uint32_t>(s_parts.size());
        Gather(*line.model);

        if (s_parts.size() > first) {
            s_things.push_back({ line.colour, line.strength, line.way, first, static_cast<uint32_t>(s_parts.size() - first) });
        }
    }

    if (s_things.empty()) {
        return false;
    }

    OutlineView view;
    std::copy_n(&g_theGxDevicePtr->m_projNative.a0, view.viewToClip.m.size(), view.viewToClip.m.begin());
    view.sortsByDepth = sortsByDepth;
    view.things = s_things;
    view.parts = s_parts;
    view.bones = s_bones;
    return renderer->Draw(view);
}
