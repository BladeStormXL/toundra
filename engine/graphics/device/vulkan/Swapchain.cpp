#include "engine/graphics/device/vulkan/Swapchain.h"
#include <algorithm>
#include "engine/graphics/device/CGxDevice.h"
#include "engine/graphics/device/vulkan/LastCopyPass.h"
#include "engine/platform/PreciseSleep.h"

namespace GxVk {

/// A window that gives no image back in this time (nanoseconds) skips the frame instead of hanging the client.
static constexpr uint64_t ACQUIRE_TIMEOUT = 1000000000ull;

static SIZE ClientSize(HWND window) {
    RECT rect = {};
    GetClientRect(window, &rect);
    return { rect.right, rect.bottom };
}

bool Swapchain::Create(Context& context, Frames& frames, HWND window) {
    this->m_context = &context;
    this->m_frames = &frames;
    this->m_window = window;

    if (!this->CreateSurface()) {
        this->Destroy();
        return false;
    }

    VkBool32 supported = VK_FALSE;
    uint32_t count = 0;
    vkGetPhysicalDeviceSurfaceSupportKHR(context.m_physicalDevice, context.m_queueFamily, this->m_surface, &supported);
    vkGetPhysicalDeviceSurfaceFormatsKHR(context.m_physicalDevice, this->m_surface, &count, nullptr);
    std::vector<VkSurfaceFormatKHR> formats(count);
    vkGetPhysicalDeviceSurfaceFormatsKHR(context.m_physicalDevice, this->m_surface, &count, formats.data());
    const bool hasFormat = std::any_of(formats.begin(), formats.end(), [](const VkSurfaceFormatKHR& f) {
        return f.format == FORMAT && f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    });

    if (!supported || !hasFormat) {
        CGxDevice::Log("Vulkan: the window cannot be drawn to (queue %d, B8G8R8A8_UNORM %d)", supported, hasFormat);
        this->Destroy();
        return false;
    }

    this->m_acquired.resize(FRAMES_IN_FLIGHT + 1);

    for (VkSemaphore& semaphore : this->m_acquired) {
        VkSemaphoreCreateInfo info = { VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };

        if (!Check(vkCreateSemaphore(context.m_device, &info, nullptr, &semaphore), "vkCreateSemaphore")) {
            this->Destroy();
            return false;
        }
    }

    return true;
}

bool Swapchain::CreateSurface() {
    VkWin32SurfaceCreateInfoKHR info = { VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR };
    info.hinstance = reinterpret_cast<HINSTANCE>(GetWindowLongPtrA(this->m_window, GWLP_HINSTANCE));
    info.hwnd = this->m_window;

    if (!Check(vkCreateWin32SurfaceKHR(this->m_context->m_instance, &info, nullptr, &this->m_surface), "vkCreateWin32SurfaceKHR")) {
        this->m_surface = VK_NULL_HANDLE;
        return false;
    }

    return true;
}

void Swapchain::DestroyImages() {
    const VkDevice device = this->m_context->m_device;

    if (this->m_times) {
        this->m_times->Leave();
    }

    for (VkImageView view : this->m_views) {
        vkDestroyImageView(device, view, nullptr);
    }

    this->m_views.clear();

    if (this->m_swapchain) {
        vkDestroySwapchainKHR(device, this->m_swapchain, nullptr);
        this->m_swapchain = VK_NULL_HANDLE;
    }

    for (VkSemaphore semaphore : this->m_rendered) {
        vkDestroySemaphore(device, semaphore, nullptr);
    }

    this->m_rendered.clear();
    this->m_images.clear();
}

void Swapchain::CheckSurface(VkResult result) {
    if (result != VK_ERROR_SURFACE_LOST_KHR) {
        return;
    }

    // A swapchain goes before its surface.
    vkDeviceWaitIdle(this->m_context->m_device);
    this->DestroyImages();
    vkDestroySurfaceKHR(this->m_context->m_instance, this->m_surface, nullptr);
    this->CreateSurface();
    this->m_stale = true;
}

void Swapchain::Destroy() {
    if (!this->m_context) {
        return;
    }

    const VkDevice device = this->m_context->m_device;
    vkDeviceWaitIdle(device);

    this->DestroyImages();

    for (VkSemaphore semaphore : this->m_acquired) {
        vkDestroySemaphore(device, semaphore, nullptr);
    }

    if (this->m_surface) {
        vkDestroySurfaceKHR(this->m_context->m_instance, this->m_surface, nullptr);
    }

    *this = Swapchain();
}

bool Swapchain::Recreate(bool vsync) {
    // It could not be made again when it was lost.
    if (!this->m_surface && !this->CreateSurface()) {
        return false;
    }

    const Context& context = *this->m_context;
    VkSurfaceCapabilitiesKHR caps;
    const SIZE client = ClientSize(this->m_window);
    VkResult result = vkGetPhysicalDeviceSurfaceCapabilitiesKHR(context.m_physicalDevice, this->m_surface, &caps);

    if (!Check(result, "vkGetPhysicalDeviceSurfaceCapabilitiesKHR")) {
        this->CheckSurface(result);
        return false;
    }

    VkExtent2D extent = caps.currentExtent;

    if (extent.width == UINT32_MAX) {
        extent.width = std::clamp(static_cast<uint32_t>(client.cx), caps.minImageExtent.width, caps.maxImageExtent.width);
        extent.height = std::clamp(static_cast<uint32_t>(client.cy), caps.minImageExtent.height, caps.maxImageExtent.height);
    }

    if (!extent.width || !extent.height) {
        return false;
    }

    VkPresentModeKHR mode = VK_PRESENT_MODE_FIFO_KHR;

    if (!vsync) {
        VkPresentModeKHR modes[16];
        uint32_t count = 16;
        vkGetPhysicalDeviceSurfacePresentModesKHR(context.m_physicalDevice, this->m_surface, &count, modes);

        // The last one found wins: tearing beats waiting for the next refresh.
        for (VkPresentModeKHR wanted : { VK_PRESENT_MODE_MAILBOX_KHR, VK_PRESENT_MODE_IMMEDIATE_KHR }) {
            mode = std::find(modes, modes + count, wanted) != modes + count ? wanted : mode;
        }
    }

    VkSwapchainCreateInfoKHR info = { VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR };
    info.surface = this->m_surface;
    info.minImageCount = std::max(caps.minImageCount, 3u);
    info.minImageCount = caps.maxImageCount ? std::min(info.minImageCount, caps.maxImageCount) : info.minImageCount;
    info.imageFormat = FORMAT;
    info.imageColorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    info.imageExtent = extent;
    info.imageArrayLayers = 1;
    info.imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | (caps.supportedUsageFlags & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT);
    info.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    info.preTransform = caps.currentTransform;
    info.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    info.presentMode = mode;
    info.clipped = VK_TRUE;
    info.oldSwapchain = this->m_swapchain;

    // A window as large as the screen may be given the whole screen by the driver, past the compositor of the desktop: a recording
    // or a shared screen is then black. Asked never to, the driver leaves the picture to the desktop.
    VkSurfaceFullScreenExclusiveInfoEXT screen = { VK_STRUCTURE_TYPE_SURFACE_FULL_SCREEN_EXCLUSIVE_INFO_EXT };
    screen.fullScreenExclusive = VK_FULL_SCREEN_EXCLUSIVE_DISALLOWED_EXT;

    if (context.m_features.sharedScreen) {
        info.pNext = &screen;
    }

    // The thread may not ask about a swapchain that is retired.
    if (this->m_times) {
        this->m_times->Leave();
    }

    // The presentations under way still use the old images and their semaphores.
    vkQueueWaitIdle(context.m_queue);
    VkSwapchainKHR swapchain = VK_NULL_HANDLE;
    result = vkCreateSwapchainKHR(context.m_device, &info, nullptr, &swapchain);

    // Made or not, the call retired the old one.
    this->DestroyImages();

    if (!Check(result, "vkCreateSwapchainKHR")) {
        this->CheckSurface(result);
        return false;
    }

    this->m_swapchain = swapchain;

    uint32_t count = 0;
    vkGetSwapchainImagesKHR(context.m_device, swapchain, &count, nullptr);
    this->m_images.resize(count);

    if (!Check(vkGetSwapchainImagesKHR(context.m_device, swapchain, &count, this->m_images.data()), "vkGetSwapchainImagesKHR")) {
        return false;
    }

    for (uint32_t i = 0; i < count; i++) {
        VkSemaphoreCreateInfo semaphoreInfo = { VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
        VkSemaphore semaphore = VK_NULL_HANDLE;

        if (!Check(vkCreateSemaphore(context.m_device, &semaphoreInfo, nullptr, &semaphore), "vkCreateSemaphore")) {
            return false;
        }

        this->m_rendered.push_back(semaphore);
        context.Name(VK_OBJECT_TYPE_IMAGE, reinterpret_cast<uint64_t>(this->m_images[i]), "Window");
    }

    for (uint32_t i = 0; i < count && (info.imageUsage & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT); i++) {
        VkImageViewCreateInfo viewInfo = { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
        viewInfo.image = this->m_images[i];
        viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
        viewInfo.format = FORMAT;
        viewInfo.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
        VkImageView view = VK_NULL_HANDLE;

        // The copy does without.
        if (!Check(vkCreateImageView(context.m_device, &viewInfo, nullptr, &view), "vkCreateImageView")) {
            break;
        }

        this->m_views.push_back(view);
    }

    this->m_extent = extent;
    this->m_client = client;
    this->m_vsync = vsync;
    this->m_stale = false;
    this->m_optimal = false;
#ifdef WOWDECOMP_DEBUG_FEATURES
    this->m_numbers.assign(count, 0);
#endif
    CGxDevice::Log("Vulkan: %u window images of %ux%u, present mode %d, whole screen for the driver %s", count, extent.width, extent.height, static_cast<int32_t>(mode),
        context.m_features.sharedScreen ? "refused" : "allowed");
    return true;
}

/** What an image of the window is, and who wrote it or is about to. */
struct WindowUse {
    VkImageLayout layout;
    VkPipelineStageFlags2 stages;
    VkAccessFlags2 access;
};

/// In the stage the submission waits for the acquired image in (Frames::Submit): the change of layout comes after it, and what comes after
/// that waits too, in any stage. Nothing drawn before waits for the window.
static constexpr WindowUse ACQUIRED = { VK_IMAGE_LAYOUT_UNDEFINED, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_NONE };
static constexpr WindowUse COPIED = { VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT };
static constexpr WindowUse DRAWN = { VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT };
static constexpr WindowUse SHOWN = { VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE };

static void WindowBarrier(VkCommandBuffer commands, VkImage image, const WindowUse& from, const WindowUse& to) {
    VkImageMemoryBarrier2 barrier = { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2 };
    barrier.srcStageMask = from.stages;
    barrier.srcAccessMask = from.access;
    barrier.dstStageMask = to.stages;
    barrier.dstAccessMask = to.access;
    barrier.oldLayout = from.layout;
    barrier.newLayout = to.layout;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image;
    barrier.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    VkDependencyInfo dependency = { VK_STRUCTURE_TYPE_DEPENDENCY_INFO };
    dependency.imageMemoryBarrierCount = 1;
    dependency.pImageMemoryBarriers = &barrier;
    vkCmdPipelineBarrier2(commands, &dependency);
}

static void CopyToWindow(VkCommandBuffer commands, Image& source, VkImage target, VkExtent2D extent) {
    Transition(commands, source, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);

    if (source.format == Swapchain::FORMAT && source.width == extent.width && source.height == extent.height) {
        VkImageCopy region = {};
        region.srcSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
        region.dstSubresource = region.srcSubresource;
        region.extent = { source.width, source.height, 1 };
        vkCmdCopyImage(commands, source.handle, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, target, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
    } else {
        VkImageBlit region = {};
        region.srcSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
        region.srcOffsets[1] = { static_cast<int32_t>(source.width), static_cast<int32_t>(source.height), 1 };
        region.dstSubresource = region.srcSubresource;
        region.dstOffsets[1] = { static_cast<int32_t>(extent.width), static_cast<int32_t>(extent.height), 1 };
        vkCmdBlitImage(commands, source.handle, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, target, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region, VK_FILTER_LINEAR);
    }
}

bool Swapchain::Present(Image& source, bool vsync, LastCopyPass* pass) {
    const SIZE client = ClientSize(this->m_window);
    uint32_t index = 0;
    VkResult acquired = VK_NOT_READY;

    // A second try when the window changed between the look at its size and the acquisition.
    for (uint32_t attempt = 0; attempt < 2 && acquired != VK_SUCCESS && acquired != VK_SUBOPTIMAL_KHR && client.cx && client.cy; attempt++) {
        const bool resized = client.cx != this->m_client.cx || client.cy != this->m_client.cy;

        if ((this->m_stale || !this->m_swapchain || resized || vsync != this->m_vsync) && !this->Recreate(vsync)) {
            this->m_stale = true;
            break;
        }

        const uint64_t before = OsGetTimeNs();
        acquired = vkAcquireNextImageKHR(this->m_context->m_device, this->m_swapchain, ACQUIRE_TIMEOUT, this->m_acquired[this->m_acquire], VK_NULL_HANDLE, &index);
        this->m_waited += static_cast<int64_t>(OsGetTimeNs() - before);

        if (acquired == VK_TIMEOUT) {
            break;
        }

        if (acquired < 0) {
            this->m_stale = true;

            if (acquired != VK_ERROR_OUT_OF_DATE_KHR) {
                Check(acquired, "vkAcquireNextImageKHR");
                this->CheckSurface(acquired);
                break;
            }
        }
    }

    if (acquired != VK_SUCCESS && acquired != VK_SUBOPTIMAL_KHR) {
        this->m_frames->Submit();
        return false;
    }

#ifdef WOWDECOMP_DEBUG_FEATURES
    // In the order of the vertical sync an image comes back when the picture after the one it showed takes the screen. Where the driver blocks for it, that is
    // this moment; else it was at some time before.
    if (this->m_vsync && this->m_times && !this->m_context->m_features.presentWait && this->m_numbers[index]) {
        this->m_times->ShownBy(this->m_numbers[index] + 1, static_cast<int64_t>(OsGetTimeNs()));
    }
#endif

    VkCommandBuffer commands = this->m_frames->Commands();
    const VkImage target = this->m_images[index];
    const bool isDrawn = pass && index < this->m_views.size();
    WindowBarrier(commands, target, ACQUIRED, isDrawn ? DRAWN : COPIED);

    if (isDrawn) {
        pass->Draw(commands, source, this->m_views[index], this->m_extent);
    } else {
        CopyToWindow(commands, source, target, this->m_extent);
    }

    WindowBarrier(commands, target, isDrawn ? DRAWN : COPIED, SHOWN);
    this->m_frame.submission = this->m_frames->Submit(this->m_acquired[this->m_acquire], this->m_rendered[index]);
    this->m_acquire = (this->m_acquire + 1) % static_cast<uint32_t>(this->m_acquired.size());

    // What the presentation would wait for was not submitted.
    if (this->m_frames->Lost()) {
        return false;
    }

    VkPresentInfoKHR info = { VK_STRUCTURE_TYPE_PRESENT_INFO_KHR };
    info.waitSemaphoreCount = 1;
    info.pWaitSemaphores = &this->m_rendered[index];
    info.swapchainCount = 1;
    info.pSwapchains = &this->m_swapchain;
    info.pImageIndices = &index;

    this->m_frame.number = ++this->m_number;
    VkPresentIdKHR number = { VK_STRUCTURE_TYPE_PRESENT_ID_KHR };
    number.swapchainCount = 1;
    number.pPresentIds = &this->m_frame.number;

    if (this->m_context->m_features.presentWait) {
        this->m_frame.swapchain = this->m_swapchain;
        info.pNext = &number;
    }

    const VkResult presented = vkQueuePresentKHR(this->m_context->m_queue, &info);

    if (presented == VK_ERROR_OUT_OF_DATE_KHR) {
        this->m_stale = true;
    } else if (presented == VK_SUBOPTIMAL_KHR) {
        // One that was never optimal would not be better made again.
        this->m_stale = this->m_optimal;
    } else if (Check(presented, "vkQueuePresentKHR")) {
        this->m_optimal = true;
    } else {
        this->CheckSurface(presented);
    }

    if (presented >= VK_SUCCESS && this->m_follows) {
        if (!this->m_times) {
            this->m_times = std::make_unique<PresentTimes>(*this->m_context, this->m_frames->Timeline(), this->m_window);
        }

#ifdef WOWDECOMP_DEBUG_FEATURES
        this->m_frame.input = CGxDevice::s_inputReadNs;
        this->m_numbers[index] = this->m_frame.number;
#endif
        this->m_times->Add(this->m_frame);
    }

    return presented >= VK_SUCCESS;
}

int64_t Swapchain::NextStart(int64_t now) {
    this->m_frame.aim = 0;
    this->m_start = 0;

    // Without the wait for the screen a picture replaces the one before at once: there is no refresh to aim at.
    if (!this->m_vsync || !this->m_times || !this->m_swapchain) {
        return 0;
    }

    const RefreshPlan::Start start = this->m_times->Next(this->m_number + 1, now);
    this->m_frame.aim = start.aim;
    this->m_start = start.start;
    return start.start;
}

void Swapchain::BeginFrame(int64_t now, bool follows) {
    // Later than that is nothing the plan can learn from.
    constexpr int64_t LATE_NS = 500000;

    if (now > this->m_start + LATE_NS) {
        // Held back by the limit of the frames a second, or by Windows: it says nothing about the plan when it misses that refresh.
        this->m_frame.aim = 0;
    }

    this->m_frame.start = now;
    this->m_waited = 0;
    this->m_follows = follows && this->m_vsync && this->m_context->m_features.presentWait;
#ifdef WOWDECOMP_DEBUG_FEATURES
    this->m_follows |= this->m_followsAll;
#endif
}

} // namespace GxVk
