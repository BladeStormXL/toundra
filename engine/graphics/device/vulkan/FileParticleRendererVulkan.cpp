#include "engine/graphics/device/vulkan/FileParticleRendererVulkan.h"
#include <algorithm>
#include "engine/base/Jobs.h"
#include "engine/graphics/device/GxPerf.h"
#include "engine/graphics/device/vulkan/BuildingRendererVulkan.h"
#include "engine/graphics/device/vulkan/CGxDeviceVulkan.h"
#include "engine/graphics/device/vulkan/DrawState.h"
#include "engine/graphics/device/vulkan/ModelRendererVulkan.h"
#include "engine/graphics/device/vulkan/ScreenPassRendererVulkan.h"
#include "engine/graphics/device/vulkan/WorldRendererVulkan.h"

using namespace GxVk;

void FileParticleRendererVulkan::Create() {
    this->m_particles.Create(this->m_device.m_vk, this->m_device.m_frames, this->m_device.m_bindless, this->m_device.m_pipelines, this->m_device.m_translated);
}

bool FileParticleRendererVulkan::HasPrograms() {
    return this->m_device.m_context && this->m_particles.HasPrograms();
}

FileParticleRenderer::State FileParticleRendererVulkan::Find(const FileParticleDraw& draw, bool isWindow) {
    if (!this->m_device.m_context) {
        return State::Refused;
    }

    WorldRendererVulkan& world = *this->m_device.m_world;
    return this->m_particles.Find(draw, world.CurrentFormats(), !isWindow && this->m_device.m_screenPasses->FindViewDepth().picture != 0, world.Tables());
}

uint32_t FileParticleRendererVulkan::Prepare(const FileParticleView& view) {
    JOBS_ASSERT_SERIAL();
    WorldRendererVulkan& world = *this->m_device.m_world;
    const bool canRecord = this->m_device.m_context && world.CanRecord() && !view.draws.empty() && !view.vertices.empty();
    // That of the submission is of the world, whatever was drawn since.
    const ScreenPassRendererVulkan::ViewDepth depth = view.window ? ScreenPassRendererVulkan::ViewDepth() : this->m_device.m_screenPasses->FindViewDepth();
    FileParticlePass pass;
    pass.scene = !canRecord ? nullptr : view.window ? this->m_device.m_models->MakeWindowScene(view.frame, view.lamps) : this->m_device.m_buildings->Buildings().Scene();
    pass.fogs = view.frame.frame.fogs;
    pass.groupFogs = view.frame.groupFogs;
    pass.viewDepth = depth.picture;
    pass.nearestSampler = depth.sampler;
    pass.vertices = view.vertices;
    pass.draws = view.draws;
    pass.edgeForm = view.edgeForm;
    pass.oneOverFarthest = view.window ? 0.0f : view.oneOverFarthest;
    pass.ownLights = view.window;
    this->m_begins = true;
    const uint32_t drawn = this->m_particles.Prepare(pass, world.CurrentFormats(), world.Tables());

    // The scene of the buildings is made ready in the next frames too, even when no building is drawn, or when memory was short for these.
    if (canRecord && !view.window) {
        this->m_device.m_buildings->ShareScene();
    }

    return drawn;
}

bool FileParticleRendererVulkan::CanDraw(uint32_t draw) const {
    return this->m_device.m_context && this->m_particles.CanDraw(draw, this->m_device.m_world->CurrentFormats());
}

void FileParticleRendererVulkan::Draw(uint32_t draw) {
    JOBS_ASSERT_SERIAL();

    if (!this->CanDraw(draw)) {
        return;
    }

    const VkCommandBuffer commands = this->m_device.m_frames.Commands();
    WorldPipeline states;
    states.culling = 0;
    states.depthTest = true;
    states.depthWrite = this->m_particles.WritesDepth(draw);

    if (!this->m_device.m_world->BeginStates(commands, states)) {
        return;
    }

    if (this->m_begins) {
        this->m_begins = false;
        this->m_particles.Begin(commands);
        // The next draw of anything else binds its own.
        CGxDeviceVulkan::DrawState& state = *this->m_device.m_drawState;
        CGxDeviceVulkan::DrawState::Bound& bound = state.bound;
        bound.pipeline = VK_NULL_HANDLE;
        std::ranges::fill(bound.vertexBuffers, VkBuffer(VK_NULL_HANDLE));
        bound.indexBuffer = VK_NULL_HANDLE;
        bound.world = {};
        state.pushMin = 0;
        state.pushMax = sizeof(Push);
    }

    this->m_particles.Draw(commands, draw);

#ifdef WOWDECOMP_DEBUG_FEATURES
    GxPerfAdd(GxPerf_Batches, 1);
    GxPerfAdd(GxPerf_Primitives, this->m_particles.Vertices(draw) / 3);
#endif
}
