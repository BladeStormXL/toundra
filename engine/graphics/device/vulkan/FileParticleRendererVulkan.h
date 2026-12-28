#pragma once

#include <cstdint>
#include "engine/graphics/device/FileParticleRenderer.h"
#include "engine/graphics/device/vulkan/FileParticles.h"

class CGxDeviceVulkan;

/**
 * Draws the particles of the newer models in the passes of the Vulkan device (FileParticles), between its other draws, with the scene the
 * buildings wrote (Buildings::Scene), or that of a window (ModelRendererVulkan::MakeWindowScene).
 */
class FileParticleRendererVulkan final : public FileParticleRenderer {
    public:
    explicit FileParticleRendererVulkan(CGxDeviceVulkan& device) : m_device(device) {}

    void Create();
    /// The card is done with everything.
    void Destroy() { this->m_particles.Destroy(); }
    /// Once a frame.
    void Update() { this->m_particles.Update(); }

    bool HasPrograms() override;
    State Find(const FileParticleDraw& draw, bool isWindow) override;
    uint32_t Prepare(const FileParticleView& view) override;
    bool CanDraw(uint32_t draw) const override;
    void Begin() override { this->m_begins = true; }
    void Draw(uint32_t draw) override;
    FileParticleCounts Counts() const override { return this->m_particles.Counts(); }
    bool HoldsMemory() const override { return this->m_particles.HoldsMemory(); }

    private:
    CGxDeviceVulkan& m_device;
    GxVk::FileParticles m_particles;
    bool m_begins = true;
};
