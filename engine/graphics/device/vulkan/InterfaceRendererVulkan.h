#pragma once

#include "engine/graphics/device/vulkan/InterfacePass.h"

class CGxDeviceVulkan;

/**
 * Draws the shapes of the interface that ask for more than a plain texture among the other draws of the Vulkan device: it finds the pictures,
 * the transform and the area of now, and says what of the command buffer is no longer as the device left it.
 */
class InterfaceRendererVulkan final : public InterfaceRenderer {
    public:
    explicit InterfaceRendererVulkan(CGxDeviceVulkan& device) : m_device(device) {}

    void Create();
    /// The card is done with everything.
    void Destroy() { this->m_pass.Destroy(); }
    /// Once a frame: has the pipelines of the main picture made before the first window asks for one.
    void Update();

    bool HasPrograms() override;
    bool CanDraw(const InterfaceDraw& draw) override;
    bool Draw(const InterfaceDraw& draw) override;

    private:
    struct Ready {
        VkPipeline pipeline = VK_NULL_HANDLE;
        GxVk::InterfaceImages images;
    };

    /// @return without a pipeline when it cannot be drawn. Outside of the part that records: it may fill a texture
    Ready Find(const InterfaceDraw& draw);
    /// @param isWrapped  across, then down: the coordinates it is read at go past its sides. It repeats there when its flags say so
    GxVk::InterfaceImage FindImage(CGxTex* texture, const std::array<bool, 2>* isWrapped);

    CGxDeviceVulkan& m_device;
    GxVk::InterfacePass m_pass;
};
