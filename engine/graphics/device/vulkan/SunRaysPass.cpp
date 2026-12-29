#include "engine/graphics/device/vulkan/SunRaysPass.h"
#include <algorithm>
#include <cstddef>
#include <cstring>
#include <utility>
#include "engine/graphics/device/modern-programs/Layout.h"
#include "engine/graphics/device/vulkan/GroundMemory.h"
#include "engine/graphics/device/vulkan/TranslatedPrograms.h"
#include "engine/graphics/device/world-programs/GroundRecords.h"

namespace GxVk {

namespace {

namespace Modern = ModernPrograms;

/// The records of a view: the mask, the spreads and the glare.
constexpr uint32_t MOST_VIEW_RECORDS = 1 + Modern::MAX_SUN_RAY_SPREADS + 1;
/// Records of a stage: four views of a submission, and the one that stands for none.
constexpr uint32_t MOST_RECORDS = 4 * MOST_VIEW_RECORDS + 1;
constexpr VkDeviceSize STORAGE_ALIGNMENT = 256;
constexpr VkDeviceSize BLOCK_ALIGNMENT = 64;
/// Memory that was refused is asked for again this many submissions later, twice as many after each refusal, up to the last number.
constexpr uint64_t REFUSED_SUBMISSIONS = 60;
constexpr uint64_t MOST_REFUSED_SUBMISSIONS = 60 * 64;

constexpr VkDeviceSize Aligned(VkDeviceSize bytes, VkDeviceSize alignment) {
    return (bytes + alignment - 1) & ~(alignment - 1);
}

constexpr VkDeviceSize RECORDS_OF_STAGE = Aligned(MOST_RECORDS * Modern::RECORD_BYTES, STORAGE_ALIGNMENT);
/// Where the blocks of a view stand, one after the other, then zeros for what no program reads.
constexpr VkDeviceSize MASK_AT = Aligned(Modern::SUN_RAY_CORNERS_BYTES, BLOCK_ALIGNMENT);
constexpr VkDeviceSize SPREAD_AT = MASK_AT + Aligned(Modern::SUN_RAY_MASK_BYTES, BLOCK_ALIGNMENT);
constexpr VkDeviceSize FACTORS_AT = SPREAD_AT + Aligned(Modern::SUN_RAY_SPREAD_BYTES, BLOCK_ALIGNMENT);
constexpr VkDeviceSize GLARE_AT = FACTORS_AT + Aligned(Modern::SUN_RAY_FACTORS_BYTES, BLOCK_ALIGNMENT);
constexpr VkDeviceSize ZEROS_AT = GLARE_AT + Aligned(Modern::SUN_GLARE_VERTEX_BYTES, BLOCK_ALIGNMENT);
constexpr VkDeviceSize BLOCKS_BYTES = ZEROS_AT + Modern::SUN_RAY_ZERO_BYTES;

static_assert(Modern::RECORDS_SET == GXVK_RECORDS_SET && Modern::RECORDS_BINDING == GXVK_PIXEL_RECORDS_BINDING && Modern::VERTEX_RECORDS_BINDING == GXVK_VERTEX_RECORDS_BINDING);

VkFormat FormatOf(Modern::PictureFormat format) {
    return format == Modern::PictureFormat::R8 ? VK_FORMAT_R8_UNORM : format == Modern::PictureFormat::R16Float ? VK_FORMAT_R16_SFLOAT : VK_FORMAT_UNDEFINED;
}

/// A choice with rays, for the names of its programs: the sun in the middle of a picture.
Modern::SunRayChoice AnyChoice(const Modern::SunRaySettings& settings) {
    Modern::Frame frame;
    frame.groundToView = {};
    frame.groundToView.m[0] = frame.groundToView.m[5] = frame.groundToView.m[10] = frame.groundToView.m[15] = 1.0f;
    frame.viewToClip = {};
    frame.viewToClip.m[11] = 1.0f;
    return Modern::ChooseSunRays(settings, {}, frame, { 0.0f, 0.0f, 1.0f });
}

} // namespace

void SunRaysPass::Refusal::Add(uint64_t submission) {
    this->submissions = this->in ? std::min(this->submissions * 2, MOST_REFUSED_SUBMISSIONS) : REFUSED_SUBMISSIONS;
    this->in = submission;
}

void SunRaysPass::Create(Context& context, Frames& frames, Bindless& bindless, Pipelines& pipelines, std::shared_ptr<TranslatedPrograms> programs) {
    this->m_context = &context;
    this->m_frames = &frames;
    this->m_bindless = &bindless;
    this->m_programs = std::move(programs);
    this->m_maker.Create(pipelines);
}

void SunRaysPass::Destroy() {
    if (!this->m_context) {
        return;
    }

    this->m_maker.Destroy();
    this->m_made.clear();

    // The slots go with the device.
    for (Picture& picture : this->m_pictures) {
        this->m_context->DestroyImage(picture.image);
        picture = {};
    }

    this->m_context->DestroyBuffer(this->m_records);
    // A null one is nothing to destroy.
    vkDestroyDescriptorPool(this->m_context->m_device, this->m_pool, nullptr);
    this->m_records = {};
    this->m_pool = VK_NULL_HANDLE;
    this->m_set = VK_NULL_HANDLE;
    this->m_submission = 0;
    this->m_choice = {};
    this->m_corners = {};
    this->m_refused = {};
    this->m_largeRefused = {};
    this->m_isUsed = false;
    this->m_lastUsed.reset();
    this->m_programs.reset();
    this->m_context = nullptr;
}

void SunRaysPass::Release(Picture& picture) {
    if (picture.slot) {
        this->m_bindless->RemoveImage(picture.slot);
    }

    if (picture.image.handle) {
        this->m_frames->Retire(picture.image);
    }

    picture = {};
}

void SunRaysPass::Leave() {
    if (this->m_context) {
        std::ranges::for_each(this->m_pictures, [this](Picture& picture) { this->Release(picture); });
        this->m_isUsed = false;
        this->m_lastUsed.reset();
    }
}

void SunRaysPass::Update(std::chrono::steady_clock::time_point now) {
    if (this->m_isUsed) {
        this->m_isUsed = false;
        this->m_lastUsed = now;
    } else if (this->m_lastUsed && now - *this->m_lastUsed > KEPT_FOR) {
        this->Leave();
    }
}

uint64_t SunRaysPass::Bytes() const {
    uint64_t bytes = 0;

    for (const Picture& picture : this->m_pictures) {
        bytes += static_cast<uint64_t>(picture.image.width) * picture.image.height * (picture.image.format == VK_FORMAT_R8_UNORM ? 1 : 2);
    }

    return bytes;
}

SunRaysPass::Made SunRaysPass::FindPipeline(const Modern::ProgramPair& names, const TargetFormats& targets, bool isGlare) {
    auto made = std::ranges::find_if(this->m_made, [&](const Made& one) { return one.names == names && one.targets == targets; });

    if (made == this->m_made.end()) {
        this->m_made.push_back({ names, targets });
        made = this->m_made.end() - 1;
    }

    if (made->pipeline || made->isRefused) {
        return *made;
    }

    if (made->found.state == FoundPrograms::State::Later) {
        made->found = FindPlayerPrograms(*this->m_programs, this->m_maker, names, Modern::CallRecords::One);
        made->isRefused = made->found.state == FoundPrograms::State::Never;
    }

    if (made->found.state != FoundPrograms::State::Ready) {
        return *made;
    }

    PipelineDesc desc;
    desc.vertex = made->found.vertex;
    desc.pixel = made->found.pixel;
    desc.records = true;
    desc.SetTargets(targets);

    if (isGlare) {
        desc.attributeCount = 3;
        desc.attributes[0] = { 0, 0, offsetof(SunGlareCorner, place), VK_FORMAT_R32G32B32_SFLOAT };
        desc.attributes[1] = { 1, 0, offsetof(SunGlareCorner, colour), VK_FORMAT_R32G32B32A32_SFLOAT };
        desc.attributes[2] = { 2, 0, offsetof(SunGlareCorner, texel), VK_FORMAT_R32G32_SFLOAT };
        // SunRayValues::added.
        desc.blend = true;
        desc.source = VK_BLEND_FACTOR_SRC_ALPHA;
        desc.destination = VK_BLEND_FACTOR_ONE;
        // The alpha that is there is kept.
        desc.writeMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT;
    }

    made->pipeline = this->m_maker.Get(desc, &made->isRefused);
    return *made;
}

SunRaysPass::State SunRaysPass::FindAll(const Modern::SunRayChoice& choice, VkFormat format, const TargetFormats& targets, std::array<VkPipeline, KINDS>& pipelines) {
    if (!this->m_context || !this->m_programs || choice.glareDraw != Modern::SunGlareDraw::WithRays || format == VK_FORMAT_UNDEFINED) {
        return State::Never;
    }

    const TargetFormats small = { format };
    // All are asked for before one is looked at.
    const std::array<Made, KINDS> made = { this->FindPipeline(choice.mask, small, false), this->FindPipeline(choice.spread, small, false), this->FindPipeline(choice.glare, targets, true) };
    std::ranges::transform(made, pipelines.begin(), &Made::pipeline);

    if (std::ranges::any_of(made, &Made::isRefused)) {
        return State::Never;
    }

    return std::ranges::all_of(pipelines, [](VkPipeline pipeline) { return pipeline != VK_NULL_HANDLE; }) ? State::Ready : State::Loading;
}

SunRaysPass::State SunRaysPass::Find(const Modern::SunRaySettings& settings, const TargetFormats& targets) {
    std::array<VkPipeline, KINDS> pipelines;
    const State state = this->FindAll(AnyChoice(settings), FormatOf(Modern::SunRayValues().format), targets, pipelines);
    return state == State::Ready && this->m_refused.Holds(this->m_frames->Current()) ? State::Loading : state;
}

bool SunRaysPass::MakeRecords() {
    if (this->m_set) {
        return true;
    }

    const VkDevice device = this->m_context->m_device;

    if (!this->m_records.handle) {
        this->m_records = this->m_context->CreateBuffer(2 * RECORDS_OF_STAGE, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, BufferMemory::Device, "Sun ray records");

        if (!this->m_records.handle) {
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
    return true;
}

bool SunRaysPass::MakePictures(const Modern::SunRayPictures& wanted) {
    ImageDesc desc;
    desc.format = FormatOf(wanted.format);
    desc.width = wanted.width;
    desc.height = wanted.height;
    // The last is for the tests, which read them back.
    desc.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    desc.name = "Sun rays";

    if (std::ranges::all_of(this->m_pictures, [&](const Picture& picture) { return picture.slot && picture.image.format == desc.format && picture.image.width == desc.width && picture.image.height == desc.height; })) {
        return true;
    }

    // On a full card they would be in the memory of the system: slower than it is worth.
    const VideoMemoryUse use = this->m_context->VideoMemoryInUse();

    if (use.budget && use.used + wanted.bytes > use.budget) {
        return false;
    }

    // Those there are stay until all of these are there: a refusal leaves something to draw with.
    decltype(this->m_pictures) made;
    bool isMade = true;

    for (Picture& picture : made) {
        if (isMade) {
            picture.image = this->m_context->CreateImage(desc);
            picture.slot = picture.image.handle ? this->m_bindless->AddImage(picture.image.view) : 0;
            isMade = picture.slot != 0;
        }
    }

    if (isMade) {
        std::swap(made, this->m_pictures);
    }

    // What was drawn with the former ones keeps them until its submission has run.
    std::ranges::for_each(made, [this](Picture& picture) { this->Release(picture); });
    return isMade;
}

bool SunRaysPass::MakeMemory(const SunRaysView& view, const SunRaysPicture& picture) {
    const uint64_t now = this->m_frames->Current();

    if (this->m_refused.Holds(now)) {
        return false;
    }

    if (view.values.scale != this->m_askedScale) {
        this->m_askedScale = view.values.scale;
        this->m_largeRefused = {};
    }

    if (!this->m_largeRefused.Holds(now)) {
        this->m_scale = this->m_askedScale;
    }

    Modern::SunRayValues values = view.values;
    values.scale = this->m_scale;
    const auto make = [&] { return this->MakePictures(Modern::DescribeSunRayPictures(view.settings, {}, picture.width, picture.height, values)); };
    // The records first: without them the pictures would be of no use.
    bool isMade = this->MakeRecords();

    if (isMade) {
        isMade = make();

        while (!isMade && values.scale < Modern::PictureScale::Quarter) {
            values.scale = values.scale == Modern::PictureScale::Screen ? Modern::PictureScale::Half : Modern::PictureScale::Quarter;
            isMade = make();
        }
    }

    if (!isMade) {
        this->Leave();
        this->m_refused.Add(now);
        return false;
    }

    if (values.scale != this->m_scale) {
        this->m_scale = values.scale;
        this->m_largeRefused.Add(now);
    } else if (this->m_scale == this->m_askedScale) {
        this->m_largeRefused = {};
    }

    this->m_refused = {};
    return true;
}

bool SunRaysPass::Prepare(const SunRaysView& view, const SunRaysPicture& picture) {
    const Modern::SunRayPictures wanted = Modern::DescribeSunRayPictures(view.settings, {}, picture.width, picture.height, view.values);

    if (!wanted.width || !picture.depth.slot || !picture.texture || this->FindAll(view.choice, FormatOf(wanted.format), picture.targets, this->m_pipelines) != State::Ready) {
        return false;
    }

    if (!this->MakeMemory(view, picture)) {
        return false;
    }

    this->m_isUsed = true;
    this->m_choice = view.choice;
    this->m_depth = picture.depth;
    return this->Fill(view, picture);
}

bool SunRaysPass::Fill(const SunRaysView& view, const SunRaysPicture& picture) {
    const bool isNew = this->m_submission != this->m_frames->Current();

    if (isNew) {
        this->m_submission = this->m_frames->Current();
        this->m_nextRecord = 1;
    }

    const uint32_t steps = this->m_choice.stepCount;
    const uint32_t count = steps + 1;

    if (this->m_nextRecord + count > MOST_RECORDS) {
        return false;
    }

    const Slice blocks = this->m_frames->Upload(BLOCKS_BYTES, BLOCK_ALIGNMENT);
    this->m_corners = this->m_frames->Upload(sizeof(view.corners), sizeof(uint32_t));

    if (!blocks.data || !this->m_corners.data) {
        return false;
    }

    if (isNew) {
        WaitForDraws(this->m_frames->Uploads());
    }

    memcpy(this->m_corners.data, view.corners.data(), sizeof(view.corners));
    const VkDeviceSize recordsAt = this->m_nextRecord * Modern::RECORD_BYTES;
    const uint32_t recordBytes = count * static_cast<uint32_t>(Modern::RECORD_BYTES);
    const std::span<uint8_t> pixelRecords = CopyTo(*this->m_frames, this->m_frames->Uploads(), this->m_records, recordsAt, recordBytes);
    const std::span<uint8_t> vertexRecords = CopyTo(*this->m_frames, this->m_frames->Uploads(), this->m_records, RECORDS_OF_STAGE + recordsAt, recordBytes);

    if (pixelRecords.empty() || vertexRecords.empty()) {
        return false;
    }

    const std::span<std::byte> to = std::as_writable_bytes(std::span(blocks.data, BLOCKS_BYTES));
    std::ranges::fill(to.subspan(ZEROS_AT, Modern::SUN_RAY_ZERO_BYTES), std::byte(0));
    bool isFilled = Modern::FillSunRayCorners(to.first(Modern::SUN_RAY_CORNERS_BYTES)) && Modern::FillSunRayMask(view.values, to.subspan(MASK_AT, Modern::SUN_RAY_MASK_BYTES))
        && Modern::FillSunRaySpread(this->m_choice, view.values, to.subspan(SPREAD_AT, Modern::SUN_RAY_SPREAD_BYTES)) && Modern::FillSunRayFactors(view.values, to.subspan(FACTORS_AT, Modern::SUN_RAY_FACTORS_BYTES))
        && Modern::FillSunGlareVertex(view.toClip, to.subspan(GLARE_AT, Modern::SUN_GLARE_VERTEX_BYTES));
    Modern::SunRayBlocks places;
    places.corners = blocks.address;
    places.mask = blocks.address + MASK_AT;
    places.spread = blocks.address + SPREAD_AT;
    places.factors = blocks.address + FACTORS_AT;
    places.glareVertex = blocks.address + GLARE_AT;
    places.zeros = blocks.address + ZEROS_AT;
    Modern::SceneFrame frame;
    frame.black = Bindless::BLACK_SLOT;
    frame.nearestSampler = picture.depth.sampler;
    frame.frame.clampSampler = picture.clampSampler;

    for (uint32_t i = 0; i < count; i++) {
        const std::span<std::byte> pixel = std::as_writable_bytes(pixelRecords.subspan(i * Modern::RECORD_BYTES, Modern::RECORD_BYTES));
        const std::span<std::byte> vertex = std::as_writable_bytes(vertexRecords.subspan(i * Modern::RECORD_BYTES, Modern::RECORD_BYTES));

        if (i < steps) {
            const Modern::SunRayPicture reads = this->m_choice.steps[i].reads;
            isFilled &= Modern::FillSunRayPixelRecord(frame, i, reads == Modern::SunRayPicture::ViewDepth ? picture.depth.slot : this->At(reads).slot, places, pixel) && Modern::FillSunRayVertexRecord(places, vertex);
        } else {
            isFilled &= Modern::FillSunGlarePixelRecord(frame, { picture.texture, picture.textureSampler, this->At(this->m_choice.Result()).slot }, places, pixel) && Modern::FillSunGlareVertexRecord(places, vertex);
        }
    }

    this->m_firstRecord = this->m_nextRecord;
    this->m_nextRecord += count;
    return isFilled;
}

void SunRaysPass::PushRecord(VkCommandBuffer commands, uint32_t record) const {
    vkCmdPushConstants(commands, this->m_bindless->RecordsLayout(), Bindless::PUSH_STAGES, Modern::RECORD_NUMBER_PUSH_OFFSET, sizeof(record), &record);
}

void SunRaysPass::DrawSteps(VkCommandBuffer commands) {
    if (this->m_depth.image) {
        Transition(commands, *this->m_depth.image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    }

    const Image& size = this->m_pictures[0].image;
    const VkExtent2D extent = { size.width, size.height };
    const float width = static_cast<float>(extent.width);
    const float height = static_cast<float>(extent.height);
    // Clip space with y up, over a picture whose first line is its top.
    const VkViewport viewport = { 0.0f, height, width, -height, 0.0f, 1.0f };
    const VkRect2D scissor = { {}, extent };
    const float blend[4] = {};
    vkCmdSetViewport(commands, 0, 1, &viewport);
    vkCmdSetScissor(commands, 0, 1, &scissor);
    vkCmdSetCullMode(commands, VK_CULL_MODE_NONE);
    vkCmdSetPrimitiveTopology(commands, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST);
    vkCmdSetDepthTestEnable(commands, VK_FALSE);
    vkCmdSetDepthWriteEnable(commands, VK_FALSE);
    vkCmdSetDepthCompareOp(commands, VK_COMPARE_OP_ALWAYS);
    vkCmdSetDepthBiasEnable(commands, VK_FALSE);
    vkCmdSetDepthBias(commands, 0.0f, 0.0f, 0.0f);
    vkCmdSetBlendConstants(commands, blend);
    vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, this->m_bindless->RecordsLayout(), GXVK_RECORDS_SET, 1, &this->m_set, 0, nullptr);

    for (uint32_t step = 0; step < this->m_choice.stepCount; step++) {
        Image& target = this->At(this->m_choice.steps[step].writes).image;
        Transition(commands, target, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
        VkRenderingAttachmentInfo colour = { VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO };
        colour.imageView = target.targetViews[0];
        colour.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        colour.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        colour.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        VkRenderingInfo rendering = { VK_STRUCTURE_TYPE_RENDERING_INFO };
        rendering.renderArea.extent = extent;
        rendering.layerCount = 1;
        rendering.colorAttachmentCount = 1;
        rendering.pColorAttachments = &colour;
        vkCmdBeginRendering(commands, &rendering);
        vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, this->m_pipelines[step ? 1 : 0]);
        this->PushRecord(commands, this->m_firstRecord + step);
        vkCmdDraw(commands, 3, 1, 0, 0);
        vkCmdEndRendering(commands);
        Transition(commands, target, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    }
}

void SunRaysPass::DrawGlare(VkCommandBuffer commands, const VkViewport& viewport) {
    // The same pixels, with clip space as the programs have it: they find the place in the picture of the rays from it.
    const VkViewport turned = { viewport.x, viewport.y + viewport.height, viewport.width, -viewport.height, viewport.minDepth, viewport.maxDepth };
    constexpr VkDeviceSize STRIDE = sizeof(SunGlareCorner);
    vkCmdSetViewport(commands, 0, 1, &turned);
    vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, this->m_bindless->RecordsLayout(), GXVK_RECORDS_SET, 1, &this->m_set, 0, nullptr);
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, this->m_pipelines[2]);
    vkCmdBindVertexBuffers2(commands, 0, 1, &this->m_corners.buffer, &this->m_corners.offset, nullptr, &STRIDE);
    this->PushRecord(commands, this->m_firstRecord + this->m_choice.stepCount);
    vkCmdDraw(commands, static_cast<uint32_t>(std::tuple_size_v<decltype(SunRaysView::corners)>), 1, 0, 0);
}

} // namespace GxVk
