#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>
#include "engine/graphics/device/vulkan/CGxDeviceVulkan.h"
#include "engine/graphics/device/vulkan/BendingRendererVulkan.h"
#include "engine/graphics/device/vulkan/EdgeSmoothingRendererVulkan.h"
#include "engine/graphics/device/vulkan/OutlineRendererVulkan.h"
#include "engine/graphics/device/vulkan/SceneFormat.h"
#include "engine/graphics/device/vulkan/ScreenPasses.h"
#include "engine/graphics/device/vulkan/ScreenPassRendererVulkan.h"
#include "engine/graphics/device/vulkan/SunRaysRendererVulkan.h"
#include "engine/graphics/device/vulkan/ViewportRect.h"
#include "engine/graphics/device/vulkan/WorldScale.h"
#include "engine/graphics/device/gpu-resources/CGxTex.h"

// Rendering opens at the first draw and stays open until the target changes or something has to be recorded outside of
// it. A texture is back in its read layout when it stops being a target, not at the end of each pass, so a pass that is
// only interrupted costs no change of layout.

/// What is made at the size of the picture of the world, beside it, takes for a pixel at the most: 34 for the passes over it and the smoothing of
/// its edges, with all of them on, and 22 for the copies the water, the glow and what bends the picture read, and for the rays of the sun.
static constexpr uint64_t PASS_BYTES_FOR_PIXEL = 56;

struct CGxDeviceVulkan::TargetState {
    /// The depth of the colour textures drawn without a depth texture: as large as the largest of them.
    GxVk::Image targetDepth;
    std::chrono::steady_clock::time_point targetDepthUsed;
    /// DeviceSaveDepthSurface.
    Target savedDepth;
    /// GxBufferBit: cleared when the next pass opens, over the whole target.
    uint32_t clearMask = 0;
    VkClearColorValue clearColor = {};
    GxVk::Buffer readback;
};

VkFormat CGxDeviceVulkan::IWantedSceneFormat() const {
    return GxVk::ChooseSceneFormat(CGxDevice::s_wantsFineScene, this->m_takesFineScene, this->m_vk.Samples(std::max(this->m_format.multisampleCount, 1u)));
}

EGxTexFormat CGxDeviceVulkan::SceneTexFormat() {
    return this->SceneFormat() == GxVk::SCENE_FORMAT_FINE ? GxTex_Abgr2101010 : GxTex_Argb8888;
}

bool CGxDeviceVulkan::IMakePictures(BackBuffer& buffer, VkExtent2D size, VkSampleCountFlagBits samples, bool isOfWorld, const char* name) {
    GxVk::ImageDesc desc;
    desc.width = size.width;
    desc.height = size.height;
    desc.samples = samples;
    desc.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;

    if (samples == VK_SAMPLE_COUNT_1_BIT) {
        desc.usage |= VK_IMAGE_USAGE_SAMPLED_BIT;
    }

    GxVk::ImageDesc color = desc;
    color.format = this->IWantedSceneFormat();
    color.usage |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;

    // The smoothing may have asked while the picture had another format.
    if (isOfWorld && this->m_isColorWritable && samples == VK_SAMPLE_COUNT_1_BIT && GxVk::IsWrittenWithoutFormat(this->m_vk.m_physicalDevice, color.format)) {
        color.usage |= GxVk::SmoothingPass::PICTURE_USAGE;
    }

    color.linearResolve = samples != VK_SAMPLE_COUNT_1_BIT;
    color.name = name;
    buffer.color = this->m_vk.CreateImage(color);

    GxVk::ImageDesc depth = desc;
    depth.format = this->m_vk.m_depthFormat;
    depth.usage |= VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;

    // No card has to let a program read a format with a stencil.
    if (!(this->m_vk.ImageFeatures(depth.format, "SceneDepth") & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT)) {
        depth.usage &= ~static_cast<VkImageUsageFlags>(VK_IMAGE_USAGE_SAMPLED_BIT);
    }

    if (isOfWorld) {
        this->m_isDepthRead = (depth.usage & VK_IMAGE_USAGE_SAMPLED_BIT) != 0;
    }

    depth.name = "Back buffer depth";
    buffer.depth = this->m_vk.CreateImage(depth);

    if (samples != VK_SAMPLE_COUNT_1_BIT) {
        color.samples = VK_SAMPLE_COUNT_1_BIT;
        color.usage |= VK_IMAGE_USAGE_SAMPLED_BIT;
        color.name = "Resolved back buffer";
        buffer.resolved = this->m_vk.CreateImage(color);
    }

    buffer.isResolved = false;

    if (!buffer.color.handle || !buffer.depth.handle || (samples != VK_SAMPLE_COUNT_1_BIT && !buffer.resolved.handle)) {
        return false;
    }

    IImageClear(this->m_frames.Uploads(), buffer.color);
    IImageClear(this->m_frames.Uploads(), buffer.depth);
    return true;
}

void CGxDeviceVulkan::IRetirePictures(BackBuffer& buffer) {
    for (GxVk::Image* image : { &buffer.color, &buffer.depth, &buffer.resolved }) {
        if (image->handle) {
            this->m_frames.Retire(*image);
        }
    }
}

uint64_t CGxDeviceVulkan::IPassBytes() const {
    if (this->m_createStage < CreateStage_World) {
        return 0;
    }

    return this->m_screenPasses->Use().bytes + this->m_smoothing->Use().bytes + this->m_sunRays->Bytes() + this->m_outlines->Bytes() + this->m_bending->Bytes();
}

float CGxDeviceVulkan::IScaleThatFits(VkExtent2D window, VkSampleCountFlagBits samples) {
    const float wanted = this->IWantedScale();

    if (wanted <= 1.0f) {
        return wanted;
    }

    // Colours, depth and the copy the samples are resolved to.
    const auto ownBytes = [](VkSampleCountFlagBits count) { return count * 8ull + (count != VK_SAMPLE_COUNT_1_BIT ? 4 : 0); };
    const GxVk::Image& made = this->m_scaled.color;
    const uint64_t passBytes = this->IPassBytes();
    // What there is at the size of the world is given back for what is made.
    uint64_t held = passBytes;
    GxVk::WorldRoom room;
    room.bytesForMore = ownBytes(samples) + PASS_BYTES_FOR_PIXEL;

    if (made.handle) {
        room.madePixels = static_cast<uint64_t>(made.width) * made.height;
        // With the samples the next ones have.
        room.madeBytes = room.madePixels * ownBytes(samples) + passBytes;
        held += room.madePixels * ownBytes(made.samples);
    }

    const GxVk::VideoMemoryUse use = this->m_vk.VideoMemoryInUse();
    // Above nine tenths of the budget the memory counts as short.
    const uint64_t most = use.budget / 10 * 9 + held;
    room.bytes = most - std::min(most, use.used);
    return GxVk::LargestScaleThatFits(window, wanted, room);
}

void CGxDeviceVulkan::IGiveBackPictures(BackBuffer& buffer, uint32_t offCard) {
    this->IRetirePictures(buffer);
    this->m_frames.Finish();
    GxVk::Context::ForgetTargetsOffCard(offCard);
}

void CGxDeviceVulkan::IMakeScaledPictures(VkExtent2D window, VkSampleCountFlagBits samples, float scale) {
    const uint32_t mostSide = this->m_vk.m_properties.limits.maxImageDimension2D;
    const auto isWindow = [window](VkExtent2D size) { return size.width == window.width && size.height == window.height; };

    while (!isWindow(GxVk::WorldExtent(window, scale, mostSide))) {
        const VkExtent2D size = GxVk::WorldExtent(window, scale, mostSide);
        const uint32_t offCard = GxVk::Context::TargetsOffCard();
        const float next = GxVk::NextSmallerScale(scale);

        // In the memory of the system it would be far slower. Under 1 the least one is still better there than none.
        if (this->IMakePictures(this->m_scaled, size, samples, true, "Picture of the world") && (offCard == GxVk::Context::TargetsOffCard() || (scale < 1.0f && next == 1.0f))) {
            break;
        }

        // The next ones need their memory.
        this->IGiveBackPictures(this->m_scaled, offCard);
        scale = next;
    }

    const GxVk::Image& made = this->m_scaled.color;
    this->m_worldScale = scale;

    if (scale != this->m_askedScale) {
        CGxDevice::Log("Vulkan: no room for the world at %.3f times the size of the window: it is drawn at %.3f, %ux%u", this->m_askedScale, scale, made.handle ? made.width : window.width, made.handle ? made.height : window.height);
    } else if (made.handle) {
        CGxDevice::Log("Vulkan: the world is drawn at %.3f times the size of the window, %ux%u", scale, made.width, made.height);
    }
}

bool CGxDeviceVulkan::ICreateBackBuffer(const CGxFormat& format, float scale) {
    const VkExtent2D size = { static_cast<uint32_t>(std::max<int32_t>(format.size.x, 1)), static_cast<uint32_t>(std::max<int32_t>(format.size.y, 1)) };
    const VkSampleCountFlagBits samples = this->m_vk.Samples(std::max(format.multisampleCount, 1u));
    this->IDestroyBackBuffer();
    this->m_targetState = new TargetState;
    this->m_isColorWritable = this->m_smoothing->WantsWritablePicture();
    this->m_askedScale = this->IWantedScale();
    this->m_worldScale = 1.0f;
    this->m_isWorldTooLarge = false;
    this->m_backBufferFrames = 0;

    if (CGxDevice::s_wantsFineScene && this->m_takesFineScene && this->IWantedSceneFormat() != GxVk::SCENE_FORMAT_FINE && !this->m_hasToldSamples) {
        this->m_hasToldSamples = true;
        CGxDevice::Log("Vulkan: with several samples a pixel the world is drawn with 8 bits a colour, not 10");
    }

    const VkExtent2D world = GxVk::WorldExtent(size, this->m_askedScale, this->m_vk.m_properties.limits.maxImageDimension2D);
    bool isMade = false;
    // Of several samples it is no copy of a scaled one.
    this->m_isWindowForWorld = samples == VK_SAMPLE_COUNT_1_BIT && ((world.width == size.width && world.height == size.height) || CGxDevice::s_targetFrames);

    if (world.width != size.width || world.height != size.height) {
        const uint32_t offCard = GxVk::Context::TargetsOffCard();
        // No card scales a picture into one of several samples.
        isMade = this->IMakePictures(this->m_window, size, VK_SAMPLE_COUNT_1_BIT, this->m_isWindowForWorld, "Back buffer");

        if (isMade) {
            this->IMakeScaledPictures(size, samples, scale);
        }

        if (!this->m_scaled.color.handle) {
            this->IGiveBackPictures(this->m_window, offCard);
            isMade = false;
        }
    }

    if (!isMade && !this->IMakePictures(this->m_window, size, samples, true, "Back buffer")) {
        this->IDestroyBackBuffer();
        return false;
    }

    this->ITargetsUpdate();
    this->m_viewportDirty = 1;
    this->m_scissorRectDirty = 1;
    return true;
}

bool CGxDeviceVulkan::IStepScale() {
    const VkExtent2D window = { this->m_window.color.width, this->m_window.color.height };
    const float scale = this->IWantedScale();

    if (!CGxDevice::s_targetFrames || !this->m_isWindowForWorld || this->m_isColorWritable != this->m_smoothing->WantsWritablePicture() || this->SceneFormat() != this->IWantedSceneFormat()
        || this->IScaleThatFits(window, VK_SAMPLE_COUNT_1_BIT) != scale) {
        return false;
    }

    this->IPassEnd();
    this->ITargetsSet({});
    this->m_resample.Forget();
    this->m_sunRays->ForgetDepth();
    this->IRetirePictures(this->m_scaled);
    this->m_back = &this->m_window;
    this->m_askedScale = scale;
    this->m_backBufferFrames = 0;
    this->IMakeScaledPictures(window, VK_SAMPLE_COUNT_1_BIT, scale);
    this->ITargetsUpdate();
    this->m_viewportDirty = 1;
    this->m_scissorRectDirty = 1;
    return true;
}

void CGxDeviceVulkan::IDestroyBackBuffer() {
    if (!this->m_targetState) {
        return;
    }

    // What was cleared and not drawn yet goes with the images.
    this->m_targetState->clearMask = 0;
    this->ITargetsSet({});
    this->m_lastCopy.Forget();
    this->m_resample.Forget();
    this->m_colours.Forget();
    this->m_sunRays->ForgetDepth();
    this->IRetirePictures(this->m_window);
    this->IRetirePictures(this->m_scaled);
    this->m_back = &this->m_window;

    if (this->m_targetState->targetDepth.handle) {
        this->m_frames.Retire(this->m_targetState->targetDepth);
    }

    if (this->m_targetState->readback.handle) {
        this->m_frames.Retire(this->m_targetState->readback);
    }

    delete this->m_targetState;
    this->m_targetState = nullptr;
}

void CGxDeviceVulkan::ISetBack(BackBuffer& buffer) {
    this->IPassEnd();
    this->m_back = &buffer;
    this->m_pictureRect = { 0.0f, 0.0f, static_cast<float>(buffer.color.height), static_cast<float>(buffer.color.width) };

    if (&buffer == &this->m_window) {
        this->m_pictureRect = this->m_defWindowRect;
    }

    this->m_curWindowRect = this->m_pictureRect;
    this->ITargetsUpdate();
    this->m_viewportDirty = 1;
    this->m_scissorRectDirty = 1;
}

bool CGxDeviceVulkan::WorldPictureBegin() {
    this->m_hasDrawnWorld = true;

    // A window that is about to get its first size, or a world inside a texture.
    if (!this->m_context || !this->m_scaled.color.handle || this->m_back != &this->m_window || !this->m_targets.backBuffer) {
        return false;
    }

    this->ISetBack(this->m_scaled);
    // Most views clear it again, with a colour of their own.
    this->m_targetState->clearMask = GxBufferBit_Color | GxBufferBit_Depth;
    this->m_targetState->clearColor = { { 0.0f, 0.0f, 0.0f, 1.0f } };
    return this->m_scaled.depth.samples == VK_SAMPLE_COUNT_1_BIT && this->m_scalesDepth;
}

void CGxDeviceVulkan::WorldPictureEnd(bool keepsDepth) {
    if (this->m_back != &this->m_scaled) {
        return;
    }

    GxVk::Image& world = this->IBackBufferSource();
    this->ISetBack(this->m_window);
    const VkCommandBuffer commands = this->m_frames.Commands();
    GxVk::Image& window = this->m_window.color;
    // The same ways, in the same order.
    const auto wanted = static_cast<ModernPrograms::ResampleWay>(std::clamp(CGxDevice::s_resampleQuality, 0, static_cast<int32_t>(ModernPrograms::ResampleWay::Cubic)));
    const ModernPrograms::ResampleChoice choice = ModernPrograms::ChooseResample(wanted, { .picture = { world.width, world.height } }, { window.width, window.height });

    if (this->m_resample.Prepare(choice, world, window)) {
        this->m_resample.Draw(commands, world, window);
        // Its states are none of those of the draws.
        this->IStateInvalidate();
    } else {
        GxVk::CopyScaled(commands, world, window, choice.way);
    }

    if (keepsDepth && this->m_scaled.depth.samples == VK_SAMPLE_COUNT_1_BIT && this->m_scalesDepth) {
        GxVk::CopyScaledDepth(commands, this->m_scaled.depth, this->m_window.depth);
    } else {
        this->m_targetState->clearMask = GxBufferBit_Depth;
    }
}

CGxDeviceVulkan::Texture* CGxDeviceVulkan::ITargetTexture(GxVk::Image* image) {
    if (!image || image == &this->m_window.color || image == &this->m_window.depth || image == &this->m_scaled.color || image == &this->m_scaled.depth || (this->m_targetState && image == &this->m_targetState->targetDepth)) {
        return nullptr;
    }

    static_assert(offsetof(Texture, image) == 0);
    return reinterpret_cast<Texture*>(image);
}

bool CGxDeviceVulkan::ITargetIsCurrent(const GxVk::Image& image) const {
    return &image == this->m_targets.color.image || &image == this->m_targets.depth.image;
}

void CGxDeviceVulkan::ITargetsSet(const Targets& targets) {
    const Targets old = this->m_targets;

    if (old.color.image == targets.color.image && old.color.layer == targets.color.layer && old.depth.image == targets.depth.image && old.depth.layer == targets.depth.layer && old.width == targets.width && old.height == targets.height && old.backBuffer == targets.backBuffer && old.samples == targets.samples) {
        return;
    }

    this->IPassEnd();
    this->m_targets = targets;

    for (GxVk::Image* image : { old.color.image, old.depth.image }) {
        Texture* texture = this->ITargetTexture(image);

        // Still in its read layout when nothing was drawn into it.
        if (texture && !this->ITargetIsCurrent(*image) && image->layout != VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) {
            this->ITexFinish(this->m_frames.Commands(), *texture);
            texture->lastUse = this->m_frames.Current();
        }
    }

    // A stage reads neither a texture that became a target nor, until now, one that no longer is.
    for (GxVk::Image* image : { old.color.image, old.depth.image, targets.color.image, targets.depth.image }) {
        if (Texture* texture = this->ITargetTexture(image)) {
            this->ITexRebind(texture->owner);
        }
    }
}

bool CGxDeviceVulkan::ITargetDepthReserve(uint32_t width, uint32_t height) {
    GxVk::Image& depth = this->m_targetState->targetDepth;
    this->m_targetState->targetDepthUsed = std::chrono::steady_clock::now();

    if (depth.handle && depth.width >= width && depth.height >= height) {
        return true;
    }

    GxVk::ImageDesc desc;
    desc.format = this->m_vk.m_depthFormat;
    desc.width = std::max(width, depth.width);
    desc.height = std::max(height, depth.height);
    desc.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    desc.name = "Target depth";

    if (depth.handle) {
        this->IPassEnd();
        this->m_frames.Retire(depth);
    }

    depth = this->m_vk.CreateImage(desc);

    if (!depth.handle) {
        return false;
    }

    IImageClear(this->m_frames.Uploads(), depth);
    return true;
}

void CGxDeviceVulkan::ITargetDepthUpdate() {
    constexpr std::chrono::seconds KEEP_UNUSED(10);

    if (!this->m_targetState || !this->m_targetState->targetDepth.handle) {
        return;
    }

    GxVk::Image& depth = this->m_targetState->targetDepth;
    const bool isNamed = this->ITargetIsCurrent(depth) || this->m_targetState->savedDepth.image == &depth;

    if (!isNamed && std::chrono::steady_clock::now() - this->m_targetState->targetDepthUsed >= KEEP_UNUSED) {
        this->m_frames.Retire(depth);
    }
}

void CGxDeviceVulkan::ITargetsUpdate() {
    if (!this->m_targetState) {
        return;
    }

    const CGxDevice::TextureTarget& colorTarget = this->m_textureTarget[GxBuffers_Color];
    const CGxDevice::TextureTarget& depthTarget = this->m_textureTarget[GxBuffers_Depth];
    Texture* color = colorTarget.m_texture ? static_cast<Texture*>(colorTarget.m_texture->m_apiSpecificData) : nullptr;
    Texture* depth = depthTarget.m_texture ? static_cast<Texture*>(depthTarget.m_texture->m_apiSpecificData) : nullptr;

    // A texture that cannot be a target leaves the default one, as a surface that could not be made did.
    if (color && (!color->image.targetViews[0] || (color->image.aspect & VK_IMAGE_ASPECT_DEPTH_BIT))) {
        color = nullptr;
    }

    if (depth && (!depth->image.targetViews[0] || !(depth->image.aspect & VK_IMAGE_ASPECT_DEPTH_BIT))) {
        depth = nullptr;
    }

    Targets targets;
    targets.backBuffer = !color && !depth;
    targets.color.image = color ? &color->image : &this->m_back->color;
    targets.color.layer = color && colorTarget.m_plane < color->image.layers ? colorTarget.m_plane : 0;
    targets.width = targets.color.image->width;
    targets.height = targets.color.image->height;
    targets.samples = targets.color.image->samples;

    if (depth) {
        targets.depth.image = &depth->image;
        targets.depth.layer = depthTarget.m_plane < depth->image.layers ? depthTarget.m_plane : 0;
    } else if (!color) {
        targets.depth.image = &this->m_back->depth;
    } else if (this->ITargetDepthReserve(targets.width, targets.height)) {
        targets.depth.image = &this->m_targetState->targetDepth;
    }

    // Both attachments of a pass have the same samples, and its area fits in both.
    if (targets.depth.image && targets.depth.image->samples != targets.samples) {
        targets.depth = {};
    }

    if (targets.depth.image) {
        targets.width = std::min(targets.width, targets.depth.image->width);
        targets.height = std::min(targets.height, targets.depth.image->height);
    }

    this->ITargetsSet(targets);
}

void CGxDeviceVulkan::ITargetForget(CGxTex* texId) {
    Texture* texture = static_cast<Texture*>(texId->m_apiSpecificData);
    bool target = false;

    if (this->m_targetState && this->m_targetState->savedDepth.image == &texture->image) {
        this->m_targetState->savedDepth = {};
    }

    for (uint32_t buffer = 0; buffer < GxBuffers_Last; buffer++) {
        if (this->m_textureTarget[buffer].m_texture == texId) {
            CGxDevice::DeviceSetRenderTarget(static_cast<EGxBuffer>(buffer), nullptr, 0);
            target = true;
        }
    }

    if (target || this->ITargetIsCurrent(texture->image)) {
        this->ITargetsUpdate();
        this->m_viewportDirty = 1;
        this->m_scissorRectDirty = 1;
    }
}

void CGxDeviceVulkan::DeviceSetRenderTarget(EGxBuffer buffer, CGxTex* gxTex, uint32_t plane) {
    if (!this->m_context) {
        return;
    }

    CGxDevice::TextureTarget& target = this->m_textureTarget[buffer];

    if (target.m_texture == gxTex && target.m_plane == plane) {
        return;
    }

    CGxDevice::DeviceSetRenderTarget(buffer, gxTex, plane);

    if (gxTex) {
        this->ITexReady(gxTex);
    }

    this->ITargetsUpdate();

    this->m_viewportDirty = 1;
    this->m_scissorRectDirty = 1;
}

bool CGxDeviceVulkan::DeviceDrawsInto(const CGxTex* color) const {
    const Texture* const texture = color ? static_cast<const Texture*>(color->m_apiSpecificData) : nullptr;
    return texture && this->m_targets.color.image == &texture->image && this->m_targets.depth.image;
}

void CGxDeviceVulkan::DeviceSaveDepthSurface() {
    if (this->m_context && this->m_targetState) {
        this->m_targetState->savedDepth = this->m_targets.depth;
    }
}

void CGxDeviceVulkan::DeviceRestoreDepthSurface() {
    if (!this->m_context || !this->m_targetState) {
        return;
    }

    Targets targets = this->m_targets;
    targets.depth = this->m_targetState->savedDepth;

    if (targets.depth.image && (targets.depth.image->samples != targets.samples || targets.depth.image->width < targets.width || targets.depth.image->height < targets.height)) {
        targets.depth = {};
    }

    this->ITargetsSet(targets);
}

/**
 * Despite its name, it makes a depth texture the depth target until the next change of target.
 */
void CGxDeviceVulkan::DeviceResolveDepthBuffer(CGxTex* texture) {
    if (!this->m_context || !this->m_targetState || !texture) {
        return;
    }

    Texture* depth = this->ITexReady(texture);

    if (!depth || !(depth->image.aspect & VK_IMAGE_ASPECT_DEPTH_BIT) || depth->image.samples != this->m_targets.samples || depth->image.width < this->m_targets.width || depth->image.height < this->m_targets.height) {
        return;
    }

    Targets targets = this->m_targets;
    targets.depth = { &depth->image, 0 };
    this->ITargetsSet(targets);
}

void CGxDeviceVulkan::IPassBegin() {
    if (this->m_inPass || !this->m_targetState || !this->m_targets.color.image) {
        return;
    }

    if (this->m_prepass.passes) {
        GxVk::ScreenPasses& passes = *this->m_prepass.passes;
        GxVk::Image* const own = passes.OwnDepth();
        GxVk::Image* const tested = own ? own : this->m_targets.depth.image;
        const VkCommandBuffer commands = this->m_frames.Commands();
        const bool first = !this->m_prepass.begun;

        const uint32_t pictures = passes.IsDepthAlone() ? 0 : 2;

        if (pictures) {
            passes.PrepassBecomesTarget(commands, !first);
        }

        VkRenderingAttachmentInfo colors[2] = {};

        for (uint32_t i = 0; i < pictures; i++) {
            colors[i].sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
            colors[i].imageView = (i ? passes.Normals() : passes.LinearDepth()).targetViews[0];
            colors[i].imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            colors[i].loadOp = first ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
            colors[i].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            colors[i].clearValue.color = GxVk::ScreenPasses::PrepassClear(i);
        }

        GxVk::Transition(commands, *tested, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT, VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
        VkRenderingAttachmentInfo tests = { VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO };
        tests.imageView = tested->targetViews[own ? 0 : this->m_targets.depth.layer];
        tests.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        // The depth of the targets holds what was drawn before the prepass.
        tests.loadOp = own && first ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
        tests.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        tests.clearValue.depthStencil = { 1.0f, 0 };
        VkRenderingInfo rendering = { VK_STRUCTURE_TYPE_RENDERING_INFO };
        rendering.renderArea.extent = { this->m_targets.width, this->m_targets.height };
        rendering.layerCount = 1;
        rendering.colorAttachmentCount = pictures;
        rendering.pColorAttachments = colors;
        rendering.pDepthAttachment = &tests;
        vkCmdBeginRendering(commands, &rendering);
        this->m_prepass.begun = true;
        this->m_inPass = true;

        if (!own) {
            if (Texture* texture = this->ITargetTexture(tested)) {
                texture->lastUse = this->m_frames.Current();
            }
        }

        this->IQueryPassBegin();
        return;
    }

    TargetState& state = *this->m_targetState;
    GxVk::Image& color = *this->m_targets.color.image;
    GxVk::Image* depth = this->m_targets.depth.image;
    VkCommandBuffer commands = this->m_frames.Commands();

    GxVk::Transition(commands, color, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);

    VkRenderingAttachmentInfo colorInfos[2] = {};
    VkRenderingAttachmentInfo& colorInfo = colorInfos[0];
    colorInfo.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    colorInfo.imageView = color.targetViews[this->m_targets.color.layer];
    colorInfo.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    colorInfo.loadOp = state.clearMask & GxBufferBit_Color ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
    colorInfo.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    colorInfo.clearValue.color = state.clearColor;

    if (this->m_depthBeside) {
        colorInfos[1].sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        colorInfos[1].imageView = this->m_depthBeside->LinearDepth().targetViews[0];
        colorInfos[1].imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        colorInfos[1].loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        colorInfos[1].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    }

    VkRenderingAttachmentInfo depthInfo = { VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO };

    if (depth) {
        GxVk::Transition(commands, *depth, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT, VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
        depthInfo.imageView = depth->targetViews[this->m_targets.depth.layer];
        depthInfo.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        depthInfo.loadOp = state.clearMask & GxBufferBit_Depth ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
        depthInfo.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        depthInfo.clearValue.depthStencil = { 1.0f, 0 };
    }

    VkRenderingInfo info = { VK_STRUCTURE_TYPE_RENDERING_INFO };
    info.renderArea.extent = { this->m_targets.width, this->m_targets.height };
    info.layerCount = 1;
    info.colorAttachmentCount = this->m_depthBeside ? 2 : 1;
    info.pColorAttachments = colorInfos;
    info.pDepthAttachment = depth ? &depthInfo : nullptr;
    vkCmdBeginRendering(commands, &info);

    state.clearMask = 0;
    this->m_inPass = true;

    if (&color == &this->m_back->color) {
        this->m_back->isResolved = false;
    }

    if (Texture* texture = this->ITargetTexture(&color)) {
        texture->lastUse = this->m_frames.Current();
    }

    if (Texture* texture = this->ITargetTexture(depth)) {
        texture->lastUse = this->m_frames.Current();
    }

    this->IQueryPassBegin();
}

void CGxDeviceVulkan::IPrepassOpen(GxVk::ScreenPasses& passes) {
    this->IPassEnd();
    this->m_prepass = { &passes };
}

void CGxDeviceVulkan::IPrepassClose() {
    if (!this->m_prepass.passes) {
        return;
    }

    // Without a draw the pictures still have to hold what stands for nothing.
    if (!this->m_prepass.begun) {
        this->IPassBegin();
    }

    if (this->m_inPass) {
        this->IQueryPassEnd();
        vkCmdEndRendering(this->m_frames.Commands());
        this->m_inPass = false;
    }

    if (!this->m_prepass.passes->IsDepthAlone()) {
        this->m_prepass.passes->PrepassBecomesRead(this->m_frames.Commands());
    }

    this->m_prepass = {};
}

void CGxDeviceVulkan::IDepthBesideOpen(GxVk::ScreenPasses& passes) {
    this->IPassEnd();
    passes.DepthBecomesTarget(this->m_frames.Commands());
    this->m_depthBeside = &passes;
}

void CGxDeviceVulkan::IDepthBesideClose() {
    if (!this->m_depthBeside) {
        return;
    }

    this->IPassEnd();
    this->m_depthBeside->DepthBecomesRead(this->m_frames.Commands());
    this->m_depthBeside = nullptr;
}

GxVk::TargetFormats CGxDeviceVulkan::IPrepassFormats(const GxVk::ScreenPasses& passes) const {
    GxVk::TargetFormats formats = passes.PrepassFormats();

    if (!passes.HasOwnDepth() && this->m_targets.depth.image) {
        formats.depth = this->m_targets.depth.image->format;
    }

    return formats;
}

void CGxDeviceVulkan::IPassEnd() {
    // A clear nothing was drawn over still has to happen.
    if (!this->m_inPass && this->m_targetState && this->m_targetState->clearMask) {
        this->IPassBegin();
    }

    if (!this->m_inPass) {
        return;
    }

    this->IQueryPassEnd();
    vkCmdEndRendering(this->m_frames.Commands());
    this->m_inPass = false;
}

void CGxDeviceVulkan::SceneClear(uint32_t mask, CImVector color) {
    if (!this->m_context || !this->m_targetState || !this->m_targets.color.image) {
        return;
    }

    if (!this->m_targets.depth.image) {
        mask &= ~GxBufferBit_Depth;
    }

    mask &= GxBufferBit_Color | GxBufferBit_Depth;
    const Targets& targets = this->m_targets;
    VkRect2D rect = ViewportRect(this->m_viewport, targets.width, targets.height, targets.backBuffer).Clip(targets.width, targets.height);

    if (!mask || !rect.extent.width || !rect.extent.height) {
        return;
    }

    VkClearColorValue value = { { color.r / 255.0f, color.g / 255.0f, color.b / 255.0f, color.a / 255.0f } };

    if (!this->m_inPass && rect.extent.width == targets.width && rect.extent.height == targets.height) {
        this->m_targetState->clearMask |= mask;

        if (mask & GxBufferBit_Color) {
            this->m_targetState->clearColor = value;
        }

        return;
    }

    this->IPassBegin();

    if (!this->m_inPass) {
        return;
    }

    VkClearAttachment attachments[2] = {};
    uint32_t count = 0;

    if (mask & GxBufferBit_Color) {
        attachments[count].aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        attachments[count].clearValue.color = value;
        count++;
    }

    if (mask & GxBufferBit_Depth) {
        attachments[count].aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
        attachments[count].clearValue.depthStencil = { 1.0f, 0 };
        count++;
    }

    VkClearRect clear = { rect, 0, 1 };
    vkCmdClearAttachments(this->m_frames.Commands(), count, attachments, 1, &clear);
}

/**
 * Averages the samples of an image into another as light: half of white over black gives 188, not 128. NVIDIA's Direct3D 9
 * driver did it, and an edge looks smoother so. Only the views carry the sRGB format, which the copy of a resolve does not
 * take, hence a pass that draws nothing.
 */
static void ResolveLight(VkCommandBuffer commands, GxVk::Image& source, GxVk::Image& dest) {
    constexpr VkPipelineStageFlags2 STAGE = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
    GxVk::Transition(commands, source, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, STAGE, VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
    GxVk::Transition(commands, dest, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, STAGE, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);

    VkRenderingAttachmentInfo color = { VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO };
    color.imageView = source.srgbView;
    color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    color.resolveMode = VK_RESOLVE_MODE_AVERAGE_BIT;
    color.resolveImageView = dest.srgbView;
    color.resolveImageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    color.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;

    VkRenderingInfo info = { VK_STRUCTURE_TYPE_RENDERING_INFO };
    info.renderArea.extent = { source.width, source.height };
    info.layerCount = 1;
    info.colorAttachmentCount = 1;
    info.pColorAttachments = &color;
    vkCmdBeginRendering(commands, &info);
    vkCmdEndRendering(commands);
}

GxVk::Image& CGxDeviceVulkan::IBackBufferSource() {
    this->IPassEnd();
    BackBuffer& back = *this->m_back;

    if (back.color.samples == VK_SAMPLE_COUNT_1_BIT) {
        if (back.color.handle) {
            GxVk::Transition(this->m_frames.Commands(), back.color, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
        }

        return back.color;
    }

    if (!back.isResolved && back.color.srgbView && back.resolved.srgbView) {
        ResolveLight(this->m_frames.Commands(), back.color, back.resolved);
        back.isResolved = true;
    }

    if (!back.isResolved) {
        VkCommandBuffer commands = this->m_frames.Commands();
        GxVk::Transition(commands, back.color, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_2_RESOLVE_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
        GxVk::Transition(commands, back.resolved, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_RESOLVE_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);

        VkImageResolve region = {};
        region.srcSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
        region.dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
        region.extent = { back.color.width, back.color.height, 1 };
        vkCmdResolveImage(commands, back.color.handle, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, back.resolved.handle, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
        back.isResolved = true;
    }

    GxVk::Transition(this->m_frames.Commands(), back.resolved, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
    return back.resolved;
}

GxVk::Image* CGxDeviceVulkan::IDrawColours() {
    const ColourCorrection correction = CorrectionOf(CGxDevice::s_pictureColours);
    const ColourHelp help = HelpOf(CGxDevice::s_pictureColours);

    if (!this->m_targetState || (!correction.ChangesPicture() && !help.ChangesPicture())) {
        this->m_colours.Forget();
        return nullptr;
    }

    GxVk::Image* const coloured = this->m_colours.Draw(this->IBackBufferSource(), correction, help);
    // Its states are none of those of the draws.
    this->IStateInvalidate();
    return coloured;
}

/**
 * A rectangle of the game in an image: the whole of it when there is none.
 */
static VkRect2D CopyRect(const CiRect* rect, uint32_t width, uint32_t height) {
    if (!rect) {
        return { { 0, 0 }, { width, height } };
    }

    int32_t left = std::clamp(rect->minX, 0, static_cast<int32_t>(width));
    int32_t top = std::clamp(rect->minY, 0, static_cast<int32_t>(height));
    int32_t right = std::clamp(rect->maxX, left, static_cast<int32_t>(width));
    int32_t bottom = std::clamp(rect->maxY, top, static_cast<int32_t>(height));
    return { { left, top }, { static_cast<uint32_t>(right - left), static_cast<uint32_t>(bottom - top) } };
}

/**
 * Copies a rectangle of a single sampled image into a level of a texture, scaled when the sizes differ. The pass is
 * closed.
 */
int32_t CGxDeviceVulkan::ICopyToTexture(GxVk::Image& source, const VkRect2D& sourceRect, Texture& dest, const VkRect2D& destRect, uint32_t level, uint32_t layer, uint32_t sourceLayer) {
    if (!source.handle || !sourceRect.extent.width || !sourceRect.extent.height || !destRect.extent.width || !destRect.extent.height) {
        return 0;
    }

    VkCommandBuffer commands = this->m_frames.Commands();
    GxVk::Transition(commands, source, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
    GxVk::Transition(commands, dest.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);

    bool scaled = sourceRect.extent.width != destRect.extent.width || sourceRect.extent.height != destRect.extent.height;
    VkImageSubresourceLayers sourceLayers = { VK_IMAGE_ASPECT_COLOR_BIT, 0, sourceLayer, 1 };
    VkImageSubresourceLayers destLayers = { VK_IMAGE_ASPECT_COLOR_BIT, level, layer, 1 };

    if (!scaled && source.format == dest.image.format) {
        VkImageCopy copy = {};
        copy.srcSubresource = sourceLayers;
        copy.srcOffset = { sourceRect.offset.x, sourceRect.offset.y, 0 };
        copy.dstSubresource = destLayers;
        copy.dstOffset = { destRect.offset.x, destRect.offset.y, 0 };
        copy.extent = { sourceRect.extent.width, sourceRect.extent.height, 1 };
        vkCmdCopyImage(commands, source.handle, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dest.image.handle, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
    } else {
        VkImageBlit blit = {};
        blit.srcSubresource = sourceLayers;
        blit.srcOffsets[0] = { sourceRect.offset.x, sourceRect.offset.y, 0 };
        blit.srcOffsets[1] = { sourceRect.offset.x + static_cast<int32_t>(sourceRect.extent.width), sourceRect.offset.y + static_cast<int32_t>(sourceRect.extent.height), 1 };
        blit.dstSubresource = destLayers;
        blit.dstOffsets[0] = { destRect.offset.x, destRect.offset.y, 0 };
        blit.dstOffsets[1] = { destRect.offset.x + static_cast<int32_t>(destRect.extent.width), destRect.offset.y + static_cast<int32_t>(destRect.extent.height), 1 };
        vkCmdBlitImage(commands, source.handle, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dest.image.handle, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, scaled ? VK_FILTER_LINEAR : VK_FILTER_NEAREST);
    }

    dest.lastUse = this->m_frames.Current();
    this->ITexFinish(commands, dest);
    return 1;
}

int32_t CGxDeviceVulkan::TexCopy(CGxTex* dest, const C2iVector& destPos, const C2iVector& sourcePos, const C2iVector& size, uint32_t level, uint32_t plane) {
    CiRect sourceRect(sourcePos.y, sourcePos.x, sourcePos.y + size.y, sourcePos.x + size.x);
    CiRect destRect(destPos.y, destPos.x, destPos.y + size.y, destPos.x + size.x);
    return this->TexStretch(dest, &destRect, &sourceRect, level, plane);
}

int32_t CGxDeviceVulkan::TexStretch(CGxTex* dest, const CiRect* destRect, const CiRect* sourceRect, uint32_t level, uint32_t face) {
    if (!this->m_context || !this->m_targetState) {
        return 0;
    }

    Texture* texture = this->ITexReady(dest);

    if (!texture || level >= texture->image.mips || (texture->image.aspect & VK_IMAGE_ASPECT_DEPTH_BIT)) {
        return 0;
    }

    uint32_t layer = dest->m_target == GxTex_CubeMap ? face : 0;

    if (layer >= texture->image.layers) {
        return 0;
    }

    // The source is always the back buffer, whatever the current target is.
    GxVk::Image& source = this->IBackBufferSource();
    VkRect2D from = CopyRect(sourceRect, source.width, source.height);
    VkRect2D to = CopyRect(destRect, std::max(texture->image.width >> level, 1u), std::max(texture->image.height >> level, 1u));

    if (sourceRect && destRect && sourceRect->maxX - sourceRect->minX == destRect->maxX - destRect->minX && sourceRect->maxY - sourceRect->minY == destRect->maxY - destRect->minY) {
        // The same size: cut both alike rather than scale what one of the images cut.
        int32_t left = std::max(from.offset.x - sourceRect->minX, to.offset.x - destRect->minX);
        int32_t top = std::max(from.offset.y - sourceRect->minY, to.offset.y - destRect->minY);
        int32_t right = std::min(from.offset.x + static_cast<int32_t>(from.extent.width) - sourceRect->minX, to.offset.x + static_cast<int32_t>(to.extent.width) - destRect->minX);
        int32_t bottom = std::min(from.offset.y + static_cast<int32_t>(from.extent.height) - sourceRect->minY, to.offset.y + static_cast<int32_t>(to.extent.height) - destRect->minY);

        if (left >= right || top >= bottom) {
            return 0;
        }

        VkExtent2D extent = { static_cast<uint32_t>(right - left), static_cast<uint32_t>(bottom - top) };
        from = { { sourceRect->minX + left, sourceRect->minY + top }, extent };
        to = { { destRect->minX + left, destRect->minY + top }, extent };
    }

    return this->ICopyToTexture(source, from, *texture, to, level, layer, 0);
}

void CGxDeviceVulkan::DeviceCopyTex(CGxTex* source, uint32_t sourcePlane, CGxTex* dest, uint32_t destPlane) {
    if (!this->m_context || !this->m_targetState || !source || !dest || source == dest) {
        return;
    }

    Texture* from = this->ITexReady(source);
    Texture* to = this->ITexReady(dest);
    uint32_t fromLayer = source->m_target == GxTex_CubeMap ? sourcePlane : 0;
    uint32_t toLayer = dest->m_target == GxTex_CubeMap ? destPlane : 0;

    if (!from || !to || fromLayer >= from->image.layers || toLayer >= to->image.layers || ((from->image.aspect | to->image.aspect) & VK_IMAGE_ASPECT_DEPTH_BIT)) {
        return;
    }

    this->IPassEnd();

    if (this->ICopyToTexture(from->image, CopyRect(nullptr, from->image.width, from->image.height), *to, CopyRect(nullptr, to->image.width, to->image.height), 0, toLayer, fromLayer)) {
        from->lastUse = this->m_frames.Current();
        GxVk::Transition(this->m_frames.Commands(), from->image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    }
}

void CGxDeviceVulkan::DeviceCopyDepth(CGxTex* source, CGxTex* dest, const DepthCopy* copies, uint32_t count) {
    static const uint32_t MAX_COPIES = 128;

    if (!this->m_context || !this->m_targetState || !count || count > MAX_COPIES) {
        return;
    }

    Texture* from = this->ITexReady(source);
    Texture* to = this->ITexReady(dest);

    if (!from || !to || !(from->image.aspect & to->image.aspect & VK_IMAGE_ASPECT_DEPTH_BIT) || from->image.format != to->image.format || this->ITargetIsCurrent(from->image) || this->ITargetIsCurrent(to->image)) {
        return;
    }

    VkImageCopy regions[MAX_COPIES];

    for (uint32_t i = 0; i < count; i++) {
        VkImageCopy& region = regions[i];
        region.srcSubresource = { VK_IMAGE_ASPECT_DEPTH_BIT, 0, 0, 1 };
        region.srcOffset = { copies[i].sourceX, copies[i].sourceY, 0 };
        region.dstSubresource = region.srcSubresource;
        region.dstOffset = { copies[i].destX, copies[i].destY, 0 };
        region.extent = { copies[i].width, copies[i].height, 1 };
    }

    this->IPassEnd();
    VkCommandBuffer commands = this->m_frames.Commands();
    GxVk::Transition(commands, from->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
    GxVk::Transition(commands, to->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    vkCmdCopyImage(commands, from->image.handle, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, to->image.handle, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, count, regions);
    from->lastUse = this->m_frames.Current();
    to->lastUse = this->m_frames.Current();
    this->ITexFinish(commands, *to);
}

void CGxDeviceVulkan::DeviceReadPixels(CiRect& rect, TSGrowableArray<CImVector>& pixels) {
    this->ClampRectToWindow(rect);

    uint32_t width = static_cast<uint32_t>(std::max(rect.maxX - rect.minX, 0));
    uint32_t height = static_cast<uint32_t>(std::max(rect.maxY - rect.minY, 0));
    pixels.SetCount(width * height);

    if (!width || !height) {
        return;
    }

    // Opaque white where there is nothing to read.
    memset(pixels.Ptr(), 0xFF, sizeof(CImVector) * width * height);

    if (!this->m_context || !this->m_targetState) {
        return;
    }

#ifdef TOUNDRA_DEBUG_FEATURES
    this->m_screenPasses->ShowForTools();
#endif
    GxVk::Image& source = this->m_coloured ? *this->m_coloured : this->IBackBufferSource();
    VkRect2D from = CopyRect(&rect, source.width, source.height);

    if (!from.extent.width || !from.extent.height) {
        return;
    }

    GxVk::Buffer& readback = this->m_targetState->readback;
    VkDeviceSize size = static_cast<VkDeviceSize>(from.extent.width) * from.extent.height * sizeof(CImVector);

    if (readback.size < size) {
        if (readback.handle) {
            this->m_frames.Retire(readback);
        }

        readback = this->m_vk.CreateBuffer(size, VK_BUFFER_USAGE_TRANSFER_DST_BIT, GxVk::BufferMemory::Readback, "Read back");
    }

    if (!readback.mapped) {
        return;
    }

    VkCommandBuffer commands = this->m_frames.Commands();
    GxVk::Transition(commands, source, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
    VkBufferImageCopy copy = {};
    copy.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
    copy.imageOffset = { from.offset.x, from.offset.y, 0 };
    copy.imageExtent = { from.extent.width, from.extent.height, 1 };
    vkCmdCopyImageToBuffer(commands, source.handle, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, readback.handle, 1, &copy);

    VkMemoryBarrier2 barrier = { VK_STRUCTURE_TYPE_MEMORY_BARRIER_2 };
    barrier.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
    barrier.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    barrier.dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT;
    barrier.dstAccessMask = VK_ACCESS_2_HOST_READ_BIT;
    VkDependencyInfo dependency = { VK_STRUCTURE_TYPE_DEPENDENCY_INFO };
    dependency.memoryBarrierCount = 1;
    dependency.pMemoryBarriers = &barrier;
    vkCmdPipelineBarrier2(commands, &dependency);

    this->m_frames.Finish();
    vmaInvalidateAllocation(this->m_vk.m_allocator, readback.allocation, 0, VK_WHOLE_SIZE);

    const uint8_t* texels = readback.mapped;
    CImVector* dest = pixels.Ptr() + static_cast<size_t>(from.offset.y - rect.minY) * width + (from.offset.x - rect.minX);
    const size_t rowBytes = sizeof(CImVector) * from.extent.width;
    std::vector<uint32_t> row(source.format == GxVk::SCENE_FORMAT_BYTE ? 0 : from.extent.width);

    for (uint32_t y = 0; y < from.extent.height; y++) {
        if (row.empty()) {
            memcpy(dest, texels, rowBytes);
        } else {
            memcpy(row.data(), texels, rowBytes);
            GxVk::ReadScenePixels(source.format, row, row);
            memcpy(dest, row.data(), rowBytes);
        }

        dest += width;
        texels += rowBytes;
    }
}

/**
 * Zeros, as the Direct3D 9 device answered: the game reads no depth.
 */
void CGxDeviceVulkan::DeviceReadDepths(CiRect& rect, TSGrowableArray<float>& depths) {
    this->ClampRectToWindow(rect);

    uint32_t count = static_cast<uint32_t>(std::max(rect.maxY - rect.minY, 0)) * static_cast<uint32_t>(std::max(rect.maxX - rect.minX, 0));
    depths.SetCount(count);

    if (count) {
        memset(depths.Ptr(), 0, sizeof(float) * count);
    }
}
