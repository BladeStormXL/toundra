#pragma once

#include <cstdint>
#include "engine/graphics/device/SunRaysRenderer.h"
#include "engine/graphics/device/vulkan/SunRaysPass.h"

class CGxDeviceVulkan;

/**
 * Draws the glare of the sun with its rays (SunRaysPass.h) over the back buffer of the Vulkan device, in the middle of its frames. The mask
 * comes from the depth buffer, which has the mountains of the horizon. Where the card does not let a program read it, or with several
 * samples a pixel, it comes from the picture of the depth of the solid things along the view, which lacks them: the glare is then also
 * lowered by how much of the sun is hidden.
 */
class SunRaysRendererVulkan final : public SunRaysRenderer {
    public:
    explicit SunRaysRendererVulkan(CGxDeviceVulkan& device) : m_device(device) {}

    void Create();
    void Destroy();
    /// Once a frame, after its draws.
    void Update();
    /// The depth buffer is about to go.
    void ForgetDepth();

    Found Find(const ModernPrograms::SunRaySettings& settings, float skyDepth) override;
    bool Draw(const SunRaysView& view) override;
    uint64_t Bytes() const override { return this->m_pass.Bytes(); }

    private:
    /// Whether the back buffer is being drawn into, all of it, in a frame that can record.
    bool CanDraw() const;
    /// Whether the mask comes from the depth buffer.
    bool ReadsDepthBuffer() const;
    /// No slot when there is no depth to read in this view.
    GxVk::SunRaysDepth FindDepth();

    CGxDeviceVulkan& m_device;
    GxVk::SunRaysPass m_pass;
    /// The slot of the depth buffer, 0 for none yet.
    uint32_t m_depthSlot = 0;
};
