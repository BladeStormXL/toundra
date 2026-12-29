#include "engine/graphics/device/vulkan/LastCopyPass.h"
#include <algorithm>
#include <array>
#include "engine/graphics/device/modern-programs/LastCopy.h"
#include "engine/graphics/device/vulkan/GroundMemory.h"
#include "engine/graphics/device/world-programs/GroundRecords.h"

namespace GxVk {

namespace {

namespace Modern = ModernPrograms;

/// The largest alignment a device may ask of the offset of a storage buffer.
constexpr VkDeviceSize RECORD_ALIGNMENT = 256;
constexpr VkDeviceSize BLOCK_ALIGNMENT = 64;

constexpr VkDeviceSize Aligned(VkDeviceSize bytes, VkDeviceSize alignment) {
    return (bytes + alignment - 1) & ~(alignment - 1);
}

// The kept buffer.
constexpr VkDeviceSize PIXEL_RECORD_AT = 0;
constexpr VkDeviceSize VERTEX_RECORD_AT = Aligned(PIXEL_RECORD_AT + Modern::RECORD_BYTES, RECORD_ALIGNMENT);
constexpr VkDeviceSize VIEW_AT = Aligned(VERTEX_RECORD_AT + Modern::RECORD_BYTES, BLOCK_ALIGNMENT);
constexpr VkDeviceSize PIXEL_AT = Aligned(VIEW_AT + Modern::LAST_COPY_VIEW_BYTES, BLOCK_ALIGNMENT);
constexpr VkDeviceSize ZEROS_AT = Aligned(PIXEL_AT + Modern::LAST_COPY_PIXEL_BYTES, BLOCK_ALIGNMENT);
constexpr VkDeviceSize CORNERS_AT = Aligned(ZEROS_AT + Modern::SKY_ZERO_BYTES, BLOCK_ALIGNMENT);
constexpr VkDeviceSize KEPT_BYTES = Aligned(CORNERS_AT + Modern::LAST_COPY_VERTEX_BYTES, BLOCK_ALIGNMENT);

static_assert(Modern::LAST_COPY_PATTERN_SIDE == DitherPicture::SIZE);

} // namespace

LastCopyPass::LastCopyPass() : m_pattern(Modern::FillLastCopyPattern, "Last copy noise") {}

void LastCopyPass::Create(Context& context, Frames& frames, Bindless& bindless, Pipelines& pipelines, std::shared_ptr<TranslatedPrograms> programs) {
    this->m_context = &context;
    this->m_frames = &frames;
    this->m_bindless = &bindless;
    this->m_programs = std::move(programs);
    this->m_maker.Create(pipelines);
}

void LastCopyPass::Destroy() {
    if (!this->m_context) {
        return;
    }

    this->m_maker.Destroy();
    vkDestroyDescriptorPool(this->m_context->m_device, this->m_pool, nullptr);
    this->m_context->DestroyBuffer(this->m_kept);
    this->m_pattern.Destroy(*this->m_context);
    this->m_pool = VK_NULL_HANDLE;
    this->m_set = VK_NULL_HANDLE;
    this->m_isMemoryRefused = false;
    this->m_found = { FoundPrograms::State::Later };
    this->m_isPending = false;
    this->m_pipeline = VK_NULL_HANDLE;
    this->m_window = VK_FORMAT_UNDEFINED;
    this->m_isPipelineRefused = false;
    this->m_sampler = this->m_slot = this->m_writtenSlot = 0;
    this->m_picture = 0;
    this->m_programs.reset();
    this->m_context = nullptr;
}

void LastCopyPass::Forget() {
    if (this->m_context && this->m_slot) {
        this->m_bindless->RemoveImage(this->m_slot);
    }

    this->m_slot = 0;
    this->m_picture = 0;
}

VkPipeline LastCopyPass::FindPipeline(VkFormat window) {
    if (this->m_window != window) {
        this->m_window = window;
        this->m_pipeline = VK_NULL_HANDLE;
        this->m_isPipelineRefused = false;
    }

    if (this->m_pipeline || this->m_isPipelineRefused) {
        return this->m_pipeline;
    }

    if (this->m_found.state == FoundPrograms::State::Later) {
        this->m_found = FindPlayerPrograms(*this->m_programs, this->m_maker, Modern::LastCopyPrograms(), Modern::CallRecords::One);
        this->m_isPending = this->m_found.state == FoundPrograms::State::Later;
    }

    if (this->m_found.state != FoundPrograms::State::Ready) {
        return VK_NULL_HANDLE;
    }

    PipelineDesc desc;
    desc.vertex = this->m_found.vertex;
    desc.pixel = this->m_found.pixel;
    desc.records = true;
    desc.SetTargets({ window, VK_FORMAT_UNDEFINED, VK_SAMPLE_COUNT_1_BIT });
    desc.attributes[0] = { 0, 0, 0, VK_FORMAT_R32G32B32_SFLOAT };
    desc.attributes[1] = { 1, 1, 0, VK_FORMAT_R32G32B32A32_SFLOAT };
    desc.attributes[2] = { 2, 1, Modern::SKY_COLOUR_BYTES, VK_FORMAT_R32G32_SFLOAT };
    desc.attributeCount = 3;
    this->m_pipeline = this->m_maker.Get(desc, &this->m_isPipelineRefused);
    return this->m_pipeline;
}

bool LastCopyPass::MakeMemory() {
    if (this->m_set || this->m_isMemoryRefused) {
        return this->m_set != VK_NULL_HANDLE;
    }

    this->m_isMemoryRefused = true;
    this->m_kept = this->m_context->CreateBuffer(KEPT_BYTES, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, BufferMemory::Device, "Last copy");

    if (!this->m_kept.handle) {
        return false;
    }

    constexpr std::array<VkDescriptorPoolSize, 2> SIZES = Bindless::RecordsPoolSizes(1);
    VkDescriptorPoolCreateInfo pool = { VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
    pool.maxSets = 1;
    pool.poolSizeCount = static_cast<uint32_t>(SIZES.size());
    pool.pPoolSizes = SIZES.data();

    if (!Check(vkCreateDescriptorPool(this->m_context->m_device, &pool, nullptr, &this->m_pool), "vkCreateDescriptorPool")) {
        this->m_pool = VK_NULL_HANDLE;
        return false;
    }

    const VkDescriptorSetLayout setLayout = this->m_bindless->RecordsSetLayout();
    VkDescriptorSetAllocateInfo info = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
    info.descriptorPool = this->m_pool;
    info.descriptorSetCount = 1;
    info.pSetLayouts = &setLayout;

    if (!Check(vkAllocateDescriptorSets(this->m_context->m_device, &info, &this->m_set), "vkAllocateDescriptorSets")) {
        this->m_set = VK_NULL_HANDLE;
        return false;
    }

    // The programs read no lamp: the bindings of these stay as they are.
    const std::array<VkDescriptorBufferInfo, 2> buffers = { { { this->m_kept.handle, PIXEL_RECORD_AT, Modern::RECORD_BYTES }, { this->m_kept.handle, VERTEX_RECORD_AT, Modern::RECORD_BYTES } } };
    constexpr std::array<uint32_t, 2> BINDINGS = { GXVK_PIXEL_RECORDS_BINDING, GXVK_VERTEX_RECORDS_BINDING };
    std::array<VkWriteDescriptorSet, 2> writes = {};

    for (size_t i = 0; i < writes.size(); i++) {
        writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[i].dstSet = this->m_set;
        writes[i].dstBinding = BINDINGS[i];
        writes[i].descriptorCount = 1;
        writes[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        writes[i].pBufferInfo = &buffers[i];
    }

    vkUpdateDescriptorSets(this->m_context->m_device, static_cast<uint32_t>(writes.size()), writes.data(), 0, nullptr);
    this->m_sampler = this->m_bindless->Sampler({});
    this->m_isMemoryRefused = false;
    return true;
}

bool LastCopyPass::WriteRecords() {
    if (this->m_writtenSlot == this->m_slot) {
        return true;
    }

    // The submissions before this one may still read them.
    const VkCommandBuffer uploads = this->m_frames->Uploads();
    WaitForDraws(uploads);
    const std::span<std::byte> to = std::as_writable_bytes(CopyTo(*this->m_frames, uploads, this->m_kept, 0, static_cast<uint32_t>(KEPT_BYTES)));

    if (to.empty()) {
        return false;
    }

    const Modern::LastCopySlots slots = { this->m_slot, this->m_pattern.Slot(), this->m_sampler, Bindless::BLACK_SLOT };
    const Modern::LastCopyBlocks blocks = { this->m_kept.address + VIEW_AT, this->m_kept.address + PIXEL_AT, this->m_kept.address + ZEROS_AT };
    std::ranges::fill(to, std::byte(0));
    const bool isWritten = Modern::FillLastCopyPixelRecord(slots, blocks, to.subspan(PIXEL_RECORD_AT, Modern::RECORD_BYTES)) && Modern::FillLastCopyVertexRecord(blocks, to.subspan(VERTEX_RECORD_AT, Modern::RECORD_BYTES))
        && Modern::FillLastCopyView(to.subspan(VIEW_AT, Modern::LAST_COPY_VIEW_BYTES)) && Modern::FillLastCopyPixel(Modern::LastCopyNoise::Byte, to.subspan(PIXEL_AT, Modern::LAST_COPY_PIXEL_BYTES))
        && Modern::FillLastCopyVertices(to.subspan(CORNERS_AT, Modern::LAST_COPY_VERTEX_BYTES));
    this->m_writtenSlot = isWritten ? this->m_slot : 0;
    return isWritten;
}

bool LastCopyPass::Prepare(const Image& source, VkFormat window) {
    if (!this->m_context || !this->m_programs || !source.view || !this->FindPipeline(window) || !this->MakeMemory() || !this->m_pattern.Make(*this->m_context, *this->m_frames, *this->m_bindless)) {
        return false;
    }

    if (this->m_picture != source.number) {
        this->Forget();
        this->m_slot = this->m_bindless->AddImage(source.view);
        this->m_picture = this->m_slot ? source.number : 0;
    }

    return this->m_slot && this->WriteRecords();
}

void LastCopyPass::Draw(VkCommandBuffer commands, Image& source, VkImageView target, VkExtent2D extent) {
    Transition(commands, source, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);

    // The triangle covers all of it.
    VkRenderingAttachmentInfo color = { VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO };
    color.imageView = target;
    color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    color.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    VkRenderingInfo rendering = { VK_STRUCTURE_TYPE_RENDERING_INFO };
    rendering.renderArea.extent = extent;
    rendering.layerCount = 1;
    rendering.colorAttachmentCount = 1;
    rendering.pColorAttachments = &color;
    vkCmdBeginRendering(commands, &rendering);

    // Up is the other way than in the clip space of the programs.
    const VkViewport viewport = { 0.0f, static_cast<float>(extent.height), static_cast<float>(extent.width), -static_cast<float>(extent.height), 0.0f, 1.0f };
    constexpr std::array<float, 4> BLEND = {};
    vkCmdSetViewport(commands, 0, 1, &viewport);
    vkCmdSetScissor(commands, 0, 1, &rendering.renderArea);
    vkCmdSetCullMode(commands, VK_CULL_MODE_NONE);
    vkCmdSetPrimitiveTopology(commands, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST);
    vkCmdSetDepthTestEnable(commands, VK_FALSE);
    vkCmdSetDepthWriteEnable(commands, VK_FALSE);
    vkCmdSetDepthCompareOp(commands, VK_COMPARE_OP_ALWAYS);
    vkCmdSetDepthBiasEnable(commands, VK_FALSE);
    vkCmdSetDepthBias(commands, 0.0f, 0.0f, 0.0f);
    vkCmdSetBlendConstants(commands, BLEND.data());

    const std::array<VkBuffer, 2> buffers = { this->m_kept.handle, this->m_kept.handle };
    constexpr std::array<VkDeviceSize, 2> OFFSETS = { CORNERS_AT, CORNERS_AT + Modern::LAST_COPY_SECOND_STREAM };
    constexpr std::array<VkDeviceSize, 2> STRIDES = { sizeof(Modern::Vector3), Modern::SKY_CLOUD_VERTEX_BYTES };
    constexpr uint32_t RECORD = 0;
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, this->m_pipeline);
    vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, this->m_bindless->RecordsLayout(), GXVK_RECORDS_SET, 1, &this->m_set, 0, nullptr);
    vkCmdBindVertexBuffers2(commands, 0, static_cast<uint32_t>(buffers.size()), buffers.data(), OFFSETS.data(), nullptr, STRIDES.data());
    vkCmdPushConstants(commands, this->m_bindless->RecordsLayout(), Bindless::PUSH_STAGES, Modern::RECORD_NUMBER_PUSH_OFFSET, sizeof(RECORD), &RECORD);
    vkCmdDraw(commands, Modern::LAST_COPY_VERTICES, 1, 0, 0);
    vkCmdEndRendering(commands);
}

} // namespace GxVk
