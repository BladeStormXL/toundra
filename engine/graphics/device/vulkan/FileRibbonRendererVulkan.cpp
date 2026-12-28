#include "engine/graphics/device/vulkan/FileRibbonRendererVulkan.h"
#include <algorithm>
#include "engine/base/Jobs.h"
#include "engine/graphics/device/vulkan/BuildingRendererVulkan.h"
#include "engine/graphics/device/vulkan/CGxDeviceVulkan.h"
#include "engine/graphics/device/vulkan/DrawState.h"
#include "engine/graphics/device/vulkan/ModelRendererVulkan.h"
#include "engine/graphics/device/vulkan/ScreenPassRendererVulkan.h"
#include "engine/graphics/device/vulkan/ViewportRect.h"
#include "engine/graphics/device/vulkan/WorldRendererVulkan.h"

using namespace GxVk;

void FileRibbonRendererVulkan::Create() {
    this->m_ribbons.Create(this->m_device.m_vk, this->m_device.m_frames, this->m_device.m_bindless, this->m_device.m_pipelines, this->m_device.m_translated);
}

bool FileRibbonRendererVulkan::HasPrograms() {
    return this->m_device.m_context && this->m_ribbons.HasPrograms();
}

bool FileRibbonRendererVulkan::HasFrame() const {
    return this->m_device.m_context && this->m_device.m_world->CanRecord() && this->m_device.m_buildings->Buildings().Scene();
}

bool FileRibbonRendererVulkan::Refuses(uint32_t textures, ModernPrograms::ModelBlend blend) {
    return this->m_ribbons.Refuses(textures, blend, this->m_device.m_world->CurrentFormats());
}

uint32_t FileRibbonRendererVulkan::Prepare(const FileRibbonView& view) {
    JOBS_ASSERT_SERIAL();
    WorldRendererVulkan& world = *this->m_device.m_world;
    const bool canRecord = this->m_device.m_context && world.CanRecord() && !view.draws.empty();
    // That of the submission is of the world, whatever was drawn since.
    const ScreenPassRendererVulkan::ViewDepth depth = view.window ? ScreenPassRendererVulkan::ViewDepth() : this->m_device.m_screenPasses->FindViewDepth();
    FileRibbonPass pass;
    pass.scene = !canRecord ? nullptr : view.window ? this->m_device.m_models->MakeWindowScene(*view.window, {}) : this->m_device.m_buildings->Buildings().Scene();
    pass.viewDepth = depth.picture;
    pass.nearestSampler = depth.sampler;
    pass.viewport = this->m_device.IViewport();
    pass.coversDepth = pass.viewport.x == ViewportRect::HALF_PIXEL && pass.viewport.y == ViewportRect::HALF_PIXEL && pass.viewport.width == static_cast<float>(this->m_device.m_targets.width)
        && pass.viewport.height == static_cast<float>(this->m_device.m_targets.height);
    const uint32_t drawn = this->m_ribbons.Prepare(view, pass, world.CurrentFormats(), world.Tables());

    // The scene of the buildings is made ready in the next frames too, even when no building is drawn, or when memory was short for these.
    if (canRecord && !view.window) {
        this->m_device.m_buildings->ShareScene();
    }

    return drawn;
}

bool FileRibbonRendererVulkan::CanDraw(uint32_t draw) const {
    return this->m_device.m_context && this->m_ribbons.CanDraw(draw, this->m_device.m_world->CurrentFormats());
}

bool FileRibbonRendererVulkan::Draw(uint32_t draw) {
    JOBS_ASSERT_SERIAL();

    if (!this->CanDraw(draw)) {
        return false;
    }

    WorldPipeline states;
    // A ribbon is seen from both sides.
    states.culling = 0;
    states.depthTest = this->m_ribbons.TestsDepth(draw);
    states.depthWrite = this->m_ribbons.WritesDepth(draw);
    const VkCommandBuffer commands = this->m_device.m_frames.Commands();

    if (!this->m_device.m_world->BeginStates(commands, states)) {
        return false;
    }

    CGxDeviceVulkan::DrawState& state = *this->m_device.m_drawState;
    CGxDeviceVulkan::DrawState::Bound& bound = state.bound;
    bound.SetTopology(commands, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP);
    // The next draw of anything else sets its own viewport.
    bound.viewport = FileRibbons::Viewport(this->m_device.IViewport());
    vkCmdSetViewport(commands, 0, 1, &bound.viewport);
    state.dirty |= CGxDeviceVulkan::DrawState::DIRTY_VIEWPORT;
    // It binds the rest of its own too.
    bound.pipeline = VK_NULL_HANDLE;
    std::ranges::fill(bound.vertexBuffers, VkBuffer(VK_NULL_HANDLE));
    bound.indexBuffer = VK_NULL_HANDLE;
    bound.world = {};
    state.pushMin = 0;
    state.pushMax = sizeof(Push);
    this->m_ribbons.Draw(commands, draw);
    return true;
}
