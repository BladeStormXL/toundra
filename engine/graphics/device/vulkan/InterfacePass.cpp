#include "engine/graphics/device/vulkan/InterfacePass.h"
#include <algorithm>
#include <cstddef>
#include <cstring>
#include <utility>
#include "engine/graphics/device/modern-programs/Layout.h"
#include "engine/graphics/device/vulkan/TranslatedPrograms.h"
#include "engine/graphics/device/world-programs/GroundRecords.h"

namespace GxVk {

namespace {

namespace Modern = ModernPrograms;

/// The blocks of a draw in its memory, then its vertices and its indices.
constexpr VkDeviceSize BLOCK_ALIGNMENT = 16;
constexpr VkDeviceSize PIXEL_AT = Modern::INTERFACE_VERTEX_BYTES;
constexpr VkDeviceSize BLOCKS_BYTES = PIXEL_AT + Modern::INTERFACE_PIXEL_BYTES;
constexpr uint32_t ALL_RECORDS = FRAMES_IN_FLIGHT * InterfacePass::MOST_RECORDS;
constexpr VkDeviceSize RECORDS_OF_STAGE = VkDeviceSize(ALL_RECORDS) * Modern::RECORD_BYTES;

static_assert(PIXEL_AT % BLOCK_ALIGNMENT == 0 && BLOCKS_BYTES % BLOCK_ALIGNMENT == 0);
// The largest alignment a device may ask of the offset of a storage buffer.
static_assert(RECORDS_OF_STAGE % 256 == 0);
static_assert(Modern::RECORDS_SET == GXVK_RECORDS_SET && Modern::RECORDS_BINDING == GXVK_PIXEL_RECORDS_BINDING && Modern::VERTEX_RECORDS_BINDING == GXVK_VERTEX_RECORDS_BINDING);
static_assert(sizeof(InterfaceVertex) == 48 && offsetof(InterfaceVertex, colour) == 12 && offsetof(InterfaceVertex, coordinates) == 16);

/// Borders given in texels of the whole texture, in those of the first level the card has.
void Scale(Modern::InterfaceSlices& slices, const InterfaceImage& image) {
    if (slices.on) {
        slices.borders.left *= image.shareAcross;
        slices.borders.right *= image.shareAcross;
        slices.drawnAcross *= image.shareAcross;
        slices.borders.top *= image.shareDown;
        slices.borders.bottom *= image.shareDown;
        slices.drawnDown *= image.shareDown;
    }
}

} // namespace

void InterfacePass::Create(Context& context, Frames& frames, Bindless& bindless, Pipelines& pipelines, std::shared_ptr<TranslatedPrograms> programs) {
    this->m_context = &context;
    this->m_frames = &frames;
    this->m_bindless = &bindless;
    this->m_programs = std::move(programs);
    this->m_maker.Create(pipelines);
    this->m_found.fill({ FoundPrograms::State::Later });
}

void InterfacePass::Destroy() {
    if (!this->m_context) {
        return;
    }

    this->m_maker.Destroy();
    this->m_made.clear();
    this->m_context->DestroyBuffer(this->m_records);
    // A null one is nothing to destroy.
    vkDestroyDescriptorPool(this->m_context->m_device, this->m_pool, nullptr);
    this->m_records = {};
    this->m_pool = VK_NULL_HANDLE;
    this->m_set = VK_NULL_HANDLE;
    this->m_refusedIn = 0;
    this->m_submission = 0;
    this->m_recordCount = 0;
    this->m_programs.reset();
    this->m_context = nullptr;
}

bool InterfacePass::HasPrograms() {
    if (!this->m_context || !this->m_programs) {
        return false;
    }

    // All are asked for before one is looked at.
    for (uint32_t masks = 0; masks < this->m_found.size(); masks++) {
        if (this->m_found[masks].state == FoundPrograms::State::Later) {
            this->m_found[masks] = FindPlayerPrograms(*this->m_programs, this->m_maker, Modern::InterfacePrograms(masks), Modern::CallRecords::One);
        }
    }

    return std::ranges::all_of(this->m_found, [](const FoundPrograms& found) { return found.state == FoundPrograms::State::Ready; });
}

void InterfacePass::PrepareAll(const TargetFormats& targets) {
    if (!this->HasPrograms()) {
        return;
    }

    for (uint32_t masks = 0; masks <= Modern::MAX_INTERFACE_MASKS; masks++) {
        for (const InterfaceBlend blend : { InterfaceBlend::Over, InterfaceBlend::Added }) {
            this->Find(masks, blend, targets, true);
        }
    }
}

VkPipeline InterfacePass::Find(uint32_t masks, InterfaceBlend blend, const TargetFormats& targets, bool ahead) {
    if (masks > Modern::MAX_INTERFACE_MASKS || targets.color == VK_FORMAT_UNDEFINED || !this->HasPrograms()) {
        return VK_NULL_HANDLE;
    }

    auto made = std::ranges::find_if(this->m_made, [&](const Made& one) { return one.masks == masks && one.blend == blend && one.targets == targets; });

    if (made == this->m_made.end()) {
        this->m_made.push_back({ masks, blend, targets });
        made = this->m_made.end() - 1;
    }

    if (made->pipeline || made->isRefused) {
        return made->pipeline;
    }

    PipelineDesc desc;
    desc.vertex = this->m_found[masks].vertex;
    desc.pixel = this->m_found[masks].pixel;
    desc.records = true;
    desc.attributeCount = 3 + masks;
    desc.attributes[0] = { 0, 0, offsetof(InterfaceVertex, place), VK_FORMAT_R32G32B32_SFLOAT };
    desc.attributes[1] = { 1, 0, offsetof(InterfaceVertex, colour), VK_FORMAT_B8G8R8A8_UNORM };

    for (uint32_t i = 0; i <= masks; i++) {
        desc.attributes[2 + i] = { static_cast<uint8_t>(2 + i), 0, static_cast<uint16_t>(offsetof(InterfaceVertex, coordinates) + i * sizeof(C2Vector)), VK_FORMAT_R32G32_SFLOAT };
    }

    desc.SetTargets(targets);
    // As GxBlend_Alpha and GxBlend_Add of the plain draws, the alpha of the target included.
    desc.blend = true;
    desc.source = VK_BLEND_FACTOR_SRC_ALPHA;
    desc.destination = blend == InterfaceBlend::Added ? VK_BLEND_FACTOR_ONE : VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    made->pipeline = this->m_maker.Get(desc, &made->isRefused, ahead);
    return made->pipeline;
}

bool InterfacePass::MakeRecords() {
    if (this->m_set) {
        return true;
    }

    if (this->m_refusedIn == this->m_frames->Current()) {
        return false;
    }

    // Until all of it is there.
    this->m_refusedIn = this->m_frames->Current();
    const VkDevice device = this->m_context->m_device;

    if (!this->m_records.handle) {
        this->m_records = this->m_context->CreateBuffer(2 * RECORDS_OF_STAGE, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, BufferMemory::Upload, "Interface records");

        if (!this->m_records.handle || !this->m_records.mapped) {
            return false;
        }
    }

    if (!this->m_pool) {
        constexpr std::array<VkDescriptorPoolSize, 2> SIZES = Bindless::RecordsPoolSizes(1);
        VkDescriptorPoolCreateInfo pool = { VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
        pool.maxSets = 1;
        pool.poolSizeCount = static_cast<uint32_t>(SIZES.size());
        pool.pPoolSizes = SIZES.data();

        if (!Check(vkCreateDescriptorPool(device, &pool, nullptr, &this->m_pool), "vkCreateDescriptorPool")) {
            this->m_pool = VK_NULL_HANDLE;
            return false;
        }
    }

    const VkDescriptorSetLayout setLayout = this->m_bindless->RecordsSetLayout();
    VkDescriptorSetAllocateInfo info = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
    info.descriptorPool = this->m_pool;
    info.descriptorSetCount = 1;
    info.pSetLayouts = &setLayout;

    if (!Check(vkAllocateDescriptorSets(device, &info, &this->m_set), "vkAllocateDescriptorSets")) {
        this->m_set = VK_NULL_HANDLE;
        return false;
    }

    // These programs read no lamp: the bindings of the lamps stay as they are.
    const VkDescriptorBufferInfo buffers[2] = { { this->m_records.handle, 0, RECORDS_OF_STAGE }, { this->m_records.handle, RECORDS_OF_STAGE, RECORDS_OF_STAGE } };
    constexpr uint32_t BINDINGS[2] = { GXVK_PIXEL_RECORDS_BINDING, GXVK_VERTEX_RECORDS_BINDING };
    VkWriteDescriptorSet writes[2] = {};

    for (uint32_t i = 0; i < 2; i++) {
        writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[i].dstSet = this->m_set;
        writes[i].dstBinding = BINDINGS[i];
        writes[i].descriptorCount = 1;
        writes[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        writes[i].pBufferInfo = &buffers[i];
    }

    vkUpdateDescriptorSets(device, 2, writes, 0, nullptr);
    this->m_refusedIn = 0;
    return true;
}

bool InterfacePass::IsSame(const Drawn& a, const Drawn& b) {
    return a.images == b.images && a.view.toClip.m == b.view.toClip.m && a.view.left == b.view.left && a.view.top == b.view.top && a.view.width == b.view.width && a.view.height == b.view.height
        && a.view.wholePixels == b.view.wholePixels && !memcmp(&a.look, &b.look, sizeof(a.look));
}

bool InterfacePass::Fill(const Drawn& drawn, const Slice& blocks, uint32_t record) {
    const std::span<std::byte> to = std::as_writable_bytes(std::span(blocks.data, BLOCKS_BYTES));
    const std::span<std::byte> records = std::as_writable_bytes(std::span(this->m_records.mapped, 2 * RECORDS_OF_STAGE));
    const Modern::InterfaceBlocks addresses = { blocks.address, blocks.address + PIXEL_AT };
    Modern::InterfaceView turned = drawn.view;
    turned.toClip = TurnOver(turned.toClip);
    Modern::InterfaceSlots slots;
    slots.picture = drawn.images[0].slot;
    slots.pictureSampler = drawn.images[0].sampler;

    for (uint32_t i = 0; i < drawn.look.masks; i++) {
        slots.masks[i] = drawn.images[1 + i].slot;
        slots.maskSamplers[i] = drawn.images[1 + i].sampler;
    }

    return Modern::FillInterfaceVertex(turned, drawn.images[0].size, to.first(Modern::INTERFACE_VERTEX_BYTES))
        // The soft edges are places on the target: they are told where up is.
        && Modern::FillInterfacePixel(drawn.look, drawn.view, drawn.images[0].size, to.subspan(PIXEL_AT, Modern::INTERFACE_PIXEL_BYTES))
        && Modern::FillInterfacePixelRecord(drawn.look.masks, slots, addresses, records.subspan(record * Modern::RECORD_BYTES, Modern::RECORD_BYTES))
        && Modern::FillInterfaceVertexRecord(addresses, records.subspan(RECORDS_OF_STAGE + record * Modern::RECORD_BYTES, Modern::RECORD_BYTES));
}

bool InterfacePass::Draw(VkCommandBuffer commands, VkPipeline pipeline, const InterfaceDraw& draw, const Modern::InterfaceView& view, const InterfaceImages& images) {
    if (!pipeline || draw.vertices.empty() || draw.indices.empty() || draw.look.masks > Modern::MAX_INTERFACE_MASKS || !this->MakeRecords()) {
        return false;
    }

    Drawn drawn = { draw.look, view, {} };
    Scale(drawn.look.slices, images[0]);
    drawn.images[0] = images[0];

    for (uint32_t i = 0; i < draw.look.masks; i++) {
        Scale(drawn.look.mask[i].slices, images[1 + i]);
        drawn.images[1 + i] = images[1 + i];
    }

    drawn.look = Modern::SettledInterfaceLook(drawn.look);

    if (this->m_submission != this->m_frames->Current()) {
        this->m_submission = this->m_frames->Current();
        this->m_recordCount = 0;
    }

    const bool isNew = !this->m_recordCount || !IsSame(drawn, this->m_last);

    if (isNew && this->m_recordCount == MOST_RECORDS) {
        return false;
    }

    const VkDeviceSize blockBytes = isNew ? BLOCKS_BYTES : 0;
    const Slice slice = this->m_frames->Upload(blockBytes + draw.vertices.size_bytes() + draw.indices.size_bytes(), BLOCK_ALIGNMENT);
    // The submissions that may still be under way have the other parts of the buffer.
    const uint32_t firstRecord = static_cast<uint32_t>(this->m_submission % FRAMES_IN_FLIGHT) * MOST_RECORDS;

    if (!slice.data || (isNew && !this->Fill(drawn, slice, firstRecord + this->m_recordCount))) {
        return false;
    }

    if (isNew) {
        this->m_last = drawn;
        this->m_recordCount++;
    }

    memcpy(slice.data + blockBytes, draw.vertices.data(), draw.vertices.size_bytes());
    memcpy(slice.data + blockBytes + draw.vertices.size_bytes(), draw.indices.data(), draw.indices.size_bytes());

    const uint32_t record = firstRecord + this->m_recordCount - 1;
    const VkPipelineLayout layout = this->m_bindless->RecordsLayout();
    const VkDeviceSize vertices = slice.offset + blockBytes;
    constexpr VkDeviceSize STRIDE = sizeof(InterfaceVertex);
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
    vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, GXVK_RECORDS_SET, 1, &this->m_set, 0, nullptr);
    vkCmdPushConstants(commands, layout, Bindless::PUSH_STAGES, Modern::RECORD_NUMBER_PUSH_OFFSET, sizeof(record), &record);
    vkCmdBindVertexBuffers2(commands, 0, 1, &slice.buffer, &vertices, nullptr, &STRIDE);
    vkCmdBindIndexBuffer(commands, slice.buffer, vertices + draw.vertices.size_bytes(), VK_INDEX_TYPE_UINT16);
    vkCmdDrawIndexed(commands, static_cast<uint32_t>(draw.indices.size()), 1, 0, 0, 0);
    return true;
}

} // namespace GxVk
