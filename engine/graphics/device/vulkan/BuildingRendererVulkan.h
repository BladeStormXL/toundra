#pragma once

#include <chrono>
#include <cstdint>
#include <span>
#include <vector>
#include "engine/graphics/device/BuildingRenderer.h"
#include "engine/graphics/device/WorldRenderer.h"
#include "engine/graphics/device/vulkan/Buildings.h"
#include "engine/graphics/device/vulkan/LastingStandIn.h"

class CGxDeviceVulkan;

/** Draws the newer buildings (Buildings.h) in the passes of the Vulkan device, between its other draws. */
class BuildingRendererVulkan final : public BuildingRenderer {
    public:
    explicit BuildingRendererVulkan(CGxDeviceVulkan& device) : m_device(device) {}

    void Create();
    void Destroy() { this->m_buildings.Destroy(); }
    /// Once a frame, after its draws.
    void Update() { this->m_buildings.Update(std::chrono::steady_clock::now()); }

    const GxVk::Buildings& Buildings() const { return this->m_buildings; }
    GxVk::Buildings& Buildings() { return this->m_buildings; }
    /// None when one of them has no image.
    GxVk::SunMapsView FindSunMaps(const BuildingSunMaps& sun);
    /// Gives a frame of any view the samplers of the materials and of the passes.
    void GiveSamplers(ModernPrograms::SceneFrame& frame);
    /// Somebody else draws with the scene of the pictures in this frame.
    void ShareScene() { this->m_buildings.ShareScene(); }

    bool HasPrograms() override;
    uint32_t Prepare(const BuildingView& view) override;
    bool IsCurrent() const override;
    void SetAside() override;
    bool TakeBack() override;
    bool CanDraw(uint32_t part) const override { return this->m_buildings.CanDraw(part); }
    void Begin() override { this->m_begins = true; }
    void Draw(uint32_t part) override;
    bool IsInPrepass(uint32_t part) const override { return this->m_buildings.IsInPrepass(part); }
    void DrawPrepass(uint32_t part) override;
    FadeState AskFade(const ModernPrograms::BuildingMaterial& material) override;
    BuildingCounts Counts() const override { return this->m_now.counts; }

    private:
    /// @return false while one of its pictures is on its way
    bool FindPictures(BuildingViewSurface& surface);
    GxVk::BuildingStream FindStream(CGxBuf* buffer, uint32_t inVertex, uint32_t stride);

    CGxDeviceVulkan& m_device;
    GxVk::Buildings m_buildings;
    bool m_begins = true;

    /** What the draws of a picture are recorded from. */
    struct Current {
        /// The colours of what was in the prepass test for an equal depth.
        bool depthEqual = false;
        /// By part, whether its draw into the prepass was recorded for the picture being drawn.
        std::vector<uint8_t> inPrepass;
        BuildingCounts counts;
        GxVk::TargetFormats targets;
        uint64_t submission = 0;
        std::vector<GxVk::BuildingItem> items;
        /// Of each part: its culling, and its depth.
        std::vector<WorldPipeline> states;
    };

    /// That of the last Prepare, and the one that waits for TakeBack.
    Current m_now;
    Current m_aside;
    void Record(uint32_t part, bool prepass);
    /// Has the log say what has kept batches of the last Prepare from the programs of the player's files for long.
    void SayLasting();
    /// Whether all pictures of a surface are there.
    std::vector<uint8_t> m_hasPictures;
    GxVk::LastingStandIn m_lateProgram;
    GxVk::LastingStandIn m_noProgram;
    GxVk::LastingStandIn m_notReady;
};
