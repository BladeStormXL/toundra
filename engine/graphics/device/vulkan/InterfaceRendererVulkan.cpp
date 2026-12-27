#include "engine/graphics/device/vulkan/InterfaceRendererVulkan.h"
#include <algorithm>
#include "engine/base/Jobs.h"
#include "engine/graphics/device/GxPerf.h"
#include "engine/graphics/device/vulkan/DrawState.h"
#include "engine/graphics/device/vulkan/WorldRendererVulkan.h"

using namespace GxVk;

namespace {

namespace Modern = ModernPrograms;

bool IsPast(float first, float last) {
    return first < 0.0f || last > 1.0f;
}

} // namespace

void InterfaceRendererVulkan::Create() {
    this->m_pass.Create(this->m_device.m_vk, this->m_device.m_frames, this->m_device.m_bindless, this->m_device.m_pipelines, this->m_device.m_translated);
}

void InterfaceRendererVulkan::Update() {
    if (this->m_device.m_context) {
        this->m_pass.PrepareAll(this->m_device.m_world->BackBufferFormats());
    }
}

bool InterfaceRendererVulkan::HasPrograms() {
    JOBS_ASSERT_SERIAL();
    return this->m_device.m_context && this->m_pass.HasPrograms();
}

InterfaceImage InterfaceRendererVulkan::FindImage(CGxTex* texture, const std::array<bool, 2>* isWrapped) {
    const uint32_t word = texture ? this->m_device.ITexStageWord(texture) : 0;
    const uint32_t slot = word & ((1u << GXVK_STAGE_SAMPLER_SHIFT) - 1);

    if (!slot || (word & GXVK_STAGE_COMPARE)) {
        return {};
    }

    const Image& image = static_cast<const CGxDeviceVulkan::Texture*>(texture->m_apiSpecificData)->image;
    InterfaceImage found = { slot, word >> GXVK_STAGE_SAMPLER_SHIFT, { image.width, image.height } };
    found.shareAcross = static_cast<float>(image.width) / static_cast<float>(std::max(texture->m_width, 1u));
    found.shareDown = static_cast<float>(image.height) / static_cast<float>(std::max(texture->m_height, 1u));

    if (isWrapped) {
        const CGxTexFlags& flags = texture->m_flags;
        const EGxTexFilter filter = flags.m_filter < GxTexFilters_Last ? static_cast<EGxTexFilter>(flags.m_filter) : GxTex_Linear;
        // Past the sides of a file that is not made to repeat its last pixels go on, as in the plain draws.
        found.sampler = this->m_device.ISampler(filter, (*isWrapped)[0] && flags.m_wrapU, (*isWrapped)[1] && flags.m_wrapV, flags.m_maxAnisotropy, false);
    }

    return found;
}

InterfaceRendererVulkan::Ready InterfaceRendererVulkan::Find(const InterfaceDraw& draw) {
    WorldRendererVulkan& world = *this->m_device.m_world;

    if (draw.look.masks > Modern::MAX_INTERFACE_MASKS || draw.vertices.empty() || draw.indices.empty() || Modern::IsPlainInterfaceLook(draw.look) || !this->HasPrograms() || !world.CanRecord()) {
        return {};
    }

    Ready ready;
    const VkPipeline pipeline = this->m_pass.FindPipeline(draw.look.masks, draw.blend, world.CurrentFormats());
    ready.images[0] = this->FindImage(draw.picture, nullptr);
    bool isThere = ready.images[0].slot != 0;

    for (uint32_t i = 0; i < draw.look.masks; i++) {
        const Modern::InterfaceSides& rectangle = draw.look.mask[i].rectangle;
        const std::array<bool, 2> isWrapped = { IsPast(rectangle.left, rectangle.right), IsPast(rectangle.top, rectangle.bottom) };
        ready.images[1 + i] = this->FindImage(draw.masks[i], &isWrapped);
        isThere &= ready.images[1 + i].slot != 0;
    }

    ready.pipeline = isThere ? pipeline : VK_NULL_HANDLE;
    return ready;
}

bool InterfaceRendererVulkan::CanDraw(const InterfaceDraw& draw) {
    JOBS_ASSERT_SERIAL();
    return this->Find(draw).pipeline != VK_NULL_HANDLE;
}

bool InterfaceRendererVulkan::Draw(const InterfaceDraw& draw) {
    JOBS_ASSERT_SERIAL();
    CGxDeviceVulkan& device = this->m_device;
    const Ready ready = this->Find(draw);

    if (!ready.pipeline) {
        return false;
    }

    // As GxXformViewProjNativeTranspose, which the plain draws of the interface are given.
    const CGxMatrixStack& views = device.m_xforms[GxXform_View];
    const C44Matrix toClip = views.m_mtx[views.m_level] * device.m_projNative;
    const VkViewport viewport = device.IViewport();
    Modern::InterfaceView view;
    std::copy_n(&toClip.a0, view.toClip.m.size(), view.toClip.m.begin());
    view.left = viewport.x;
    view.top = viewport.y;
    view.width = viewport.width;
    view.height = viewport.height;

    const VkCommandBuffer commands = device.m_frames.Commands();
    WorldPipeline states;
    states.culling = 0;
    states.depthTest = false;
    states.depthWrite = false;

    if (!device.m_world->BeginStates(commands, states) || !this->m_pass.Draw(commands, ready.pipeline, draw, view, ready.images)) {
        return false;
    }

    // The next draw of anything else binds its own.
    CGxDeviceVulkan::DrawState& state = *device.m_drawState;
    state.bound.pipeline = VK_NULL_HANDLE;
    state.bound.vertexBuffers[0] = VK_NULL_HANDLE;
    state.bound.indexBuffer = VK_NULL_HANDLE;
    state.bound.world = {};
    state.pushMin = 0;
    state.pushMax = sizeof(Push);

#ifdef WOWDECOMP_DEBUG_FEATURES
    GxPerfAdd(GxPerf_Batches, 1);
    GxPerfAdd(GxPerf_Primitives, static_cast<uint32_t>(draw.indices.size() / 3));
#endif
    return true;
}
