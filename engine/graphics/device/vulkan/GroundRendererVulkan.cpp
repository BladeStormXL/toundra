#include "engine/graphics/device/vulkan/GroundRendererVulkan.h"
#include "engine/base/Jobs.h"
#include "engine/graphics/device/GxPerf.h"
#include "engine/graphics/device/vulkan/DrawState.h"
#include "engine/graphics/device/vulkan/PlayerGroundPrograms.h"
#include "engine/graphics/device/vulkan/WorldRendererVulkan.h"
#include "engine/storm/storm.h"

using namespace GxVk;

void GroundRendererVulkan::Create() {
    if (!this->m_players) {
        this->m_players = MakePlayerGroundPrograms(this->m_device.m_translated);
        this->m_ground.SetPrograms(this->m_ownAlone ? nullptr : this->m_players);
    }

    this->m_ground.Create(this->m_device.m_vk, this->m_device.m_frames, this->m_device.m_bindless, this->m_device.m_pipelines,
        [](void* param, HTEXTURE texture, bool shown) { return static_cast<GroundRendererVulkan*>(param)->FindPicture(texture, shown); }, this);
}

GroundPicture GroundRendererVulkan::FindPicture(HTEXTURE texture, bool shown) {
    CGxTex* const gxTexture = this->m_find && texture ? this->m_find(texture) : nullptr;

    // One nobody has seen for a while may lose its first levels when memory is short.
    if (gxTexture && shown) {
        gxTexture->m_lastUsed.store(this->m_device.m_videoMemory.clock, std::memory_order_relaxed);
    }

    const CGxDeviceVulkan::Texture* const data = gxTexture ? this->m_device.ITexture(gxTexture) : nullptr;
    return data ? GroundPicture{ data->image.view, data->image.number } : GroundPicture();
}

void GroundRendererVulkan::SetTextures(FindTexture find) {
    JOBS_ASSERT_SERIAL();
    this->m_find = find;
}

void GroundRendererVulkan::UseOwnPrograms(bool own) {
    JOBS_ASSERT_SERIAL();

    if (own != this->m_ownAlone) {
        this->m_ownAlone = own;
        this->m_ground.SetPrograms(own ? nullptr : this->m_players);
    }
}

bool GroundRendererVulkan::HasProgramsForStock() {
    JOBS_ASSERT_SERIAL();
    const bool hasThem = this->m_ground.HasOthersForStock();

    // The map is given back to the game at once and for good: nobody asks again before the next one. Ours alone are a setting of the tools.
    if (!hasThem && !this->m_ownAlone && !this->m_saidStock) {
        this->m_saidStock = true;
        CGxDevice::Log("Ground: the ground of the stock maps is drawn by the programs of the game: %s is not among the player's files, or the card refuses it", this->m_ground.NameOfOthers({ .mix = GroundMix::Over }).c_str());
    }

    return hasThem;
}

void GroundRendererVulkan::SayLasting(size_t visible) {
    const GroundLeftOut& left = this->m_ground.LeftOut();
    const uint32_t late = left.noPipeline + left.unwritten;
    const uint32_t noMemory = left.noSlots + left.noRoom;
    const int32_t seconds = static_cast<int32_t>(LastingStandIn::ENOUGH.count());

    if (this->m_lateProgram.Lasts(late)) {
        const std::string what = left.waiting ? this->m_ground.NameOfOthers(*left.waiting) + " is still being made" : left.waitsForOwn ? "our own program for them is still being made" : "what their program reads is still being written";
        CGxDevice::Log("Ground: for %d s chunks in view have been left to the programs of the game, now %u of %zu: %s", seconds, late, visible, what.c_str());
    }

    if (this->m_ownProgram.Lasts(left.own.has_value())) {
        CGxDevice::Log("Ground: for %d s our own programs have drawn chunks in view, in place of those of the player's files: %s, missing or refused by the card", seconds, this->m_ground.NameOfOthers(*left.own).c_str());
    }

    if (this->m_latePicture.Lasts(left.loading)) {
        CGxDevice::Log("Ground: for %d s chunks in view have been left to the programs of the game, now %u of %zu: a picture of theirs is on its way", seconds, left.loading, visible);
    }

    if (this->m_noMemory.Lasts(noMemory)) {
        CGxDevice::Log("Ground: for %d s chunks in view have been left to the programs of the game, now %u of %zu: there is no room for %u, and no slots for the pictures of %u", seconds, noMemory, visible, left.noRoom, left.noSlots);
    }
}

std::span<uint8_t> GroundRendererVulkan::Squares(uint32_t count) {
    JOBS_ASSERT_SERIAL();
    return this->m_ground.Squares(count);
}

void GroundRendererVulkan::ChunkMade(const GroundChunk& chunk) {
    JOBS_ASSERT_SERIAL();
    this->m_ground.ChunkMade(chunk);
}

void GroundRendererVulkan::ChunkGone(uint32_t number) {
    JOBS_ASSERT_SERIAL();
    this->m_ground.ChunkGone(number);
}

void GroundRendererVulkan::Clear() {
    JOBS_ASSERT_SERIAL();
    this->m_ground.Clear();
}

void GroundRendererVulkan::Expect(std::span<const uint32_t> numbers) {
    JOBS_ASSERT_SERIAL();
    this->m_ground.Expect(numbers);
}

std::span<const uint32_t> GroundRendererVulkan::Prepare(const GroundView& view, std::span<const uint32_t> visible) {
    JOBS_ASSERT_SERIAL();
    GroundTables tables;
    this->m_targets = {};
    WorldRendererVulkan& world = *this->m_device.m_world;
    const bool canRecord = world.CanRecord();

    if (canRecord) {
        // The former view of the same kind and submission has draws in the pass, and shares a block with this one.
        if (this->m_ground.WritesBetweenDraws(view.isMirrored)) {
            this->m_device.IPassEnd();
        }

        tables.view = world.Tables().Resolve(view.view);
        tables.light = world.Tables().Resolve(view.light);
        tables.tables = tables.view ? world.Tables().Root() : 0;
        tables.layerSampler = world.GroundSampler(true);
        tables.clampSampler = world.GroundSampler(false);
        this->m_targets = world.CurrentFormats();
    }

    const std::span<const uint32_t> left = this->m_ground.Prepare(view, tables, this->m_targets, visible);

    // Without a picture to record nothing is drawn, for a reason that is not the ground's.
    if (canRecord && !view.isMirrored && !visible.empty()) {
        this->SayLasting(visible.size());
    }

    if (this->m_ground.NeedsLighting()) {
        // A clear that waits for its pass goes on waiting.
        if (this->m_device.m_inPass) {
            this->m_device.IPassEnd();
        }

        this->m_ground.DrawLighting(this->m_device.m_frames.Commands(), this->m_device.IViewport());
        this->m_device.IStateInvalidate();
    }

    return left;
}

bool GroundRendererVulkan::Draw(bool afterPrepass) {
    JOBS_ASSERT_SERIAL();

    if (!this->m_ground.Kept()) {
        return true;
    }

    // The caller drew something between the two that ended the submission: it can draw its ground another way, but should not have to.
    STORM_ASSERT(this->m_ground.HasViewInSubmission());

    if (!this->m_ground.HasViewInSubmission() || this->m_targets != this->m_device.m_world->CurrentFormats()) {
        return false;
    }

    // The side the client's own ground shows, and its depth.
    WorldPipeline states;
    states.culling = 1;
    states.depthTest = true;
    states.depthWrite = true;
    states.depthFunc = GxCmp_LEqual;

    // The prepass has written the depth of each of them, to the bit.
    if (afterPrepass && this->m_ground.IsAllInPrepass()) {
        states.depthWrite = false;
        states.depthFunc = GxCmp_Equal;
    }
    const VkCommandBuffer commands = this->m_device.m_frames.Commands();

    if (!this->m_device.m_world->BeginStates(commands, states)) {
        return false;
    }

    const uint32_t drawn = this->m_ground.Draw(commands);
    CGxDeviceVulkan::DrawState& state = *this->m_device.m_drawState;
    CGxDeviceVulkan::DrawState::Bound& bound = state.bound;
    bound.pipeline = VK_NULL_HANDLE;
    bound.vertexBuffers[0] = VK_NULL_HANDLE;
    bound.indexBuffer = VK_NULL_HANDLE;
    bound.world = {};
    state.pushMin = 0;
    state.pushMax = sizeof(Push);

#ifdef WOWDECOMP_DEBUG_FEATURES
    GxPerfAdd(GxPerf_Batches, drawn);
#endif

    return drawn != 0;
}

uint32_t GroundRendererVulkan::DrawPrepass() {
    JOBS_ASSERT_SERIAL();

    if (!this->m_ground.Kept() || !this->m_ground.HasViewInSubmission()) {
        return 0;
    }

    // As the colours: the same side, and the depth they would write.
    WorldPipeline states;
    states.culling = 1;
    states.depthTest = true;
    states.depthWrite = true;
    states.depthFunc = GxCmp_LEqual;
    const VkCommandBuffer commands = this->m_device.m_frames.Commands();

    if (!this->m_device.m_world->BeginStates(commands, states)) {
        return 0;
    }

    const uint32_t drawn = this->m_ground.DrawPrepass(commands);
    CGxDeviceVulkan::DrawState& state = *this->m_device.m_drawState;
    CGxDeviceVulkan::DrawState::Bound& bound = state.bound;
    bound.pipeline = VK_NULL_HANDLE;
    bound.vertexBuffers[0] = VK_NULL_HANDLE;
    bound.indexBuffer = VK_NULL_HANDLE;
    bound.world = {};
    state.pushMin = 0;
    state.pushMax = sizeof(Push);
#ifdef WOWDECOMP_DEBUG_FEATURES
    GxPerfAdd(GxPerf_Batches, drawn);
#endif
    return drawn;
}

GroundCounts GroundRendererVulkan::Counts() const {
    const GroundLeftOut& left = this->m_ground.LeftOut();
    return { left.noPipeline, left.unwritten, left.loading, left.noRoom + left.noSlots + left.noLayers };
}

bool GroundRendererVulkan::CanDraw() const {
    return this->m_ground.Kept() && this->m_ground.HasDraws() && this->m_ground.HasViewInSubmission() && this->m_targets == this->m_device.m_world->CurrentFormats();
}
