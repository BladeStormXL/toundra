#pragma once

#include <chrono>
#include <cstdint>
#include <optional>
#include <vector>
#include "engine/graphics/device/ModelRenderer.h"
#include "engine/graphics/device/WorldRenderer.h"
#include "engine/graphics/device/vulkan/Models.h"
#include "engine/graphics/device/vulkan/WindowScenes.h"

class CGxDeviceVulkan;

/** Draws the newer models (Models.h) in the passes of the Vulkan device, between its other draws. */
class ModelRendererVulkan final : public ModelRenderer {
    public:
    explicit ModelRendererVulkan(CGxDeviceVulkan& device) : m_device(device) {}

    void Create();
    void Destroy();
    /// Once a frame: gives back the memory nothing was drawn with for a while.
    void Update() { this->m_models.Update(std::chrono::steady_clock::now()); }
    /// The back buffer was made again, maybe of another format: the targets of the world are not known before it is drawn.
    void BackBufferChanged() { this->m_hasWorldTargets = false; }

    const GxVk::Models& Models() const { return this->m_models; }

    bool HasPrograms() override;
    void SetQuality(const ModernPrograms::BuildingQuality& quality, const ModernPrograms::SceneWays& ways) override;
    void SetSky(const ModernPrograms::SkyView* view) override;
    Kind FindKind(const ModernPrograms::ModelMaterial& material, ModernPrograms::ModelVertices vertices, bool namesBones, ModelCover cover) override;
    bool HasWorldTargets() const override;
    uint64_t TargetsNumber() override;
    Kind FindDecalKind(const ModernPrograms::ModelMaterial& material) override;
    Kind FindWindowKind(const ModernPrograms::ModelMaterial& material, ModernPrograms::ModelVertices vertices, bool namesBones, ModelCover cover, uint64_t targets) override;
    void AskFaded(const ModernPrograms::ModelMaterial& material, ModernPrograms::ModelVertices vertices, bool namesBones) override;
    Kind FindWorldKind(const ModernPrograms::ModelMaterial& material, ModernPrograms::ModelVertices vertices, bool namesBones) override;
    Kind FindDepthKind(const ModernPrograms::ModelMaterial& material, ModernPrograms::ModelVertices vertices, bool namesBones) override;
    uint32_t Prepare(const ModelView& view) override;
    bool IsCurrent() const override;
    bool CanDraw(uint32_t part) const override { return this->m_models.CanDraw(part); }
    void Begin() override { this->m_begins = true; }
    void Draw(uint32_t part) override;
    ModelCounts Counts() const override { return this->m_counts; }

    /// The scene of a window that is drawn into the targets of now, for its models, its particles or its ribbons: good until the next one is
    /// made. Null without memory.
    const GxVk::SceneOfPicture* MakeWindowScene(const ModernPrograms::SceneFrame& frame, std::span<const ModernPrograms::Lamp> lamps);

    private:
    /// @return false while one of its pictures is on its way
    bool FindPictures(ModelViewSurface& surface);

    CGxDeviceVulkan& m_device;
    GxVk::Models m_models;
    GxVk::WindowScenes m_windows;
    bool m_begins = true;
    /// That of SetSky, turned for this device.
    std::optional<ModernPrograms::SkyView> m_sky;
    ModelCounts m_counts;
    /// Those of the last Prepare.
    GxVk::TargetFormats m_targets;
    /// Those of the last Prepare of the colours of the world, once there was one.
    GxVk::TargetFormats m_worldTargets;
    bool m_hasWorldTargets = false;
    uint64_t m_submission = 0;
    std::vector<GxVk::ModelItem> m_items;
    std::vector<ModernPrograms::ModelMaterial> m_materials;
    /// Of each part: its culling, and its depth.
    std::vector<WorldPipeline> m_states;
    /// Whether all pictures of a surface are there.
    std::vector<uint8_t> m_hasPictures;
};
