#include "engine/graphics/device/vulkan/PictureColoursPass.h"
#include <algorithm>
#include <cstddef>
#include <cstring>
#include <functional>
#include <utility>
#include "engine/graphics/device/modern-programs/Layout.h"
#include "engine/graphics/device/modern-programs/Resample.h"
#include "engine/graphics/device/vulkan/GroundMemory.h"
#include "engine/graphics/device/vulkan/TranslatedPrograms.h"
#include "engine/graphics/device/world-programs/GroundRecords.h"

namespace GxVk {

namespace {

namespace Modern = ModernPrograms;

using Row = std::array<float, 4>;

/// Register 1 of the program that helps.
struct HelpBlock {
    /// The colours that are seen, one a row.
    std::array<Row, 3> seen;
    /// x: the strength.
    Row strength;
};

/// Register 1 of the program that corrects.
struct CorrectionBlock {
    /// x: the contrast, y: the brightness, z: the power.
    Row values;
};

/// The largest alignment a device may ask of the offset of a storage buffer.
constexpr VkDeviceSize RECORD_ALIGNMENT = 256;
constexpr VkDeviceSize BLOCK_ALIGNMENT = 64;
constexpr uint32_t RECORDS = 2;

constexpr VkDeviceSize Aligned(VkDeviceSize bytes, VkDeviceSize alignment) {
    return (bytes + alignment - 1) & ~(alignment - 1);
}

// The kept buffer: the records of a stage, one a step, then the blocks.
constexpr VkDeviceSize RECORDS_BYTES = VkDeviceSize{ RECORDS } * Modern::RECORD_BYTES;
constexpr VkDeviceSize PIXEL_RECORDS_AT = 0;
constexpr VkDeviceSize VERTEX_RECORDS_AT = Aligned(PIXEL_RECORDS_AT + RECORDS_BYTES, RECORD_ALIGNMENT);
constexpr VkDeviceSize HELP_AT = Aligned(VERTEX_RECORDS_AT + RECORDS_BYTES, BLOCK_ALIGNMENT);
constexpr VkDeviceSize CORRECTION_AT = Aligned(HELP_AT + sizeof(HelpBlock), BLOCK_ALIGNMENT);
constexpr VkDeviceSize VERTEX_AT = Aligned(CORRECTION_AT + sizeof(CorrectionBlock), BLOCK_ALIGNMENT);
constexpr VkDeviceSize KEPT_BYTES = Aligned(VERTEX_AT + Modern::RESAMPLE_VERTEX_BYTES, BLOCK_ALIGNMENT);

constexpr uint32_t CORNERS = 3;

/// The program that corrects has an entry for each set of what it changes: this one changes all, and what is neutral stays as it is.
constexpr uint32_t ALL_CORRECTIONS = 7;
/// Of the program for the colour blind: what they do not see goes to what they see. The one before it shows what they see.
constexpr uint32_t HELPS = 1;

/// One read of the whole picture, a pixel for a pixel: its vertex program is that of all here, and its records fit them.
Modern::ResampleChoice WholePicture() {
    return Modern::ChooseResample(Modern::ResampleWay::Point, { .picture = { 1, 1 } }, { 1, 1 });
}

template <typename Block> void Put(const Block& block, std::span<std::byte> to, VkDeviceSize at) {
    memcpy(to.subspan(at, sizeof(Block)).data(), &block, sizeof(Block));
}

} // namespace

void PictureColoursPass::Create(Context& context, Frames& frames, Bindless& bindless, Pipelines& pipelines, std::shared_ptr<TranslatedPrograms> programs) {
    static_assert(RECORDS == STEPS);
    this->m_context = &context;
    this->m_frames = &frames;
    this->m_bindless = &bindless;
    this->m_programs = std::move(programs);
    this->m_maker.Create(pipelines);
}

void PictureColoursPass::Destroy() {
    if (!this->m_context) {
        return;
    }

    this->m_maker.Destroy();
    vkDestroyDescriptorPool(this->m_context->m_device, this->m_pool, nullptr);
    this->m_context->DestroyBuffer(this->m_kept);

    for (Way& way : this->m_ways) {
        this->m_context->DestroyImage(way.target);
    }

    this->m_ways = {};
    this->m_pool = VK_NULL_HANDLE;
    this->m_set = VK_NULL_HANDLE;
    this->m_isMemoryRefused = false;
    this->m_nearestSampler = 0;
    this->m_written = {};
    this->m_programs.reset();
    this->m_context = nullptr;
}

void PictureColoursPass::Forget() {
    if (!this->m_context) {
        return;
    }

    for (Way& way : this->m_ways) {
        if (way.slot) {
            this->m_bindless->RemoveImage(way.slot);
        }

        if (way.target.handle) {
            this->m_frames->Retire(way.target);
        }

        way.isTargetRefused = false;
        way.slot = 0;
        way.picture = 0;
    }
}

uint32_t PictureColoursPass::Waiting() const {
    return this->m_maker.Waiting() + static_cast<uint32_t>(std::ranges::count_if(this->m_ways, &Way::isPending));
}

bool PictureColoursPass::FindPipeline(Step step, VkFormat format) {
    Way& way = this->m_ways[step];

    if (way.format != format) {
        way.format = format;
        way.pipeline = VK_NULL_HANDLE;
        way.isRefused = false;
    }

    if (way.pipeline || way.isRefused) {
        return way.pipeline != VK_NULL_HANDLE;
    }

    if (way.found.state == FoundPrograms::State::Later) {
        Modern::ProgramPair programs = WholePicture().programs;
        programs.pixel = step == STEP_HELP ? Modern::ProgramName{ "ffxcolorshift", HELPS, Modern::Stage::Pixel } : Modern::ProgramName{ "ffxcolorcorrection", ALL_CORRECTIONS, Modern::Stage::Pixel };
        way.found = FindPlayerPrograms(*this->m_programs, this->m_maker, programs, Modern::CallRecords::One);
        way.isPending = way.found.state == FoundPrograms::State::Later;
    }

    if (way.found.state != FoundPrograms::State::Ready) {
        return false;
    }

    PipelineDesc desc;
    desc.vertex = way.found.vertex;
    desc.pixel = way.found.pixel;
    desc.records = true;
    desc.SetTargets({ format, VK_FORMAT_UNDEFINED, VK_SAMPLE_COUNT_1_BIT });
    way.pipeline = this->m_maker.Get(desc, &way.isRefused);
    return way.pipeline != VK_NULL_HANDLE;
}

bool PictureColoursPass::MakeMemory() {
    if (this->m_set || this->m_isMemoryRefused) {
        return this->m_set != VK_NULL_HANDLE;
    }

    this->m_isMemoryRefused = true;
    this->m_kept = this->m_context->CreateBuffer(KEPT_BYTES, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, BufferMemory::Device, "Colours of the picture");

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
    const std::array<VkDescriptorBufferInfo, 2> buffers = { { { this->m_kept.handle, PIXEL_RECORDS_AT, RECORDS_BYTES }, { this->m_kept.handle, VERTEX_RECORDS_AT, RECORDS_BYTES } } };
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
    this->m_nearestSampler = this->m_bindless->Sampler({ .mag = VK_FILTER_NEAREST, .min = VK_FILTER_NEAREST });
    this->m_isMemoryRefused = false;
    return true;
}

bool PictureColoursPass::MakeTarget(Way& way, const Image& source) {
    if (way.target.handle && way.target.width == source.width && way.target.height == source.height && way.target.format == source.format) {
        return true;
    }

    if (way.target.handle) {
        this->m_frames->Retire(way.target);
    }

    if (way.isTargetRefused) {
        return false;
    }

    ImageDesc desc;
    desc.format = source.format;
    desc.width = source.width;
    desc.height = source.height;
    desc.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    desc.name = "Colours of the picture";
    way.target = this->m_context->CreateImage(desc);
    way.isTargetRefused = !way.target.handle;
    return !way.isTargetRefused;
}

bool PictureColoursPass::Read(Way& way, const Image& picture) {
    if (way.picture != picture.number) {
        if (way.slot) {
            this->m_bindless->RemoveImage(way.slot);
        }

        way.slot = this->m_bindless->AddImage(picture.view);
        way.picture = way.slot ? picture.number : 0;
    }

    return way.slot != 0;
}

bool PictureColoursPass::WriteRecords(const Image& source, const ColourCorrection& correction, const ColourHelp& help) {
    const Written wanted = { { this->m_ways[STEP_HELP].slot, this->m_ways[STEP_CORRECTION].slot }, correction, help };

    if (this->m_written == wanted) {
        return true;
    }

    // The submissions before this one may still read them.
    const VkCommandBuffer uploads = this->m_frames->Uploads();
    WaitForDraws(uploads);
    const std::span<std::byte> to = std::as_writable_bytes(CopyTo(*this->m_frames, uploads, this->m_kept, 0, static_cast<uint32_t>(KEPT_BYTES)));

    if (to.empty()) {
        return false;
    }

    std::ranges::fill(to, std::byte(0));
    const Modern::ResampleChoice choice = WholePicture();
    constexpr std::array<VkDeviceSize, STEPS> BLOCKS = { HELP_AT, CORRECTION_AT };
    bool isWritten = Modern::FillResampleVertex({ .picture = { source.width, source.height } }, to.subspan(VERTEX_AT, Modern::RESAMPLE_VERTEX_BYTES));

    for (uint32_t step = 0; step < STEPS; step++) {
        // The registers these records do not name have the same block, picture and sampler: register 1 has what the program reads.
        const Modern::ResampleBlocks blocks = { .vertex = this->m_kept.address + VERTEX_AT, .pixel = this->m_kept.address + BLOCKS[step] };
        const VkDeviceSize at = VkDeviceSize{ step } * Modern::RECORD_BYTES;
        isWritten &= Modern::FillResamplePixelRecord(choice, { wanted.slots[step], this->m_nearestSampler, this->m_nearestSampler }, blocks, to.subspan(PIXEL_RECORDS_AT + at, Modern::RECORD_BYTES));
        isWritten &= Modern::FillResampleVertexRecord(blocks, to.subspan(VERTEX_RECORDS_AT + at, Modern::RECORD_BYTES));
    }

    HelpBlock helpBlock = { .seen = {}, .strength = { help.strength } };

    for (size_t row = 0; row < helpBlock.seen.size(); row++) {
        std::copy_n(help.seen.begin() + static_cast<std::ptrdiff_t>(row * 3), 3, helpBlock.seen[row].begin());
    }

    Put(helpBlock, to, HELP_AT);
    Put(CorrectionBlock{ { correction.contrast, correction.brightness, correction.power } }, to, CORRECTION_AT);
    this->m_written = isWritten ? wanted : Written();
    return isWritten;
}

Image* PictureColoursPass::Draw(Image& source, const ColourCorrection& correction, const ColourHelp& help) {
    if (!this->m_context || !this->m_programs || !source.view || source.samples != VK_SAMPLE_COUNT_1_BIT) {
        return nullptr;
    }

    const std::array<bool, STEPS> isWanted = { help.ChangesPicture(), correction.ChangesPicture() };
    std::array<bool, STEPS> isDrawn = {};

    // Each step by itself: one that is not there yet, or never will be, leaves the other as it is.
    for (const Step step : { STEP_HELP, STEP_CORRECTION }) {
        isDrawn[step] = isWanted[step] && this->FindPipeline(step, source.format);

        if (!isWanted[step] && this->m_ways[step].target.handle) {
            this->m_frames->Retire(this->m_ways[step].target);
        }
    }

    if (std::ranges::none_of(isDrawn, std::identity()) || !this->MakeMemory()) {
        return nullptr;
    }

    Image* last = &source;

    for (const Step step : { STEP_HELP, STEP_CORRECTION }) {
        Way& way = this->m_ways[step];
        isDrawn[step] = isDrawn[step] && this->MakeTarget(way, source) && this->Read(way, *last);

        if (isDrawn[step]) {
            last = &way.target;
        }
    }

    if (last == &source) {
        return nullptr;
    }

    if (!this->WriteRecords(source, correction, help)) {
        return nullptr;
    }

    const VkCommandBuffer commands = this->m_frames->Commands();
    last = &source;

    for (const Step step : { STEP_HELP, STEP_CORRECTION }) {
        if (isDrawn[step]) {
            this->DrawStep(commands, step, *last);
            last = &this->m_ways[step].target;
        }
    }

    return last;
}

void PictureColoursPass::DrawStep(VkCommandBuffer commands, Step step, Image& source) {
    Way& way = this->m_ways[step];
    Image& target = way.target;
    Transition(commands, source, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    Transition(commands, target, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);

    // The triangle covers all of it.
    VkRenderingAttachmentInfo color = { VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO };
    color.imageView = target.targetViews[0];
    color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    color.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    VkRenderingInfo rendering = { VK_STRUCTURE_TYPE_RENDERING_INFO };
    rendering.renderArea.extent = { target.width, target.height };
    rendering.layerCount = 1;
    rendering.colorAttachmentCount = 1;
    rendering.pColorAttachments = &color;
    vkCmdBeginRendering(commands, &rendering);

    // Up is the other way than in the clip space of the programs.
    const VkViewport viewport = { 0.0f, static_cast<float>(target.height), static_cast<float>(target.width), -static_cast<float>(target.height), 0.0f, 1.0f };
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

    const uint32_t record = step;
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, way.pipeline);
    vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, this->m_bindless->RecordsLayout(), GXVK_RECORDS_SET, 1, &this->m_set, 0, nullptr);
    vkCmdPushConstants(commands, this->m_bindless->RecordsLayout(), Bindless::PUSH_STAGES, Modern::RECORD_NUMBER_PUSH_OFFSET, sizeof(record), &record);
    vkCmdDraw(commands, CORNERS, 1, 0, 0);
    vkCmdEndRendering(commands);
}

} // namespace GxVk
