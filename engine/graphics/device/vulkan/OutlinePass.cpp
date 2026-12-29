#include "engine/graphics/device/vulkan/OutlinePass.h"
#include <algorithm>
#include <cstddef>
#include <cstring>
#include <utility>
#include "engine/graphics/device/modern-programs/Layout.h"
#include "engine/graphics/device/vulkan/GroundMemory.h"
#include "engine/graphics/device/vulkan/TranslatedPrograms.h"
#include "engine/graphics/device/world-programs/GroundRecords.h"
#include "engine/math/C44Matrix.h"

namespace GxVk {

namespace {

namespace Modern = ModernPrograms;
using Modern::Stage;
using Row = std::array<float, 4>;

constexpr VkFormat NUMBER_FORMAT = VK_FORMAT_R8_UNORM;
constexpr VkFormat SPREAD_FORMAT = VK_FORMAT_R16_UNORM;

/// Records of a stage: the draws of the fill, three steps for each way there is, and the one that stands for none.
constexpr uint32_t STEPS = 3;
constexpr uint32_t WAYS = 2;
constexpr uint32_t MOST_RECORDS = OutlinePass::MOST_DRAWS + WAYS * STEPS + 1;
constexpr VkDeviceSize STORAGE_ALIGNMENT = 256;
constexpr VkDeviceSize BLOCK_ALIGNMENT = 64;
constexpr VkDeviceSize RECORDS_OF_STAGE = (MOST_RECORDS * Modern::RECORD_BYTES + STORAGE_ALIGNMENT - 1) & ~(STORAGE_ALIGNMENT - 1);
/// Memory that was refused is asked for again this many submissions later.
constexpr uint64_t REFUSED_SUBMISSIONS = 120;

/// The numbers of a thing go to MAX_OUTLINES. This bit beside one says that nothing hides its line.
constexpr uint32_t OVER_ALL = 64;
constexpr float NUMBERS = 255.0f;

/// The blocks the programs read: of the vertex programs, the bones of a fill or the places of a step, then the projection; of the pixel
/// programs, all they have.
constexpr uint32_t OWN_REGISTER = 1;
constexpr uint32_t PROJECTION_REGISTER = 4;
/// The first slot shows white.
constexpr uint32_t WHITE_SLOT = 0;
/// Rows of a matrix without its last column, before the bones and for each of them.
constexpr uint32_t BONE_ROWS = 3;
/// Before the colours of the lines.
constexpr uint32_t LINE_ROWS = 5;

/// How far a surface may be from its own depth in the world, which other programs wrote, in steps of the depth and by its slope.
constexpr float DEPTH_SLACK = 8.0f;
constexpr float SLOPE_SLACK = 1.0f;

/** A corner of the triangle that covers a picture. */
struct Corner {
    float place[3];
    /// The way of the view, which only another program of the file reads.
    float unread[3];
};

constexpr std::array<Corner, 3> CORNERS = { { { { -1.0f, -1.0f, 0.0f }, {} }, { { 3.0f, -1.0f, 0.0f }, {} }, { { -1.0f, 3.0f, 0.0f }, {} } } };

/// What is the same for all draws of a submission, in this order, each row 16 bytes.
struct SharedBlocks {
    /// Of the clip space, for the vertices of the fill.
    std::array<Row, 4> projection;
    /// Where the corners go, and three times where they are in a picture.
    std::array<Row, 4> places;
    /// The step of a pixel in the pictures, and none at all.
    Row step;
    Row noStep;
};

/// One for each way.
struct LineBlock {
    std::array<Row, LINE_ROWS> head;
    std::array<Row, MAX_OUTLINES> colours;
};

/** The words of a record, by the registers of its program. */
class Record {
    public:
    explicit Record(std::span<uint8_t> bytes) : m_bytes(bytes) { std::ranges::fill(bytes, uint8_t(0)); }

    void Block(uint32_t number, VkDeviceAddress address) { this->Write(number * sizeof(uint64_t), static_cast<uint64_t>(address)); }
    void Image(uint32_t number, uint32_t slot) { this->Write(FIRST_IMAGE_BYTE + number * sizeof(uint32_t), slot); }
    void Sampler(uint32_t number, uint32_t slot) { this->Write(FIRST_SAMPLER_BYTE + number * sizeof(uint32_t), slot); }

    private:
    /// The words of Layout.h are counted after the addresses of the blocks.
    static constexpr size_t FIRST_IMAGE_BYTE = Modern::RECORD_BLOCK_ADDRESSES * sizeof(uint64_t) + Modern::RECORD_FIRST_IMAGE_WORD * sizeof(uint32_t);
    static constexpr size_t FIRST_SAMPLER_BYTE = Modern::RECORD_BLOCK_ADDRESSES * sizeof(uint64_t) + Modern::RECORD_FIRST_SAMPLER_WORD * sizeof(uint32_t);

    template <typename Value>
    void Write(size_t at, Value value) {
        memcpy(this->m_bytes.data() + at, &value, sizeof(value));
    }

    std::span<uint8_t> m_bytes;
};

std::array<Row, BONE_ROWS> RowsOf(const C44Matrix& matrix) {
    return { { { matrix.a0, matrix.b0, matrix.c0, matrix.d0 }, { matrix.a1, matrix.b1, matrix.c1, matrix.d1 }, { matrix.a2, matrix.b2, matrix.c2, matrix.d2 } } };
}

std::array<Row, 4> RowsOf(const Modern::Matrix& matrix) {
    std::array<Row, 4> rows;

    for (size_t row = 0; row < rows.size(); row++) {
        rows[row] = { matrix.m[row], matrix.m[4 + row], matrix.m[8 + row], matrix.m[12 + row] };
    }

    return rows;
}

void ReadIn(VkCommandBuffer commands, Image& image) {
    Transition(commands, image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
}

void DrawIn(VkCommandBuffer commands, Image& image) {
    Transition(commands, image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
}

void TestWith(VkCommandBuffer commands, Image& depth) {
    Transition(commands, depth, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
        VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
}

bool Asks(const OutlineView& view, OutlineWay way) {
    return std::ranges::any_of(view.things.first(std::min<size_t>(view.things.size(), MAX_OUTLINES)), [way](const OutlineThing& thing) { return thing.way == way && thing.partCount && thing.strength > 0.0f; });
}

} // namespace

void OutlinePass::Create(Context& context, Frames& frames, Bindless& bindless, Pipelines& pipelines, std::shared_ptr<TranslatedPrograms> programs) {
    this->m_context = &context;
    this->m_frames = &frames;
    this->m_bindless = &bindless;
    this->m_programs = std::move(programs);
    this->m_maker.Create(pipelines);
}

void OutlinePass::Destroy() {
    if (!this->m_context) {
        return;
    }

    this->m_maker.Destroy();
    this->m_made = {};

    // The slots go with the device.
    for (Picture* const picture : { &this->m_numbers, &this->m_across, &this->m_down }) {
        this->m_context->DestroyImage(picture->image);
        *picture = {};
    }

    this->m_context->DestroyImage(this->m_oneSample);
    this->m_context->DestroyBuffer(this->m_records);
    // A null one is nothing to destroy.
    vkDestroyDescriptorPool(this->m_context->m_device, this->m_pool, nullptr);
    this->m_oneSample = {};
    this->m_records = {};
    this->m_pool = VK_NULL_HANDLE;
    this->m_set = VK_NULL_HANDLE;
    this->m_submission = 0;
    this->m_layers.clear();
    this->m_items.clear();
    this->m_corners = {};
    this->m_refusedIn = 0;
    this->m_isUsed = false;
    this->m_lastUsed.reset();
    this->m_programs.reset();
    this->m_context = nullptr;
}

void OutlinePass::Release(Picture& picture) {
    if (picture.slot) {
        this->m_bindless->RemoveImage(picture.slot);
    }

    if (picture.image.handle) {
        this->m_frames->Retire(picture.image);
    }

    picture = {};
}

void OutlinePass::Leave() {
    if (!this->m_context) {
        return;
    }

    this->Release(this->m_numbers);
    this->Release(this->m_across);
    this->Release(this->m_down);

    if (this->m_oneSample.handle) {
        this->m_frames->Retire(this->m_oneSample);
        this->m_oneSample = {};
    }

    this->m_isUsed = false;
    this->m_lastUsed.reset();
}

void OutlinePass::Update(std::chrono::steady_clock::time_point now) {
    if (this->m_isUsed) {
        this->m_isUsed = false;
        this->m_lastUsed = now;
    } else if (this->m_lastUsed && now - *this->m_lastUsed > KEPT_FOR) {
        this->Leave();
    }
}

uint64_t OutlinePass::Bytes() const {
    const auto pixels = [](const Image& image) { return static_cast<uint64_t>(image.width) * image.height; };
    return pixels(this->m_numbers.image) + 2 * pixels(this->m_across.image) + 2 * pixels(this->m_down.image) + 4 * pixels(this->m_oneSample);
}

VkPipeline OutlinePass::FindPipeline(Kind kind, const TargetFormats& targets) {
    // The programs of the fill are those for one model alone, by how many bones a vertex follows and whether a texture is read.
    constexpr Modern::ProgramName PLACES = { "outline_apply_ss", 0, Stage::Vertex };
    static constexpr std::array<Modern::ProgramPair, KINDS> PROGRAMS = { {
        { { "outline_fill", 2, Stage::Vertex }, { "outline_fill", 0, Stage::Pixel } },
        { { "outline_fill", 4, Stage::Vertex }, { "outline_fill", 0, Stage::Pixel } },
        { { "outline_fill", 8, Stage::Vertex }, { "outline_fill", 5, Stage::Pixel } },
        { { "outline_fill", 10, Stage::Vertex }, { "outline_fill", 5, Stage::Pixel } },
        { PLACES, { "outline_horzblur", 0, Stage::Pixel } },
        { PLACES, { "outline_vertblur", 0, Stage::Pixel } },
        { PLACES, { "outline_horzblur", 1, Stage::Pixel } },
        { PLACES, { "outline_vertblur", 1, Stage::Pixel } },
        { PLACES, { "outline_apply", 0, Stage::Pixel } },
    } };
    Made& made = this->m_made[kind];

    if (made.targets != targets) {
        made.targets = targets;
        made.pipeline = VK_NULL_HANDLE;
        made.isRefused = false;
    }

    if (made.pipeline || made.isRefused) {
        return made.pipeline;
    }

    if (made.found.state == FoundPrograms::State::Later) {
        made.found = FindPlayerPrograms(*this->m_programs, this->m_maker, PROGRAMS[kind], Modern::CallRecords::One);
    }

    if (made.found.state != FoundPrograms::State::Ready) {
        return VK_NULL_HANDLE;
    }

    PipelineDesc desc;
    desc.vertex = made.found.vertex;
    desc.pixel = made.found.pixel;
    desc.records = true;
    desc.SetTargets(targets);

    if (kind < ACROSS) {
        // GxVBF_PBNT2: the place, four weights, four bones, and the first place in a texture after the normal.
        desc.attributeCount = 4;
        desc.attributes[0] = { 0, 0, 0, VK_FORMAT_R32G32B32_SFLOAT };
        desc.attributes[1] = { 1, 0, 12, VK_FORMAT_R8G8B8A8_UNORM };
        desc.attributes[2] = { 2, 0, 16, VK_FORMAT_R8G8B8A8_UINT };
        desc.attributes[3] = { 3, 0, 32, VK_FORMAT_R32G32_SFLOAT };
    } else {
        desc.attributeCount = 2;
        desc.attributes[0] = { 0, 0, offsetof(Corner, place), VK_FORMAT_R32G32B32_SFLOAT };
        desc.attributes[1] = { 1, 0, offsetof(Corner, unread), VK_FORMAT_R32G32B32_SFLOAT };
    }

    if (kind == LINES) {
        desc.blend = true;
        desc.source = VK_BLEND_FACTOR_SRC_ALPHA;
        desc.destination = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        // The alpha that is there is kept.
        desc.writeMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT;
    }

    made.pipeline = this->m_maker.Get(desc, &made.isRefused);
    return made.pipeline;
}

OutlinePass::Kind OutlinePass::FillOf(const OutlineItem& item) {
    return item.cutOut ? (item.blendsBones ? FILL_CUT_OUT : FILL_CUT_OUT_ONE_BONE) : (item.blendsBones ? FILL : FILL_ONE_BONE);
}

bool OutlinePass::FindAll(const OutlineView& view, std::span<const OutlineItem> items, const OutlinePicture& picture) {
    const TargetFormats numbers = { NUMBER_FORMAT, picture.depth->format };
    const TargetFormats spread = { SPREAD_FORMAT };
    const bool sorts = view.sortsByDepth && picture.distance;
    std::array<bool, KINDS> wanted = {};
    wanted[LINES] = true;
    wanted[ACROSS_BY_DISTANCE] = wanted[DOWN_BY_DISTANCE] = sorts && Asks(view, OutlineWay::Around);
    // A shape is not spread: nothing of it meets anything.
    wanted[ACROSS] = wanted[DOWN] = !sorts || Asks(view, OutlineWay::HiddenShape);

    for (const OutlineItem& item : items) {
        wanted[FillOf(item)] = true;
    }

    bool isReady = true;
    this->m_isPending = false;

    // All are asked for before one is missed.
    for (uint32_t kind = 0; kind < KINDS; kind++) {
        this->m_pipelines[kind] = wanted[kind] ? this->FindPipeline(static_cast<Kind>(kind), kind == LINES ? picture.targets : kind < ACROSS ? numbers : spread) : VK_NULL_HANDLE;
        isReady &= !wanted[kind] || this->m_pipelines[kind] || kind < ACROSS;
        this->m_isPending |= wanted[kind] && this->m_made[kind].found.state == FoundPrograms::State::Later;
    }

    return isReady;
}

bool OutlinePass::MakeRecords() {
    if (this->m_set) {
        return true;
    }

    const VkDevice device = this->m_context->m_device;

    if (!this->m_records.handle) {
        this->m_records = this->m_context->CreateBuffer(2 * RECORDS_OF_STAGE, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, BufferMemory::Device, "Outline records");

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
    const std::array<VkDescriptorBufferInfo, 2> buffers = { { { this->m_records.handle, 0, RECORDS_OF_STAGE }, { this->m_records.handle, RECORDS_OF_STAGE, RECORDS_OF_STAGE } } };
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

    vkUpdateDescriptorSets(device, static_cast<uint32_t>(writes.size()), writes.data(), 0, nullptr);
    this->m_nearestSampler = this->m_bindless->Sampler({ .mag = VK_FILTER_NEAREST, .min = VK_FILTER_NEAREST });
    return true;
}

bool OutlinePass::MakePicture(Picture& picture, VkFormat format, uint32_t width, uint32_t height, const char* name) {
    if (picture.slot && picture.image.width == width && picture.image.height == height) {
        return true;
    }

    this->Release(picture);
    ImageDesc desc;
    desc.format = format;
    desc.width = width;
    desc.height = height;
    desc.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    desc.name = name;
    picture.image = this->m_context->CreateImage(desc);
    picture.slot = picture.image.handle ? this->m_bindless->AddImage(picture.image.view) : 0;
    return picture.slot != 0;
}

bool OutlinePass::MakeMemory(const OutlinePicture& picture) {
    const uint64_t now = this->m_frames->Current();

    if (this->m_refusedIn && now < this->m_refusedIn + REFUSED_SUBMISSIONS) {
        return false;
    }

    const Image& depth = *picture.depth;
    bool isMade = this->MakeRecords() && this->MakePicture(this->m_numbers, NUMBER_FORMAT, depth.width, depth.height, "Outline numbers") && this->MakePicture(this->m_across, SPREAD_FORMAT, picture.width, picture.height, "Outline spread across")
        && this->MakePicture(this->m_down, SPREAD_FORMAT, picture.width, picture.height, "Outline spread down");
    this->m_hasManySamples = depth.samples != VK_SAMPLE_COUNT_1_BIT;

    if (this->m_oneSample.handle && (!this->m_hasManySamples || this->m_oneSample.width != depth.width || this->m_oneSample.height != depth.height)) {
        this->m_frames->Retire(this->m_oneSample);
        this->m_oneSample = {};
    }

    if (isMade && this->m_hasManySamples && !this->m_oneSample.handle) {
        ImageDesc desc;
        desc.format = depth.format;
        desc.width = depth.width;
        desc.height = depth.height;
        desc.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
        desc.name = "Outline depth";
        this->m_oneSample = this->m_context->CreateImage(desc);
        // The farthest one: where another thing takes a part of a pixel alone, this one is still seen in it.
        VkPhysicalDeviceDepthStencilResolveProperties resolves = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DEPTH_STENCIL_RESOLVE_PROPERTIES };
        VkPhysicalDeviceProperties2 properties = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &resolves };
        vkGetPhysicalDeviceProperties2(this->m_context->m_physicalDevice, &properties);
        this->m_sampleTaken = resolves.supportedDepthResolveModes & VK_RESOLVE_MODE_MAX_BIT ? VK_RESOLVE_MODE_MAX_BIT : VK_RESOLVE_MODE_SAMPLE_ZERO_BIT;
        isMade = this->m_oneSample.handle != VK_NULL_HANDLE;
    }

    this->m_refusedIn = isMade ? 0 : now;

    if (!isMade) {
        this->Leave();
    }

    return isMade;
}

uint32_t OutlinePass::Prepare(const OutlineView& view, std::span<const OutlineItem> items, const OutlinePicture& picture) {
    this->m_layers.clear();

    if (!this->m_context || !this->m_programs || (!Asks(view, OutlineWay::Around) && !Asks(view, OutlineWay::HiddenShape)) || !picture.depth || !this->FindAll(view, items, picture)) {
        return 0;
    }

    this->ChooseDraws(view, items);

    if (this->m_layers.empty() || !this->MakeMemory(picture)) {
        this->m_layers.clear();
        return 0;
    }

    this->m_isUsed = true;
    this->m_picture = picture;
    this->m_items.assign(items.begin(), items.end());

    if (!this->Write(view, items, picture)) {
        this->m_layers.clear();
    }

    return static_cast<uint32_t>(this->m_layers.size());
}

void OutlinePass::ChooseDraws(const OutlineView& view, std::span<const OutlineItem> items) {
    const std::span<const OutlineThing> things = view.things.first(std::min<size_t>(view.things.size(), MAX_OUTLINES));
    const uint32_t used = this->m_submission == this->m_frames->Current() ? this->m_nextRecord : 1;
    uint32_t room = MOST_RECORDS - std::min(MOST_RECORDS, used + WAYS * STEPS);
    std::array<std::vector<FillDraw>, MAX_OUTLINES> drawsOf;

    for (uint32_t number = 0; number < things.size(); number++) {
        const OutlineThing& thing = things[number];
        std::vector<FillDraw>& draws = drawsOf[number];

        for (uint32_t part = 0; part < thing.partCount && thing.strength > 0.0f; part++) {
            const uint32_t item = thing.firstPart + part;

            if (item < items.size() && items[item].vertexBuffer && items[item].indices && items[item].indexCount && this->m_pipelines[FillOf(items[item])]) {
                draws.push_back({ .item = item, .thing = number });
            }
        }

        // A shape draws its parts twice.
        const size_t needed = draws.size() * (thing.way == OutlineWay::HiddenShape ? 2 : 1);

        if (needed > room) {
            draws.clear();
            continue;
        }

        room -= static_cast<uint32_t>(needed);
    }

    // The shapes first: a line lies over them.
    for (const OutlineWay way : { OutlineWay::HiddenShape, OutlineWay::Around }) {
        Layer layer = { .way = way };

        // First what is hidden, then what is seen: a hidden part of a thing behind a seen one of the same is no part of the shape.
        for (const bool clears : { false, true }) {
            // From the last one: the first is written over the others.
            for (size_t number = things.size(); number-- > 0 && (!clears || way == OutlineWay::HiddenShape);) {
                for (FillDraw draw : drawsOf[number]) {
                    if (things[number].way == way) {
                        draw.clears = clears;
                        layer.fills.push_back(draw);
                    }
                }
            }
        }

        if (!layer.fills.empty()) {
            this->m_layers.push_back(std::move(layer));
        }
    }
}

bool OutlinePass::Write(const OutlineView& view, std::span<const OutlineItem> items, const OutlinePicture& picture) {
    const std::span<const OutlineThing> things = view.things.first(std::min<size_t>(view.things.size(), MAX_OUTLINES));
    const bool isNew = this->m_submission != this->m_frames->Current();

    if (isNew) {
        this->m_submission = this->m_frames->Current();
        this->m_nextRecord = 1;
    }

    // The bones of each model, once, with the matrix that leads from them to the view before them: they lead there themselves.
    std::vector<VkDeviceAddress> bones;

    for (const OutlineBones& model : view.bones) {
        const Slice slice = this->m_frames->Upload((1 + model.count) * BONE_ROWS * sizeof(Row), BLOCK_ALIGNMENT);

        if (!slice.data) {
            return false;
        }

        const auto write = [&slice](uint32_t place, const std::array<Row, BONE_ROWS>& rows) { memcpy(slice.data + place * sizeof(rows), rows.data(), sizeof(rows)); };
        write(0, { { { 1.0f, 0.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 1.0f, 0.0f } } });

        for (uint32_t bone = 0; bone < model.count; bone++) {
            write(1 + bone, RowsOf(model.matrices[bone]));
        }

        bones.push_back(slice.address);
    }

    const Slice sharedPlace = this->m_frames->Upload(sizeof(SharedBlocks), BLOCK_ALIGNMENT);
    const Slice linePlace = this->m_frames->Upload(WAYS * sizeof(LineBlock), BLOCK_ALIGNMENT);
    // Number 0 first: that of nothing.
    const Slice numberPlace = this->m_frames->Upload((1 + MAX_OUTLINES) * sizeof(Row), BLOCK_ALIGNMENT);
    this->m_corners = this->m_frames->Upload(sizeof(CORNERS), sizeof(float));

    if (!sharedPlace.data || !linePlace.data || !numberPlace.data || !this->m_corners.data) {
        return false;
    }

    memcpy(this->m_corners.data, CORNERS.data(), sizeof(CORNERS));
    const float across = 1.0f / static_cast<float>(picture.width);
    const float down = 1.0f / static_cast<float>(picture.height);
    constexpr Row IN_PICTURE = { 0.5f, -0.5f, 0.5f, 0.5f };
    SharedBlocks shared;
    shared.projection = RowsOf(TurnOver(view.viewToClip));
    shared.places = { { {}, IN_PICTURE, IN_PICTURE, IN_PICTURE } };
    shared.step = { across, down, across, down };
    shared.noStep = {};
    memcpy(sharedPlace.data, &shared, sizeof(shared));

    for (uint32_t number = 0; number <= MAX_OUTLINES; number++) {
        // What stands before a shape is what it is seen on.
        const bool isOverAll = number && (!picture.distance || (number <= things.size() && things[number - 1].way == OutlineWay::HiddenShape));
        const Row row = { static_cast<float>(number | (isOverAll ? OVER_ALL : 0)) / NUMBERS, 0.0f, 0.0f, 0.0f };
        memcpy(numberPlace.data + number * sizeof(row), &row, sizeof(row));
    }

    for (size_t i = 0; i < this->m_layers.size(); i++) {
        LineBlock lines = {};
        // The step, then all of the strength. The pattern the lines are multiplied with is white: its place says nothing.
        lines.head[0] = { across, down, 0.0f, 1.0f };

        for (size_t number = 0; number < things.size(); number++) {
            lines.colours[number] = { things[number].colour.x, things[number].colour.y, things[number].colour.z, std::clamp(things[number].strength, 0.0f, 1.0f) };
        }

        memcpy(linePlace.data + i * sizeof(lines), &lines, sizeof(lines));
    }

    if (isNew) {
        WaitForDraws(this->m_frames->Uploads());
    }

    uint32_t count = 0;

    for (const Layer& layer : this->m_layers) {
        count += static_cast<uint32_t>(layer.fills.size()) + STEPS;
    }

    const VkDeviceSize recordsAt = this->m_nextRecord * static_cast<VkDeviceSize>(Modern::RECORD_BYTES);
    const std::span<uint8_t> pixelRecords = CopyTo(*this->m_frames, this->m_frames->Uploads(), this->m_records, recordsAt, count * Modern::RECORD_BYTES);
    const std::span<uint8_t> vertexRecords = CopyTo(*this->m_frames, this->m_frames->Uploads(), this->m_records, RECORDS_OF_STAGE + recordsAt, count * Modern::RECORD_BYTES);

    if (pixelRecords.empty() || vertexRecords.empty()) {
        return false;
    }

    uint32_t next = 0;
    const auto open = [&](std::span<uint8_t> records) { return Record(records.subspan(next * static_cast<size_t>(Modern::RECORD_BYTES), Modern::RECORD_BYTES)); };

    for (size_t i = 0; i < this->m_layers.size(); i++) {
        Layer& layer = this->m_layers[i];
        layer.firstRecord = this->m_nextRecord + next;

        for (const FillDraw& fill : layer.fills) {
            const OutlineItem& item = items[fill.item];
            Record pixel = open(pixelRecords);
            Record vertex = open(vertexRecords);
            pixel.Block(OWN_REGISTER, numberPlace.address + (fill.clears ? 0 : 1 + fill.thing) * sizeof(Row));
            pixel.Image(0, item.cutOut);
            pixel.Sampler(0, item.cutOutSampler);
            vertex.Block(OWN_REGISTER, bones[item.bones]);
            vertex.Block(PROJECTION_REGISTER, sharedPlace.address + offsetof(SharedBlocks, projection));
            next++;
        }

        const bool isShape = layer.way == OutlineWay::HiddenShape;

        for (uint32_t step = 0; step < STEPS; step++, next++) {
            Record pixel = open(pixelRecords);
            Record vertex = open(vertexRecords);
            vertex.Block(OWN_REGISTER, sharedPlace.address + offsetof(SharedBlocks, places));
            pixel.Sampler(0, this->m_nearestSampler);

            if (step < STEPS - 1) {
                pixel.Block(OWN_REGISTER, sharedPlace.address + (isShape ? offsetof(SharedBlocks, noStep) : offsetof(SharedBlocks, step)));
                pixel.Image(0, step ? this->m_across.slot : this->m_numbers.slot);
                pixel.Image(1, picture.distance);
                continue;
            }

            // Nothing is drawn where the first picture has the number itself: with an empty one the inside is drawn.
            pixel.Block(OWN_REGISTER, linePlace.address + i * sizeof(LineBlock));
            pixel.Image(0, isShape ? Bindless::BLACK_SLOT : this->m_numbers.slot);
            pixel.Image(1, this->m_down.slot);
            pixel.Image(2, picture.distance);
            pixel.Image(3, WHITE_SLOT);
            pixel.Sampler(3, this->m_nearestSampler);
        }
    }

    this->m_nextRecord += count;
    return true;
}

void OutlinePass::PushRecord(VkCommandBuffer commands, uint32_t record) const {
    vkCmdPushConstants(commands, this->m_bindless->RecordsLayout(), Bindless::PUSH_STAGES, Modern::RECORD_NUMBER_PUSH_OFFSET, sizeof(record), &record);
}

void OutlinePass::SetStates(VkCommandBuffer commands) const {
    const float blend[4] = {};
    vkCmdSetCullMode(commands, VK_CULL_MODE_NONE);
    vkCmdSetPrimitiveTopology(commands, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST);
    vkCmdSetDepthTestEnable(commands, VK_FALSE);
    vkCmdSetDepthWriteEnable(commands, VK_FALSE);
    vkCmdSetDepthCompareOp(commands, VK_COMPARE_OP_LESS_OR_EQUAL);
    vkCmdSetDepthBiasEnable(commands, VK_FALSE);
    vkCmdSetDepthBias(commands, 0.0f, 0.0f, 0.0f);
    vkCmdSetBlendConstants(commands, blend);
    vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, this->m_bindless->RecordsLayout(), GXVK_RECORDS_SET, 1, &this->m_set, 0, nullptr);
}

void OutlinePass::TakeOneSample(VkCommandBuffer commands) {
    Image& depth = *this->m_picture.depth;
    TestWith(commands, depth);
    TestWith(commands, this->m_oneSample);
    VkRenderingAttachmentInfo attachment = { VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO };
    attachment.imageView = depth.targetViews[0];
    attachment.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    attachment.resolveMode = this->m_sampleTaken;
    attachment.resolveImageView = this->m_oneSample.targetViews[0];
    attachment.resolveImageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    attachment.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    VkRenderingInfo rendering = { VK_STRUCTURE_TYPE_RENDERING_INFO };
    rendering.renderArea.extent = { depth.width, depth.height };
    rendering.layerCount = 1;
    rendering.pDepthAttachment = &attachment;
    vkCmdBeginRendering(commands, &rendering);
    vkCmdEndRendering(commands);
}

void OutlinePass::DrawFill(VkCommandBuffer commands, const Layer& layer) {
    Image& numbers = this->m_numbers.image;
    Image& depth = this->m_hasManySamples ? this->m_oneSample : *this->m_picture.depth;
    DrawIn(commands, numbers);
    TestWith(commands, depth);
    VkRenderingAttachmentInfo colour = { VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO };
    colour.imageView = numbers.targetViews[0];
    colour.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    colour.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    colour.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    VkRenderingAttachmentInfo tested = { VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO };
    tested.imageView = depth.targetViews[0];
    tested.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    tested.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    tested.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    VkRenderingInfo rendering = { VK_STRUCTURE_TYPE_RENDERING_INFO };
    rendering.renderArea.extent = { numbers.width, numbers.height };
    rendering.layerCount = 1;
    rendering.colorAttachmentCount = 1;
    rendering.pColorAttachments = &colour;
    rendering.pDepthAttachment = &tested;
    vkCmdBeginRendering(commands, &rendering);
    vkCmdSetViewport(commands, 0, 1, &this->m_picture.viewport);
    vkCmdSetScissor(commands, 0, 1, &this->m_picture.scissor);
    vkCmdSetDepthTestEnable(commands, VK_TRUE);
    vkCmdSetDepthBiasEnable(commands, VK_TRUE);
    constexpr VkDeviceSize STRIDE = 48;
    const OutlineItem* before = nullptr;
    VkPipeline pipeline = VK_NULL_HANDLE;
    std::optional<bool> isBehind;

    for (uint32_t i = 0; i < layer.fills.size(); i++) {
        const FillDraw& fill = layer.fills[i];
        const OutlineItem& item = this->m_items[fill.item];
        const VkPipeline wanted = this->m_pipelines[FillOf(item)];
        const bool goesBehind = layer.way == OutlineWay::HiddenShape && !fill.clears;

        if (isBehind != goesBehind) {
            isBehind = goesBehind;
            // Behind means by more than what the arithmetic of two programs may be apart, and before by no more than that.
            vkCmdSetDepthCompareOp(commands, goesBehind ? VK_COMPARE_OP_GREATER : VK_COMPARE_OP_LESS_OR_EQUAL);
            vkCmdSetDepthBias(commands, -DEPTH_SLACK, 0.0f, -SLOPE_SLACK);
        }

        if (pipeline != wanted) {
            pipeline = wanted;
            vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
        }

        if (!before || before->vertexBuffer != item.vertexBuffer || before->vertexOffset != item.vertexOffset) {
            vkCmdBindVertexBuffers2(commands, 0, 1, &item.vertexBuffer, &item.vertexOffset, nullptr, &STRIDE);
        }

        if (!before || before->indices != item.indices) {
            vkCmdBindIndexBuffer(commands, item.indices, 0, VK_INDEX_TYPE_UINT16);
        }

        this->PushRecord(commands, layer.firstRecord + i);
        vkCmdDrawIndexed(commands, item.indexCount, 1, item.firstIndex, 0, 0);
        before = &item;
    }

    vkCmdEndRendering(commands);
    vkCmdSetDepthTestEnable(commands, VK_FALSE);
    vkCmdSetDepthBiasEnable(commands, VK_FALSE);
    ReadIn(commands, numbers);
}

void OutlinePass::DrawStep(VkCommandBuffer commands, Kind kind, Picture& target, uint32_t record) {
    Image& image = target.image;
    DrawIn(commands, image);
    VkRenderingAttachmentInfo colour = { VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO };
    colour.imageView = image.targetViews[0];
    colour.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    colour.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    colour.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    VkRenderingInfo rendering = { VK_STRUCTURE_TYPE_RENDERING_INFO };
    rendering.renderArea.extent = { image.width, image.height };
    rendering.layerCount = 1;
    rendering.colorAttachmentCount = 1;
    rendering.pColorAttachments = &colour;
    vkCmdBeginRendering(commands, &rendering);
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, this->m_pipelines[kind]);
    this->PushRecord(commands, record);
    vkCmdDraw(commands, static_cast<uint32_t>(CORNERS.size()), 1, 0, 0);
    vkCmdEndRendering(commands);
    ReadIn(commands, image);
}

void OutlinePass::DrawSteps(VkCommandBuffer commands, uint32_t layerNumber) {
    const Layer& layer = this->m_layers[layerNumber];

    if (this->m_hasManySamples && !layerNumber) {
        this->TakeOneSample(commands);
    }

    this->SetStates(commands);
    this->DrawFill(commands, layer);

    // Clip space with y up, over a picture whose first line is its top.
    const float height = static_cast<float>(this->m_picture.height);
    const VkViewport viewport = { 0.0f, height, static_cast<float>(this->m_picture.width), -height, 0.0f, 1.0f };
    const VkRect2D scissor = { {}, { this->m_picture.width, this->m_picture.height } };
    constexpr VkDeviceSize STRIDE = sizeof(Corner);
    vkCmdSetViewport(commands, 0, 1, &viewport);
    vkCmdSetScissor(commands, 0, 1, &scissor);
    vkCmdBindVertexBuffers2(commands, 0, 1, &this->m_corners.buffer, &this->m_corners.offset, nullptr, &STRIDE);
    const bool sorts = layer.way == OutlineWay::Around && this->m_pipelines[ACROSS_BY_DISTANCE];
    this->DrawStep(commands, sorts ? ACROSS_BY_DISTANCE : ACROSS, this->m_across, layer.StepRecord(0));
    this->DrawStep(commands, sorts ? DOWN_BY_DISTANCE : DOWN, this->m_down, layer.StepRecord(1));
}

void OutlinePass::DrawLines(VkCommandBuffer commands, uint32_t layer) {
    const float height = static_cast<float>(this->m_picture.height);
    const VkViewport viewport = { 0.0f, height, static_cast<float>(this->m_picture.width), -height, 0.0f, 1.0f };
    constexpr VkDeviceSize STRIDE = sizeof(Corner);
    vkCmdSetViewport(commands, 0, 1, &viewport);
    vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, this->m_bindless->RecordsLayout(), GXVK_RECORDS_SET, 1, &this->m_set, 0, nullptr);
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, this->m_pipelines[LINES]);
    vkCmdBindVertexBuffers2(commands, 0, 1, &this->m_corners.buffer, &this->m_corners.offset, nullptr, &STRIDE);
    this->PushRecord(commands, this->m_layers[layer].StepRecord(STEPS - 1));
    vkCmdDraw(commands, static_cast<uint32_t>(CORNERS.size()), 1, 0, 0);
}

} // namespace GxVk
