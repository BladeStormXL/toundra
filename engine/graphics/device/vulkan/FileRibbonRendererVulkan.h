#pragma once

#include <cstdint>
#include "engine/graphics/device/FileRibbonRenderer.h"
#include "engine/graphics/device/vulkan/FileRibbons.h"

class CGxDeviceVulkan;

/**
 * Draws the ribbons of the newer models in the passes of the Vulkan device (FileRibbons), between its other draws, with the scene the
 * buildings wrote (Buildings::Scene), or that of a window (ModelRendererVulkan::MakeWindowScene).
 */
class FileRibbonRendererVulkan final : public FileRibbonRenderer {
    public:
    explicit FileRibbonRendererVulkan(CGxDeviceVulkan& device) : m_device(device) {}

    void Create();
    /// The card is done with everything.
    void Destroy() { this->m_ribbons.Destroy(); }
    /// Once a frame.
    void Update() { this->m_ribbons.Update(); }

    bool HasPrograms() override;
    bool HasFrame() const override;
    bool Refuses(uint32_t textures, ModernPrograms::ModelBlend blend) override;
    ModernPrograms::RibbonRoom Room() const override { return this->m_ribbons.Room(); }
    uint32_t Prepare(const FileRibbonView& view) override;
    bool CanDraw(uint32_t draw) const override;
    bool Draw(uint32_t draw) override;
    FileRibbonCounts Counts() const override { return this->m_ribbons.Counts(); }

    private:
    CGxDeviceVulkan& m_device;
    GxVk::FileRibbons m_ribbons;
};
