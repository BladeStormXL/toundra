#include "engine/graphics/device/vulkan/SunRaysRendererVulkan.h"
#include "engine/base/Jobs.h"
#include "engine/graphics/device/GxPerf.h"
#include "engine/graphics/device/vulkan/CGxDeviceVulkan.h"
#include "engine/graphics/device/vulkan/PlayerPrograms.h"
#include "engine/graphics/device/vulkan/ScreenPassRendererVulkan.h"
#include "engine/graphics/device/vulkan/ViewportRect.h"
#include "engine/graphics/device/vulkan/WorldRendererVulkan.h"
#include "engine/graphics/device/world-programs/Records.h"

using namespace GxVk;

void SunRaysRendererVulkan::Create() {
    this->m_pass.Create(this->m_device.m_vk, this->m_device.m_frames, this->m_device.m_bindless, this->m_device.m_pipelines, this->m_device.m_translated);
}

void SunRaysRendererVulkan::Destroy() {
    this->m_pass.Destroy();
    // The slots go with the device.
    this->m_depthSlot = 0;
}

void SunRaysRendererVulkan::Update() {
    this->m_pass.Update(std::chrono::steady_clock::now());
}

void SunRaysRendererVulkan::ForgetDepth() {
    if (this->m_depthSlot) {
        this->m_device.m_bindless.RemoveImage(this->m_depthSlot);
        this->m_depthSlot = 0;
    }
}

bool SunRaysRendererVulkan::CanDraw() const {
    const CGxDeviceVulkan::Targets& targets = this->m_device.m_targets;

    // Neither a small scene drawn into a texture nor the picture in the water.
    if (!this->m_device.m_context || !targets.backBuffer || targets.color.image != &this->m_device.m_back->color || !this->m_device.m_world->CanRecord()) {
        return false;
    }

    // The programs take the pictures for as wide and as high as the view.
    const ViewportRect rect(this->m_device.m_viewport, targets.width, targets.height, targets.backBuffer);
    return rect.x == 0.0f && rect.y == 0.0f && rect.width == static_cast<float>(targets.width) && rect.height == static_cast<float>(targets.height);
}

bool SunRaysRendererVulkan::ReadsDepthBuffer() const {
    return this->m_device.m_isDepthRead && this->m_device.m_targets.depth.image == &this->m_device.IWorldBuffer().depth;
}

SunRaysDepth SunRaysRendererVulkan::FindDepth() {
    if (!this->ReadsDepthBuffer()) {
        const ScreenPassRendererVulkan::ViewDepth depth = this->m_device.m_screenPasses->FindSceneDepth();
        return { depth.picture, depth.sampler };
    }

    if (!this->m_depthSlot) {
        this->m_depthSlot = this->m_device.m_bindless.AddImage(this->m_device.m_back->depth.view);
    }

    return { this->m_depthSlot, this->m_device.ISampler(GxTex_Nearest, false, false, 1, false), &this->m_device.m_back->depth };
}

SunRaysRenderer::Found SunRaysRendererVulkan::Find(const ModernPrograms::SunRaySettings& settings, float skyDepth) {
    Found found;

    if (!this->CanDraw()) {
        return found;
    }

    if (this->ReadsDepthBuffer()) {
        found.values.skyDepth = skyDepth;
    } else if (this->m_device.m_screenPasses->FindSceneDepth().picture) {
        found.values.loweredWhenHidden = true;
    } else {
        return found;
    }

    switch (this->m_pass.Find(settings, this->m_device.m_world->CurrentFormats())) {
        case SunRaysPass::State::Ready:
            found.state = State::Ready;
            break;

        case SunRaysPass::State::Loading:
            found.state = State::Loading;
            break;

        default:
            break;
    }

    return found;
}

bool SunRaysRendererVulkan::Draw(const SunRaysView& view) {
    JOBS_ASSERT_SERIAL();
    CGxDeviceVulkan& device = this->m_device;

    if (!view.texture || !this->CanDraw()) {
        return false;
    }

    WorldRendererVulkan& world = *device.m_world;
    const uint32_t word = device.ITexStageWord(view.texture);
    SunRaysPicture picture;
    picture.targets = world.CurrentFormats();
    picture.width = device.m_targets.width;
    picture.height = device.m_targets.height;
    picture.depth = this->FindDepth();
    picture.clampSampler = world.GroundSampler(false);
    picture.texture = word & ((1u << GXVK_STAGE_SAMPLER_SHIFT) - 1);
    picture.textureSampler = (word & ~GXVK_STAGE_COMPARE) >> GXVK_STAGE_SAMPLER_SHIFT;

    if (!this->m_pass.Prepare(view, picture)) {
        return false;
    }

    device.IPassEnd();
    const VkCommandBuffer commands = device.m_frames.Commands();
    this->m_pass.DrawSteps(commands);
    device.IStateInvalidate();
    WorldPipeline states;
    states.culling = 0;
    states.depthTest = false;
    states.depthWrite = false;

    if (!world.BeginStates(commands, states)) {
        return false;
    }

    this->m_pass.DrawGlare(commands, device.IViewport());
    device.IStateInvalidate();

#ifdef TOUNDRA_DEBUG_FEATURES
    const int32_t steps = static_cast<int32_t>(view.choice.stepCount);
    GxPerfAdd(GxPerf_Batches, steps + 1);
    GxPerfAdd(GxPerf_Primitives, steps + static_cast<int32_t>(view.corners.size() / 3));
#endif
    return true;
}
