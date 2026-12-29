#pragma once

#include <cstdint>
#include <vector>
#include "engine/graphics/device/OutlineRenderer.h"
#include "engine/graphics/device/vulkan/OutlinePass.h"

class CGxDeviceVulkan;

/** Draws the lines around things (OutlinePass.h) over the picture of the window of the Vulkan device, in the middle of its frames. */
class OutlineRendererVulkan final : public OutlineRenderer {
    public:
    explicit OutlineRendererVulkan(CGxDeviceVulkan& device) : m_device(device) {}

    void Create();
    void Destroy();
    /// Once a frame, after its draws.
    void Update();

    bool Draw(const OutlineView& view) override;
    uint64_t Bytes() const override { return this->m_pass.Bytes(); }

    private:
    CGxDeviceVulkan& m_device;
    GxVk::OutlinePass m_pass;
    std::vector<GxVk::OutlineItem> m_items;
};
