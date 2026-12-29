#include "engine/graphics/device/vulkan/ModelRendererVulkan.h"
#include <algorithm>
#include "engine/base/Jobs.h"
#include "engine/graphics/device/GxPerf.h"
#include "engine/graphics/device/vulkan/BuildingRendererVulkan.h"
#include "engine/graphics/device/vulkan/DrawState.h"
#include "engine/graphics/device/vulkan/ScreenPassRendererVulkan.h"
#include "engine/graphics/device/vulkan/WorldRendererVulkan.h"
#include "engine/storm/storm.h"

using namespace GxVk;

void ModelRendererVulkan::Create() {
    this->m_models.Create(this->m_device.m_vk, this->m_device.m_frames, this->m_device.m_bindless, this->m_device.m_pipelines, this->m_device.m_translated);
    this->m_windows.Create(this->m_device.m_vk, this->m_device.m_frames);
}

void ModelRendererVulkan::Destroy() {
    this->m_models.Destroy();
    this->m_windows.Destroy();
}

bool ModelRendererVulkan::FindPictures(ModelViewSurface& surface) {
    WorldTables& tables = this->m_device.m_world->Tables();
    bool isThere = true;

    for (uint32_t i = 0; i < surface.textures.size(); i++) {
        const uint32_t number = surface.textures[i] & GXVK_TEXTURE_NUMBER_MASK;
        const uint32_t slot = tables.TextureSlot(number);
        surface.material.pictures[i] = number ? slot : ModernPrograms::MODEL_NO_PICTURE;
        isThere &= !number || slot;
    }

    return isThere;
}

void ModelRendererVulkan::SetQuality(const ModernPrograms::BuildingQuality& quality, const ModernPrograms::SceneWays& ways) {
    this->m_models.SetQuality(quality, ways, this->m_device.m_screenPasses->ExpectsViewDepth());
}

void ModelRendererVulkan::SetSky(const ModernPrograms::SkyView* view) {
    this->m_sky.reset();

    if (view) {
        this->m_sky = *view;
        this->m_sky->viewToClip = TurnOver(view->viewToClip);
    }

    this->m_models.SetSky(view != nullptr);
}

bool ModelRendererVulkan::HasPrograms() {
    return this->m_device.m_context && this->m_models.HasPrograms(this->m_device.m_frames.Current());
}

ModelRenderer::Kind ModelRendererVulkan::FindKind(const ModernPrograms::ModelMaterial& material, ModernPrograms::ModelVertices vertices, bool namesBones, ModelCover cover) {
    JOBS_ASSERT_SERIAL();
    const Kind kind = this->m_device.m_context ? this->m_models.FindKind(material, vertices, namesBones, cover, this->m_device.m_world->CurrentFormats()) : Kind::Never;

    // The models are drawn with the scene the buildings make ready for the picture.
    if (kind == Kind::Ready) {
        this->m_device.m_buildings->ShareScene();
    }

    return kind;
}

ModelRenderer::Kind ModelRendererVulkan::FindDecalKind(const ModernPrograms::ModelMaterial& material) {
    JOBS_ASSERT_SERIAL();
    const Kind kind = this->m_device.m_context ? this->m_models.FindDecalKind(material, this->m_device.m_world->CurrentFormats()) : Kind::Never;

    if (kind == Kind::Ready) {
        this->m_device.m_buildings->ShareScene();
    }

    return kind;
}

ModelRenderer::Kind ModelRendererVulkan::FindWindowKind(const ModernPrograms::ModelMaterial& material, ModernPrograms::ModelVertices vertices, bool namesBones, ModelCover cover, uint64_t targets) {
    JOBS_ASSERT_SERIAL();
    const TargetFormats* const found = this->m_device.m_context ? this->m_models.TargetsOf(targets) : nullptr;

    if (!found) {
        return Kind::Never;
    }

    // Asking may add to the list it is of.
    const TargetFormats formats = *found;
    return this->m_models.FindKind(material, vertices, namesBones, cover, formats, true);
}

const SceneOfPicture* ModelRendererVulkan::MakeWindowScene(const ModernPrograms::SceneFrame& frame, std::span<const ModernPrograms::Lamp> lamps) {
    BuildingRendererVulkan& buildings = *this->m_device.m_buildings;
    ModernPrograms::SceneFrame ofWindow = frame;
    ofWindow.frame.viewToClip = TurnOver(frame.frame.viewToClip);
    ofWindow.frame.previousViewToClip = ofWindow.frame.viewToClip;
    ofWindow.frame.width = this->m_device.m_targets.width;
    ofWindow.frame.height = this->m_device.m_targets.height;
    ofWindow.frame.light0 = ofWindow.frame.light1 = Bindless::BLACK_SLOT;
    buildings.GiveSamplers(ofWindow);
    return buildings.Buildings().GiveFlatPictures(ofWindow) ? this->m_windows.Make(ofWindow, this->m_models.Ways(), lamps, this->m_models.HasFogs()) : nullptr;
}

void ModelRendererVulkan::AskFaded(const ModernPrograms::ModelMaterial& material, ModernPrograms::ModelVertices vertices, bool namesBones) {
    JOBS_ASSERT_SERIAL();

    if (this->m_device.m_context) {
        this->m_models.AskFaded(material, vertices, namesBones, this->m_device.m_world->CurrentFormats());
    }
}

ModelRenderer::Kind ModelRendererVulkan::FindWorldKind(const ModernPrograms::ModelMaterial& material, ModernPrograms::ModelVertices vertices, bool namesBones) {
    JOBS_ASSERT_SERIAL();

    if (!this->m_device.m_context) {
        return Kind::Never;
    }

    // A world without a model these programs draw never has targets of its own, and its models are asked for all the same.
    const TargetFormats targets = this->m_hasWorldTargets ? this->m_worldTargets : this->m_device.m_world->CurrentFormats();
    return this->m_models.FindKind(material, vertices, namesBones, ModelCover::Whole, targets);
}

ModelRenderer::Kind ModelRendererVulkan::FindDepthKind(const ModernPrograms::ModelMaterial& material, ModernPrograms::ModelVertices vertices, bool namesBones) {
    JOBS_ASSERT_SERIAL();
    return this->m_device.m_context ? this->m_models.FindDepthKind(material, vertices, namesBones) : Kind::Never;
}

bool ModelRendererVulkan::HasWorldTargets() const {
    return this->m_device.m_context && this->m_hasWorldTargets && this->m_worldTargets == this->m_device.m_world->CurrentFormats();
}

uint64_t ModelRendererVulkan::TargetsNumber() {
    return this->m_device.m_context ? this->m_models.NumberOf(this->m_device.m_world->CurrentFormats()) : 0;
}

uint32_t ModelRendererVulkan::Prepare(const ModelView& view) {
    JOBS_ASSERT_SERIAL();
    WorldRendererVulkan& world = *this->m_device.m_world;
    this->m_items.clear();
    this->m_materials.clear();
    this->m_states.clear();
    this->m_hasPictures.clear();
    this->m_counts = {};
    this->m_targets = {};
    this->m_begins = true;
    const uint32_t count = static_cast<uint32_t>(view.parts.size());

    if (!world.CanRecord()) {
        this->m_counts.notReady = count;
        return 0;
    }

    for (ModelViewSurface& surface : view.surfaces) {
        this->m_hasPictures.push_back(this->FindPictures(surface));
        this->m_materials.push_back(surface.material);
    }

    for (const ModelPart& part : view.parts) {
        ModelItem& item = this->m_items.emplace_back();
        const ModernPrograms::ModelMaterial& material = this->m_materials[part.surface];
        const CGxDeviceVulkan::BufferPlace vertices = part.vertexBuffer ? this->m_device.IBufPlace(part.vertexBuffer) : CGxDeviceVulkan::BufferPlace();
        const CGxDeviceVulkan::BufferPlace indices = part.indices ? this->m_device.IBufPlace(part.indices) : CGxDeviceVulkan::BufferPlace();
        item.decal = part.decal;
        item.run = part.run;
        item.material = part.surface;
        item.state = part.state;
        item.vertices = part.vertices;
        item.namesBones = part.namesBones;
        item.hasPictures = this->m_hasPictures[part.surface];
        item.vertexBuffer = vertices.buffer;
        item.vertexOffset = vertices.offset;
        item.indices = indices.buffer;
        item.firstIndex = static_cast<uint32_t>(indices.offset / sizeof(uint16_t)) + part.firstIndex;
        item.indexCount = part.indexCount;
        item.cover = part.cover;
        item.shown = part.shown;
        item.bearsLamp = part.bearsLamp;
        WorldPipeline& states = this->m_states.emplace_back();
        states.culling = part.culling;
        states.depthTest = part.depthTest;
        states.depthFunc = part.equalDepth ? GxCmp_Equal : GxCmp_LEqual;
        states.depthWrite = part.writesDepth && !this->m_sky && !part.decal && material.writesDepth && material.blend <= ModernPrograms::ModelBlend::CutOut;
    }

    ModelPass pass;
    pass.window = view.window;
    pass.scene = view.window ? (count ? this->MakeWindowScene(view.frame, view.lamps) : nullptr) : this->m_device.m_buildings->Buildings().Scene();
    pass.sky = this->m_sky ? &*this->m_sky : nullptr;
    pass.fogs = view.frame.frame.fogs;
    pass.groupFogs = view.frame.groupFogs;
    pass.materials = this->m_materials;
    pass.states = view.states;
    pass.places = view.places;
    pass.bones = view.bones;
    pass.runs = view.runs;
    this->m_targets = world.CurrentFormats();

    if (view.window) {
        // Nothing of the passes of the world, whatever was drawn before.
    } else if (view.prepass) {
        pass.prepass = true;
        pass.colours = this->m_hasWorldTargets ? &this->m_worldTargets : nullptr;
        // Nothing of the prepass fades, and its colours are judged with what was announced.
        pass.softEdges = this->m_device.m_screenPasses->ExpectsViewDepth();
    } else if (view.beside) {
        pass.beside = view.beside;
        // Nothing of it reads the depth: this is for the programs to stay those of the view of the screen.
        pass.softEdges = this->m_device.m_screenPasses->ExpectsViewDepth();
    } else {
        ScreenPassRendererVulkan& screen = *this->m_device.m_screenPasses;
        const ScreenPassRendererVulkan::ViewDepth fade = screen.FindViewDepth();
        const ScreenPassRendererVulkan::ViewDepth depth = view.decals ? screen.FindSceneDepth() : fade;
        // The same for the decals, which read no edge by it: another value would have the programs of every kind looked for again.
        pass.softEdges = fade.picture != 0;
        pass.viewDepth = depth.picture;
        pass.nearestSampler = depth.sampler;
        // Another view than that of the passes does not read their light image either.
        const GxVk::ScreenPasses& passes = screen.Passes();
        pass.normals = view.decals && depth.picture ? passes.NormalsSlot() : 0;
        pass.bearerLight = pass.scene && pass.scene->frame.frame.light0 == passes.LightSlot() ? passes.BearerLightSlot() : 0;
        // The sky is drawn into the picture of a mirror too, and that one before the view of the screen.
        if (!this->m_sky) {
            this->m_worldTargets = this->m_targets;
            this->m_hasWorldTargets = true;
        }
    }

    this->m_submission = this->m_device.m_frames.Current();
    this->m_counts.drawn = this->m_models.Prepare(pass, this->m_targets, this->m_items);
    const ModelsLeftOut& left = this->m_models.LeftOut();
    this->m_counts.loading = left.loading;
    this->m_counts.refused = left.refused + left.otherShader;
    this->m_counts.notReady = left.noPictures + left.noRoom;
    this->m_counts.bytes = this->m_models.InUse().written;
    return this->m_counts.drawn;
}

bool ModelRendererVulkan::IsCurrent() const {
    return this->m_device.m_context && this->m_submission == this->m_device.m_frames.Current() && this->m_targets == this->m_device.m_world->CurrentFormats();
}

void ModelRendererVulkan::Draw(uint32_t part) {
    JOBS_ASSERT_SERIAL();
    STORM_ASSERT(this->CanDraw(part));

    if (!this->CanDraw(part)) {
        return;
    }

    const VkCommandBuffer commands = this->m_device.m_frames.Commands();

    if (!this->m_device.m_world->BeginStates(commands, this->m_states[part])) {
        return;
    }

    CGxDeviceVulkan::DrawState& state = *this->m_device.m_drawState;

    if (this->m_begins) {
        this->m_begins = false;
        this->m_models.Begin(commands);
        // The next draw of anything else binds its own.
        CGxDeviceVulkan::DrawState::Bound& bound = state.bound;
        bound.pipeline = VK_NULL_HANDLE;
        std::ranges::fill(bound.vertexBuffers, VkBuffer(VK_NULL_HANDLE));
        bound.indexBuffer = VK_NULL_HANDLE;
        bound.world = {};
        // A part that fades sets it: no value is known for the next draw.
        bound.blendFactor = -1.0f;
        state.dirty |= CGxDeviceVulkan::DrawState::DIRTY_BLEND_FACTOR;
        state.pushMin = 0;
        state.pushMax = sizeof(Push);
    }

    this->m_models.Draw(commands, part);

#ifdef TOUNDRA_DEBUG_FEATURES
    GxPerfAdd(GxPerf_Batches, 1);
    GxPerfAdd(GxPerf_Primitives, this->m_items[part].indexCount / 3);
#endif
}
