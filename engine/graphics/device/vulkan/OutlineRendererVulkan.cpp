#include "engine/graphics/device/vulkan/OutlineRendererVulkan.h"
#include "engine/base/Jobs.h"
#include "engine/graphics/device/GxPerf.h"
#include "engine/graphics/device/vulkan/CGxDeviceVulkan.h"
#include "engine/graphics/device/vulkan/ScreenPassRendererVulkan.h"
#include "engine/graphics/device/vulkan/ViewportRect.h"
#include "engine/graphics/device/vulkan/WorldRendererVulkan.h"
#include "engine/graphics/device/world-programs/Records.h"

using namespace GxVk;

void OutlineRendererVulkan::Create() {
    this->m_pass.Create(this->m_device.m_vk, this->m_device.m_frames, this->m_device.m_bindless, this->m_device.m_pipelines, this->m_device.m_translated);
}

void OutlineRendererVulkan::Destroy() {
    this->m_pass.Destroy();
}

void OutlineRendererVulkan::Update() {
    this->m_pass.Update(std::chrono::steady_clock::now());
}

bool OutlineRendererVulkan::Draw(const OutlineView& view) {
    JOBS_ASSERT_SERIAL();
    CGxDeviceVulkan& device = this->m_device;

    if (view.things.empty() || !device.m_context || !device.m_targets.backBuffer || device.m_targets.color.image != &device.m_window.color || !device.m_world->CanRecord()) {
        return false;
    }

    // The depth of the world is that of its own picture, where it has one.
    Image& depth = device.m_scaled.depth.handle ? device.m_scaled.depth : device.m_window.depth;
    this->m_items.clear();

    for (const OutlinePart& part : view.parts) {
        const CGxDeviceVulkan::BufferPlace vertices = part.vertexBuffer ? device.IBufPlace(part.vertexBuffer) : CGxDeviceVulkan::BufferPlace();
        const CGxDeviceVulkan::BufferPlace indices = part.indices ? device.IBufPlace(part.indices) : CGxDeviceVulkan::BufferPlace();
        const uint32_t word = part.cutOut ? device.ITexStageWord(part.cutOut) : 0;
        OutlineItem& item = this->m_items.emplace_back();
        item.vertexBuffer = vertices.buffer;
        item.vertexOffset = vertices.offset;
        item.indices = indices.buffer;
        item.firstIndex = static_cast<uint32_t>(indices.offset / sizeof(uint16_t)) + part.firstIndex;
        item.indexCount = part.indexCount;
        item.bones = part.bones;
        item.blendsBones = part.blendsBones;
        item.cutOut = word & ((1u << GXVK_STAGE_SAMPLER_SHIFT) - 1);
        item.cutOutSampler = (word & ~GXVK_STAGE_COMPARE) >> GXVK_STAGE_SAMPLER_SHIFT;
    }

    const ViewportRect rect(device.m_viewport, depth.width, depth.height, true);
    OutlinePicture picture;
    picture.depth = &depth;
    picture.viewport = rect.ForDraws(device.m_viewport.z.l, device.m_viewport.z.h);
    picture.scissor = rect.Clip(depth.width, depth.height);
    picture.distance = device.m_screenPasses->FindSceneDepth().picture;
    picture.targets = device.m_world->CurrentFormats();
    picture.width = device.m_targets.width;
    picture.height = device.m_targets.height;
    const uint32_t layers = this->m_pass.Prepare(view, this->m_items, picture);

    if (!layers) {
        return false;
    }

    const VkCommandBuffer commands = device.m_frames.Commands();
    WorldPipeline states;
    states.culling = 0;
    states.depthTest = false;
    states.depthWrite = false;

    for (uint32_t layer = 0; layer < layers; layer++) {
        device.IPassEnd();
        this->m_pass.DrawSteps(commands, layer);
        device.IStateInvalidate();

        if (!device.m_world->BeginStates(commands, states)) {
            return false;
        }

        this->m_pass.DrawLines(commands, layer);
        device.IStateInvalidate();
    }

#ifdef TOUNDRA_DEBUG_FEATURES
    GxPerfAdd(GxPerf_Batches, static_cast<int32_t>(this->m_items.size() + 3 * layers));
#endif
    return true;
}
