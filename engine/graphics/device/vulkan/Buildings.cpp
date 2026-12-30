#include "engine/graphics/device/vulkan/Buildings.h"
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <functional>
#include <iterator>
#include "engine/graphics/device/BuildingFormulas.h"
#include "engine/graphics/device/modern-programs/ScreenFog.h"
#include "engine/graphics/device/vulkan/FoldCheck.h"
#include "engine/graphics/device/world-programs/GroundRecords.h"

namespace GxVk {

namespace {

namespace Modern = ModernPrograms;

constexpr uint32_t NONE = UINT32_MAX;
/// The parts of a block, each of them one of its own for the programs, start at multiples of this.
constexpr uint32_t PART_ALIGNMENT = 64;

constexpr uint32_t After(uint32_t offset, size_t bytes) {
    return (offset + static_cast<uint32_t>(bytes) + PART_ALIGNMENT - 1) & ~(PART_ALIGNMENT - 1);
}

/// The blocks of a picture. The first are zeros, for the registers no program of the buildings reads.
constexpr uint32_t UNREAD_BYTES = 256;
constexpr uint32_t UNREAD = 0;
constexpr uint32_t SCENE = After(UNREAD, UNREAD_BYTES);
constexpr uint32_t EXTRA_LIGHT = After(SCENE, Modern::BUILDING_SCENE_BYTES);
constexpr uint32_t LIGHT = After(EXTRA_LIGHT, Modern::BUILDING_EXTRA_LIGHT_BYTES);
constexpr uint32_t PROJECTION = After(LIGHT, Modern::BUILDING_LIGHT_BYTES);
constexpr uint32_t SCREEN = After(PROJECTION, Modern::BUILDING_PROJECTION_BYTES);
constexpr uint32_t CELLS = After(SCREEN, Modern::BUILDING_SCREEN_BYTES);
constexpr uint32_t SHADOWS = After(CELLS, Modern::BUILDING_CELLS_BYTES);
constexpr uint32_t BEARER_CELLS = After(SHADOWS, Modern::BUILDING_SHADOWS_BYTES);
constexpr uint32_t VIEW_BYTES = After(BEARER_CELLS, Modern::BUILDING_CELLS_BYTES);

/// The blocks of an item.
constexpr uint32_t SURFACE = 0;
constexpr uint32_t MATERIAL = After(SURFACE, Modern::BUILDING_SURFACE_BYTES);
constexpr uint32_t COORDINATES = After(MATERIAL, Modern::BUILDING_MATERIAL_BYTES);
constexpr uint32_t OWN_LIGHT = After(COORDINATES, Modern::BUILDING_COORDINATES_BYTES);
constexpr uint32_t ITEM_BYTES = After(OWN_LIGHT, Modern::BUILDING_LIGHT_BYTES);
constexpr uint32_t PAGE_ITEMS = 1024;
constexpr uint32_t MOST_ITEMS = 32 * PAGE_ITEMS;
constexpr uint32_t PLACE_BYTES = After(0, Modern::BuildingPlacesBytes(1));

/// The lists of the lamps. How far they go is the caller's choice, the grid is always this one.
constexpr Modern::BuildingCells USUAL_CELLS = Modern::USUAL_LIGHT_CELLS;
constexpr uint32_t SLICE_WORDS = USUAL_CELLS.across * USUAL_CELLS.down * Modern::BUILDING_CELL_WORDS;
constexpr VkDeviceSize SLICE_BYTES = SLICE_WORDS * sizeof(uint32_t);
constexpr VkDeviceSize CELLS_BYTES = USUAL_CELLS.slices * SLICE_BYTES;

/**
 * The lists of who carries a lamp, behind those of the view in the same buffer. A block cannot say where its lists start, but it can cut
 * the depth from so near that what is seen falls into the slices behind the others: these are as deep as those of the view, with
 * BEARER_NEAR_SLICES more for what is nearer than their first one.
 */
constexpr uint32_t BEARER_NEAR_SLICES = 8;

Modern::BuildingCells CellsOfBearers(const Modern::BuildingCells& cellsOfView) {
    const uint32_t before = cellsOfView.slices + BEARER_NEAR_SLICES;
    Modern::BuildingCells cells = cellsOfView;
    cells.nearest *= std::pow(cellsOfView.nearest / cellsOfView.farthest, static_cast<float>(before) / static_cast<float>(cellsOfView.slices));
    cells.slices += before;
    return cells;
}

constexpr VkDeviceSize ALL_CELLS_BYTES = CELLS_BYTES + (BEARER_NEAR_SLICES + USUAL_CELLS.slices) * SLICE_BYTES;
constexpr VkDeviceSize LAMPS_BYTES = Buildings::MOST_LAMPS * Modern::BUILDING_LAMP_BYTES;

/// Submissions between two searches for what is not shown any more.
constexpr uint64_t SWEEP_EVERY = 64;

/// The streams of the vertices are bindings with these numbers.
constexpr uint32_t STREAMS = 3;

/** What stands for the lists vertices do not have, read again for each of them. */
struct ConstantsGpu {
    uint32_t roomColour = 0;
    uint32_t outsideColour = 0xFF000000;
    BuildingLayersVertex layers = { {}, CImVector(0, 0, 0xFF, 0) };
};

/// The locations of Building.h.
constexpr VertexAttribute ATTRIBUTES[] = {
    { 0, 0, offsetof(BuildingVertexGpu, position), VK_FORMAT_R32G32B32_SFLOAT },
    { 1, 0, offsetof(BuildingVertexGpu, normal), VK_FORMAT_R32G32B32_SFLOAT },
    { 2, 1, 0, VK_FORMAT_B8G8R8A8_UNORM },
    { 3, 0, offsetof(BuildingVertexGpu, secondColour), VK_FORMAT_B8G8R8A8_UNORM },
    { 4, 0, offsetof(BuildingVertexGpu, coordinates[0]), VK_FORMAT_R32G32_SFLOAT },
    { 5, 0, offsetof(BuildingVertexGpu, coordinates[1]), VK_FORMAT_R32G32_SFLOAT },
    { 6, 2, offsetof(BuildingLayersVertex, texcoords[0]), VK_FORMAT_R32G32_SFLOAT },
    { 7, 2, offsetof(BuildingLayersVertex, texcoords[1]), VK_FORMAT_R32G32_SFLOAT },
    { 8, 2, offsetof(BuildingLayersVertex, weights), VK_FORMAT_B8G8R8A8_UNORM },
};

/// The locations of the programs of the prepass that cut nothing out: the first set of coordinates comes fourth.
constexpr VertexAttribute PREPASS_ATTRIBUTES[] = {
    { 0, 0, offsetof(BuildingVertexGpu, position), VK_FORMAT_R32G32B32_SFLOAT },
    { 1, 0, offsetof(BuildingVertexGpu, normal), VK_FORMAT_R32G32B32_SFLOAT },
    { 2, 1, 0, VK_FORMAT_B8G8R8A8_UNORM },
    { 3, 0, offsetof(BuildingVertexGpu, coordinates[0]), VK_FORMAT_R32G32_SFLOAT },
};

static_assert(std::size(ATTRIBUTES) <= std::extent_v<decltype(PipelineDesc::attributes)>);
// The places of what the programs read of the two sets.
static_assert(Modern::RECORDS_SET == GXVK_RECORDS_SET && Modern::RECORDS_BINDING == GXVK_PIXEL_RECORDS_BINDING && Modern::VERTEX_RECORDS_BINDING == GXVK_VERTEX_RECORDS_BINDING);
static_assert(Modern::RECORD_NUMBER_PUSH_OFFSET == 0);
// t21 and t22, as Building.h has them.
static_assert(Bindless::LAMPS_BINDING == Modern::BUFFERS_FIRST_BINDING + 21 && Bindless::LAMP_CELLS_BINDING == Modern::BUFFERS_FIRST_BINDING + 22);

std::span<std::byte> Bytes(std::span<uint8_t> memory, uint32_t offset, size_t bytes) {
    return std::as_writable_bytes(memory.subspan(offset, bytes));
}

/** Writes values one after the other as whole numbers. */
class WordWriter {
    public:
    explicit WordWriter(std::span<uint32_t> to) : m_to(to) {}

    WordWriter& Add(uint32_t value) {
        // One word too many would make two different items the same.
        this->m_to[std::min(this->m_count++, this->m_to.size() - 1)] ^= value;
        return *this;
    }

    WordWriter& Add(float value) { return this->Add(std::bit_cast<uint32_t>(value)); }
    WordWriter& Add(const Modern::Vector3& value) { return this->Add(value.x).Add(value.y).Add(value.z); }

    template<typename Value, size_t COUNT>
    WordWriter& Add(const std::array<Value, COUNT>& values) {
        for (const Value& value : values) {
            this->Add(value);
        }

        return *this;
    }

    private:
    std::span<uint32_t> m_to;
    size_t m_count = 0;
};

uint32_t QualityWord(const Modern::BuildingQuality& quality, const Modern::BuildingWays& ways) {
    uint32_t word = 0;

    for (const bool value : { quality.shadows, quality.occlusion, quality.localLights, quality.lightCells, quality.fullLight, quality.fogs, quality.fogGrid, quality.reflections, quality.layers,
             ways.lights == Modern::BuildingLightSource::Cells, ways.shadowMaps }) {
        word = word << 1 | static_cast<uint32_t>(value);
    }

    return word;
}

bool HasOwnCoordinates(const Modern::BuildingMaterial& material) {
    constexpr uint32_t TWO_LAYERS_ON_GROUND = 8;
    return material.shader == TWO_LAYERS_ON_GROUND || std::ranges::any_of(material.shift, [](const Modern::Vector2& shift) { return shift.x != 0.0f || shift.y != 0.0f; });
}

} // namespace

uint64_t Buildings::KeyHash::operator()(const Key& key) const noexcept {
    const std::hash<const void*> number;
    const ankerl::unordered_dense::hash<uint64_t> mix;
    return mix(mix(number(key.first)) + number(key.second)) + key.picture;
}

Buildings::Buildings()
    : m_pixelRecords(Modern::RECORD_BYTES, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, "Building pixel records"),
      m_vertexRecords(Modern::RECORD_BYTES, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, "Building vertex records") {}

Buildings::~Buildings() {
    this->Destroy();
}

void Buildings::Create(Context& context, Frames& frames, Bindless& bindless, Pipelines& pipelines, std::shared_ptr<TranslatedPrograms> programs) {
    this->m_context = &context;
    this->m_frames = &frames;
    this->m_bindless = &bindless;
    this->m_pipelines = &pipelines;
    this->m_programs = std::move(programs);
    this->m_maker.Create(pipelines);
    this->m_folded.Create(pipelines, this->m_maker, "buildings");
    this->m_sunMaps.Create(context, frames, bindless, pipelines, this->m_maker);
    this->m_numbers.Create(1, MOST_ITEMS - 1);
    this->m_placeNumbers.Create(1, MOST_PLACES - 1);
}

void Buildings::Destroy() {
    if (!this->m_context) {
        return;
    }

    this->m_folded.Destroy();
    this->m_maker.Destroy();
    this->m_sunMaps.Destroy();
    const VkDevice device = this->m_context->m_device;
    vkDestroyDescriptorPool(device, this->m_pool, nullptr);

    for (PictureMemory& memory : this->m_pictures) {
        vkDestroyBufferView(device, memory.cellsView, nullptr);

        for (Buffer* const buffer : { &memory.view, &memory.places, &memory.lamps, &memory.cells }) {
            this->m_context->DestroyBuffer(*buffer);
        }

        memory = {};
    }

    for (Buffer& page : this->m_pages) {
        this->m_context->DestroyBuffer(page);
    }

    for (Image* const image : { &this->m_black, &this->m_grey, &this->m_linearGrey, &this->m_blackVolume }) {
        this->m_context->DestroyImage(*image);
    }

    this->m_context->DestroyBuffer(this->m_constants);
    this->m_pixelRecords.Destroy(*this->m_context);
    this->m_vertexRecords.Destroy(*this->m_context);
    this->m_pool = VK_NULL_HANDLE;
    this->m_blackSlot = this->m_greySlot = this->m_linearGreySlot = this->m_blackVolumeSlot = 0;
    this->m_pages.clear();
    this->m_oldSets.clear();
    this->m_pairs.clear();
    this->m_kept.clear();
    this->m_placeOf.clear();
    this->m_drawn.clear();
    this->m_folds.clear();
    this->m_submission = this->m_sweptIn = this->m_sharedIn = 0;
    this->m_refusedIn = {};
    this->m_isUsed = false;
    this->m_unusedSince.reset();
    this->m_programs.reset();
    this->m_hasNone = false;
    this->m_context = nullptr;
}

bool Buildings::MakeFlatPictures() {
    struct Flat {
        Image& image;
        uint32_t& slot;
        const char* name;
        VkClearColorValue value;
        bool volume;
    };

    // Their doubles are 1, before and after the way to linear light.
    constexpr float GREY = 0.5f;
    constexpr float LINEAR_GREY = 0.7297401f;
    const Flat flats[] = {
        { this->m_black, this->m_blackSlot, "Building black", {}, false },
        { this->m_grey, this->m_greySlot, "Building grey", { { GREY, GREY, GREY, 0.0f } }, false },
        { this->m_linearGrey, this->m_linearGreySlot, "Building linear grey", { { LINEAR_GREY, LINEAR_GREY, LINEAR_GREY, 0.0f } }, false },
        { this->m_blackVolume, this->m_blackVolumeSlot, "Building black volume", {}, true },
    };

    for (const Flat& flat : flats) {
        if (flat.image.handle) {
            continue;
        }

        ImageDesc desc;
        desc.format = VK_FORMAT_R16G16B16A16_SFLOAT;
        desc.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        desc.volume = flat.volume;
        // The steps of the fog are given the black one for what they have no picture of.
        desc.forBothQueues = &flat.image == &this->m_black;
        desc.name = flat.name;
        flat.image = this->m_context->CreateImage(desc);

        if (!flat.image.handle) {
            return false;
        }

        const VkCommandBuffer uploads = this->m_frames->Uploads();
        const VkImageSubresourceRange all = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
        Transition(uploads, flat.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
        vkCmdClearColorImage(uploads, flat.image.handle, flat.image.layout, &flat.value, 1, &all);
        Transition(uploads, flat.image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
        flat.slot = this->m_bindless->AddImage(flat.image.view);
    }

    return true;
}

bool Buildings::GiveFlatPictures(Modern::SceneFrame& frame) {
    if (!this->m_context || !this->MakeFlatPictures()) {
        return false;
    }

    frame.black = this->m_blackSlot;
    frame.grey = frame.frame.light.linear ? this->m_linearGreySlot : this->m_greySlot;
    frame.blackVolume = this->m_blackVolumeSlot;
    return true;
}

bool Buildings::MakeCommon() {
    if (this->m_pool) {
        return true;
    }

    if (this->m_context->m_properties.limits.maxTexelBufferElements < CELLS_BYTES / sizeof(uint32_t) || !this->MakeFlatPictures()) {
        return false;
    }

    if (!this->m_constants.handle) {
        this->m_constants = this->m_context->CreateBuffer(sizeof(ConstantsGpu), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, BufferMemory::Device, "Building constants");
        const std::span<uint8_t> to = this->Write(this->m_constants, 0, sizeof(ConstantsGpu));

        if (to.empty()) {
            this->m_context->DestroyBuffer(this->m_constants);
            return false;
        }

        const ConstantsGpu constants;
        std::ranges::copy(std::as_bytes(std::span(&constants, 1)), std::as_writable_bytes(to).begin());
    }

    // Each picture takes another one each time the records grow, which doubles them; they are used again.
    constexpr uint32_t SETS = MOST_PICTURES * 16;
    constexpr std::array<VkDescriptorPoolSize, 2> SIZES = Bindless::RecordsPoolSizes(SETS);
    VkDescriptorPoolCreateInfo pool = { VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
    pool.maxSets = SETS;
    pool.poolSizeCount = static_cast<uint32_t>(SIZES.size());
    pool.pPoolSizes = SIZES.data();
    return Check(vkCreateDescriptorPool(this->m_context->m_device, &pool, nullptr, &this->m_pool), "vkCreateDescriptorPool");
}

bool Buildings::MakePicture(PictureMemory& memory) {
    if (memory.set) {
        return true;
    }

    const auto make = [this](Buffer& buffer, VkDeviceSize bytes, VkBufferUsageFlags usage, const char* name) {
        if (!buffer.handle) {
            buffer = this->m_context->CreateBuffer(bytes, usage | VK_BUFFER_USAGE_TRANSFER_DST_BIT, BufferMemory::Device, name);
        }

        return buffer.handle != VK_NULL_HANDLE;
    };

    if (!make(memory.view, VIEW_BYTES, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, "Building view") || !make(memory.places, static_cast<VkDeviceSize>(PLACE_BYTES) * MOST_PLACES, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, "Building places")
        || !make(memory.lamps, LAMPS_BYTES, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, "Building lamps") || !make(memory.cells, CELLS_BYTES, VK_BUFFER_USAGE_UNIFORM_TEXEL_BUFFER_BIT, "Building lamp cells")) {
        return false;
    }

    if (!memory.cellsView) {
        VkBufferViewCreateInfo view = { VK_STRUCTURE_TYPE_BUFFER_VIEW_CREATE_INFO };
        view.buffer = memory.cells.handle;
        view.format = VK_FORMAT_R32_UINT;
        view.range = VK_WHOLE_SIZE;

        if (!Check(vkCreateBufferView(this->m_context->m_device, &view, nullptr, &memory.cellsView), "vkCreateBufferView")) {
            return false;
        }

        // No lamp anywhere.
        const VkCommandBuffer uploads = this->m_frames->Uploads();
        vkCmdFillBuffer(uploads, memory.lamps.handle, 0, VK_WHOLE_SIZE, 0);
        vkCmdFillBuffer(uploads, memory.cells.handle, 0, VK_WHOLE_SIZE, 0);
        WaitForWrites(uploads);
    }

    return this->RenewSet(memory);
}

bool Buildings::RenewSet(PictureMemory& memory) {
    if (memory.set) {
        this->m_oldSets.push_back({ this->m_frames->Current(), memory.set });
        memory.set = VK_NULL_HANDLE;
    }

    if (!memory.cellsView || !this->m_pixelRecords.Memory().handle || !this->m_vertexRecords.Memory().handle) {
        return false;
    }

    VkDescriptorSet set = VK_NULL_HANDLE;

    if (!this->m_oldSets.empty() && this->m_frames->Done(this->m_oldSets.front().submission)) {
        set = this->m_oldSets.front().set;
        this->m_oldSets.erase(this->m_oldSets.begin());
    } else {
        const VkDescriptorSetLayout setLayout = this->m_bindless->RecordsSetLayout();
        VkDescriptorSetAllocateInfo info = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
        info.descriptorPool = this->m_pool;
        info.descriptorSetCount = 1;
        info.pSetLayouts = &setLayout;

        if (this->m_context->Refuses("Building lists") || !Check(vkAllocateDescriptorSets(this->m_context->m_device, &info, &set), "vkAllocateDescriptorSets")) {
            return false;
        }
    }

    const VkDescriptorBufferInfo buffers[] = { { this->m_pixelRecords.Memory().handle, 0, VK_WHOLE_SIZE }, { this->m_vertexRecords.Memory().handle, 0, VK_WHOLE_SIZE }, { memory.lamps.handle, 0, VK_WHOLE_SIZE } };
    constexpr uint32_t BINDINGS[] = { GXVK_PIXEL_RECORDS_BINDING, GXVK_VERTEX_RECORDS_BINDING, Bindless::LAMPS_BINDING, Bindless::LAMP_CELLS_BINDING };
    VkWriteDescriptorSet writes[std::size(BINDINGS)] = {};

    for (uint32_t i = 0; i < std::size(BINDINGS); i++) {
        const bool isBuffer = i < std::size(buffers);
        writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[i].dstSet = set;
        writes[i].dstBinding = BINDINGS[i];
        writes[i].descriptorCount = 1;
        writes[i].descriptorType = isBuffer ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER : VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER;
        writes[i].pBufferInfo = isBuffer ? &buffers[i] : nullptr;
        writes[i].pTexelBufferView = isBuffer ? nullptr : &memory.cellsView;
    }

    vkUpdateDescriptorSets(this->m_context->m_device, static_cast<uint32_t>(std::size(writes)), writes, 0, nullptr);
    memory.set = set;
    return true;
}

bool Buildings::ReserveRecords(uint32_t count) {
    const VkBuffer pixelsBefore = this->m_pixelRecords.Memory().handle;
    const VkBuffer verticesBefore = this->m_vertexRecords.Memory().handle;
    const bool pixels = this->m_pixelRecords.Reserve(*this->m_context, *this->m_frames, count, MOST_ITEMS);
    const bool vertices = this->m_vertexRecords.Reserve(*this->m_context, *this->m_frames, count, MOST_ITEMS);
    bool hasSets = true;

    // One of the two may have grown alone. What was drawn in this submission keeps the set it was drawn with.
    if (this->m_pixelRecords.Memory().handle != pixelsBefore || this->m_vertexRecords.Memory().handle != verticesBefore) {
        for (PictureMemory& memory : this->m_pictures) {
            hasSets &= !memory.set || this->RenewSet(memory);
        }
    }

    while (this->m_pages.size() * PAGE_ITEMS < count) {
        const Buffer page = this->m_context->CreateBuffer(static_cast<VkDeviceSize>(ITEM_BYTES) * PAGE_ITEMS, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, BufferMemory::Device, "Building blocks");

        if (!page.handle) {
            return false;
        }

        this->m_pages.push_back(page);
    }

    return pixels && vertices && hasSets;
}

std::span<uint8_t> Buildings::Write(const Buffer& buffer, VkDeviceSize offset, size_t bytes) {
    const VkCommandBuffer uploads = this->m_frames->Uploads();

    if (!this->m_rewriting) {
        this->m_rewriting = true;
        WaitForDraws(uploads);
    }

    return CopyTo(*this->m_frames, uploads, buffer, offset, static_cast<uint32_t>(bytes));
}

VkDeviceAddress Buildings::BlockAddress(uint32_t number) const {
    return this->m_pages[number / PAGE_ITEMS].address + static_cast<VkDeviceAddress>(number % PAGE_ITEMS) * ITEM_BYTES;
}

PipelineDesc Buildings::Describe(const FoundPrograms& programs, Modern::BuildingBlend blend) const {
    PipelineDesc desc;
    desc.vertex = programs.vertex;
    desc.pixel = programs.pixel;
    desc.records = true;
    desc.attributeCount = static_cast<uint32_t>(std::size(ATTRIBUTES));
    std::ranges::copy(ATTRIBUTES, desc.attributes);
    desc.SetTargets(this->m_targets);
    desc.blend = blend == Modern::BuildingBlend::Blended || blend == Modern::BuildingBlend::Added;

    if (desc.blend) {
        desc.source = VK_BLEND_FACTOR_SRC_ALPHA;
        desc.destination = blend == Modern::BuildingBlend::Added ? VK_BLEND_FACTOR_ONE : VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    }

    return desc;
}

PipelineDesc Buildings::DescribePrepass(const FoundPrograms& programs, Modern::BuildingBlend blend, bool fades) const {
    PipelineDesc desc;
    desc.vertex = programs.vertex;
    desc.pixel = programs.pixel;
    desc.records = true;

    if (blend == Modern::BuildingBlend::CutOut) {
        // What is cut out reads all that its colours read.
        desc.attributeCount = static_cast<uint32_t>(std::size(ATTRIBUTES));
        std::ranges::copy(ATTRIBUTES, desc.attributes);
    } else {
        desc.attributeCount = static_cast<uint32_t>(std::size(PREPASS_ATTRIBUTES));
        std::ranges::copy(PREPASS_ATTRIBUTES, desc.attributes);
    }

    desc.SetTargets(*this->m_prepassTargets);

    // The depth alone: only what leaves out pixels has a program for them.
    if (desc.colorFormat == VK_FORMAT_UNDEFINED && blend == Modern::BuildingBlend::Opaque && !fades) {
        desc.pixel = nullptr;
    }

    return desc;
}

Buildings::Pair& Buildings::FindPair(const Modern::ProgramPair& names) {
    auto pair = std::ranges::find(this->m_pairs, names, &Pair::names);

    if (pair == this->m_pairs.end()) {
        this->m_pairs.push_back({ names });
        pair = this->m_pairs.end() - 1;
    }

    if (pair->found.state == FoundPrograms::State::Later) {
        pair->found = FindPlayerPrograms(*this->m_programs, this->m_maker, names, Modern::CallRecords::One);
    }

    return *pair;
}

Buildings::Choice Buildings::FindChoice(const Modern::BuildingMaterial& material, bool fades) {
    constexpr uint32_t SHADERS = 32;
    Choice& choice = this->m_choices[static_cast<uint32_t>(fades) << 8 | std::min(material.shader, SHADERS - 1) << 3 | static_cast<uint32_t>(material.blend) << 1 | static_cast<uint32_t>(material.unfogged)];

    if (choice.state != Choice::State::Unasked) {
        return choice;
    }

    Modern::BuildingKind kind;
    kind.shader = material.shader;
    kind.blend = material.blend;
    kind.unfogged = material.unfogged;
    kind.quality = this->m_quality;
    kind.ways = this->m_ways;
    kind.fades = fades;
    Modern::ProgramPair names;

    // A batch whose depth and normal the passes know reads their pictures. One they do not know would read there what is behind it: it
    // finds its lights as before, also while the programs of its prepass are on their way.
    if (this->m_prepassTargets && material.blend <= Modern::BuildingBlend::CutOut) {
        Modern::BuildingKind before = kind;
        before.ways.lights = Modern::BuildingLightSource::Screen;
        before.prepass = true;

        if (Modern::ChooseBuildingPrograms(before, names) == Modern::BuildingChoice::Chosen) {
            const Pair& found = this->FindPair(names);

            bool isRefused = found.found.state == FoundPrograms::State::Never;

            if (found.found.state == FoundPrograms::State::Ready) {
                choice.prepass = this->m_maker.Get(this->DescribePrepass(found.found, material.blend, fades), fades ? &isRefused : nullptr);
            }

            choice.waitsForPrepass = !choice.prepass && !isRefused;
        }

        if (choice.prepass && this->m_passes) {
            kind.ways.lights = Modern::BuildingLightSource::Screen;
        }
    }

    if (Modern::ChooseBuildingPrograms(kind, names) != Modern::BuildingChoice::Chosen) {
        choice.state = Choice::State::OtherShader;
        return choice;
    }

    const Pair* const pair = &this->FindPair(names);

    bool isRefused = pair->found.state == FoundPrograms::State::Never;

    if (pair->found.state == FoundPrograms::State::Ready) {
        const PipelineDesc desc = this->Describe(pair->found, material.blend);
        choice.pipeline = this->m_maker.Get(desc, &isRefused);
        choice.folds = this->m_folded.Find(desc, choice.pipeline);
    }

    choice.state = choice.pipeline ? Choice::State::Ready : isRefused ? Choice::State::Refused : Choice::State::Loading;
    return choice;
}

FadeState Buildings::AskFade(const Modern::BuildingMaterial& material) {
    if (!this->m_context || !this->m_programs || !this->m_submission) {
        return FadeState::Ready;
    }

    const Choice whole = this->FindChoice(material, false);
    const Choice fading = this->FindChoice(material, true);
    // Where the usual prepass has none either, or no pass follows it, both find their lights the same way.
    const bool needsPrepass = this->m_passes && whole.prepass;

    if (whole.state == Choice::State::Loading || fading.state == Choice::State::Loading || (needsPrepass && fading.waitsForPrepass)) {
        return FadeState::Loading;
    }

    // What the programs do not draw whole either is drawn by others, for one of the two levels.
    const bool isAlike = fading.state == Choice::State::Ready && (fading.prepass || !needsPrepass);
    return whole.state != Choice::State::Ready || isAlike ? FadeState::Ready : FadeState::Never;
}

void Buildings::LeaveOut(Choice::State state, uint32_t shader) {
    if (state == Choice::State::Loading) {
        this->m_leftOut.loading++;
        this->m_leftOut.loadingShader = shader;
    } else if (state == Choice::State::Refused) {
        this->m_leftOut.refused++;
        this->m_leftOut.refusedShader = shader;
    } else {
        this->m_leftOut.otherShader++;
    }
}

void Buildings::SetFrame(const BuildingPicture& picture) {
    Modern::BuildingFrame& frame = this->m_frame;
    frame = picture.frame;
    frame.frame.viewToClip = TurnOver(frame.frame.viewToClip);
    frame.frame.previousViewToClip = TurnOver(frame.frame.previousViewToClip);
    this->GiveFlatPictures(frame);
    this->m_places = picture.places;
    this->m_lamps = picture.lamps.first(std::min<size_t>(picture.lamps.size(), MOST_LAMPS));
    this->m_cellsOfView.farthest = std::clamp(picture.lampDistance, Modern::LEAST_LIGHT_DISTANCE, Modern::MOST_LIGHT_DISTANCE);

    if (!picture.isMirrored) {
        this->m_sunIn = this->m_submission;
    }

    if (!this->m_sunMaps.Prepare(this->m_ways.shadowMaps ? picture.sun : SunMapsView()) && this->m_ways.shadowMaps) {
        // Without room for the maps there is no shadow, for a frame: other programs.
        this->m_ways.shadowMaps = false;
        this->m_choices.fill({});
    }

    frame.shadowMaps = this->m_ways.shadowMaps ? this->m_sunMaps.Slot() : 0;

    std::array<uint32_t, std::tuple_size_v<decltype(PictureMemory::frameWords)>> words = {};
    const Modern::Frame& scene = frame.frame;
    WordWriter(words).Add(static_cast<uint32_t>(scene.fogs.size())).Add(static_cast<uint32_t>(frame.groupFogs.size())).Add(scene.shadowMask).Add(scene.light0).Add(scene.light1).Add(scene.reflection).Add(scene.fogGrid)
        .Add(scene.layerSampler).Add(scene.clampSampler).Add(frame.black).Add(frame.grey).Add(frame.blackVolume).Add(frame.clampUSampler).Add(frame.clampVSampler).Add(frame.clampBothSampler)
        .Add(frame.shadowMaps).Add(frame.shadowSampler).Add(QualityWord(this->m_quality, this->m_ways));
    PictureMemory& memory = this->m_pictures[this->m_picture];

    if (memory.frameWords != words) {
        memory.frameWords = words;
        memory.frameVersion++;
    }
}

uint32_t Buildings::Prepare(const BuildingPicture& picture, const TargetFormats& targets, std::span<const BuildingItem> items) {
    this->m_drawn.assign(items.size(), {});
    this->m_folds.assign(items.size(), {});
    this->m_leftOut = {};

    this->m_scene.submission = 0;

    if (!this->m_context || !this->m_programs) {
        this->m_leftOut.refused = static_cast<uint32_t>(items.size());
        return 0;
    }

    if (this->m_submission != this->m_frames->Current()) {
        this->m_submission = this->m_frames->Current();
        this->m_screenPictures = 0;
        this->m_rewriting = false;
    }

    this->m_picture = picture.isMirrored ? MIRROR_PICTURE : this->m_screenPictures++;

    this->m_isMirrored = picture.isMirrored;

    if (this->m_isMirrored) {
        this->m_lastMirrored = std::chrono::steady_clock::now();
    }

    this->m_folded.Step(std::chrono::steady_clock::now());
    this->m_targets = targets;
    this->m_passes = picture.passes;
    this->m_prepassTargets = picture.prepass;
    this->m_quality = picture.quality;
    this->m_ways = picture.ways;
    this->m_ways.shadowMaps = picture.ways.shadowMaps && picture.quality.shadows && picture.sun.count;
    this->m_choices.fill({});
    const bool isAsked = std::ranges::any_of(items, [this](const BuildingItem& item) {
        const Choice::State state = this->FindChoice(*item.material, Modern::BuildingFades(item.drawnShare)).state;
        return state == Choice::State::Ready || state == Choice::State::Loading;
    });
    // The picture is made ready for who shares its scene, whatever the buildings draw.
    const bool isShared = this->m_sharedIn && this->m_submission - this->m_sharedIn <= 1;
    const bool isUsed = isAsked || isShared;
    this->m_askedIn = this->m_submission;
    this->m_hasNone = !isAsked && !this->m_pairs.empty() && std::ranges::all_of(this->m_pairs, [](const Pair& pair) { return pair.found.state == FoundPrograms::State::Never; });

    if (!isUsed) {
        // No memory for what nothing is drawn with.
        for (const BuildingItem& item : items) {
            this->LeaveOut(this->FindChoice(*item.material, Modern::BuildingFades(item.drawnShare)).state, item.material->shader);
        }

        return 0;
    }

    this->m_isUsed = true;
    const bool hasRoom = (picture.isMirrored || this->m_picture < MIRROR_PICTURE) && this->RefusedIn() != this->m_submission && this->MakeCommon() && this->ReserveRecords(1) && this->MakePicture(this->m_pictures[this->m_picture]);

    if (!hasRoom) {
        this->RefusedIn() = this->m_submission;
        this->m_leftOut.noRoom = static_cast<uint32_t>(items.size());
        return 0;
    }

    this->SetFrame(picture);
    uint32_t drawn = 0;

    for (size_t i = 0; i < items.size(); i++) {
        const BuildingItem& item = items[i];
        const Choice choice = this->FindChoice(*item.material, Modern::BuildingFades(item.drawnShare));

        if (choice.state != Choice::State::Ready) {
            this->LeaveOut(choice.state, item.material->shader);
            continue;
        }

        if (!item.hasPictures) {
            this->m_leftOut.noPictures++;
            continue;
        }

        const uint32_t place = item.vertices.buffer && item.indices ? this->FindPlace(item) : NONE;
        Fold& fold = this->m_folds[i];
        const uint32_t number = place != NONE ? this->FindRecords(item, place, fold.own) : 0;

        if (!number) {
            this->m_leftOut.noRoom++;
            continue;
        }

        fold.folds = choice.folds;
        Drawn& to = this->m_drawn[i];
        to.pipeline = choice.pipeline;
        to.prepass = choice.prepass;
        to.number = number;
        const BuildingStream constantColour = { this->m_constants.handle, item.isOutside ? offsetof(ConstantsGpu, outsideColour) : offsetof(ConstantsGpu, roomColour), 0 };
        const BuildingStream constantLayers = { this->m_constants.handle, offsetof(ConstantsGpu, layers), 0 };
        to.streams = { item.vertices, item.firstColours.buffer ? item.firstColours : constantColour, item.layers.buffer ? item.layers : constantLayers };
        to.indices = item.indices;
        to.firstIndex = item.firstIndex;
        to.indexCount = item.indexCount;
        to.placeCount = item.placeCount;
        drawn++;
    }

    // The lists of the records may have grown without a new set for this picture: its next Prepare asks for one again.
    const bool isWritten = (drawn || isShared) && this->m_pictures[this->m_picture].set && this->WriteView();

    if (!isWritten) {
        this->m_drawn.assign(items.size(), {});
        this->m_leftOut.noRoom += drawn;
        drawn = 0;
    } else {
        // Not before: a pipeline is chosen by what is in the blocks of this picture.
        for (size_t i = 0; i < items.size(); i++) {
            if (const Fold& fold = this->m_folds[i]; fold.folds) {
                DrawFields fields = this->m_fields;
                fields.Put(fold.own);
                this->m_drawn[i].pipeline = this->m_folded.Choose(fold.folds, this->m_drawn[i].pipeline, fields);
            }
        }

        const Buffer& view = this->m_pictures[this->m_picture].view;
        this->m_scene = { this->m_frame, this->m_quality, this->m_ways, view.address + UNREAD, view.address + EXTRA_LIGHT, view.address + LIGHT, view.address + PROJECTION, view.address + SCREEN, view.address + CELLS,
            view.address + SHADOWS, this->m_pictures[this->m_picture].lamps.handle, this->m_pictures[this->m_picture].cellsView, this->m_submission, this->m_picture, this->m_memoryVersion };
        this->m_scene.bearerCells = this->m_hasBearerCells ? view.address + BEARER_CELLS : 0;
        this->m_scene.fields = this->m_fields;
        this->m_scene.bearerFields = this->m_bearerFields;
        this->m_scene.frame.frame.fogs = {};
        this->m_scene.frame.groupFogs = {};
    }

    // They are the caller's.
    this->m_places = {};
    this->m_lamps = {};
    this->m_frame.frame.fogs = {};
    this->m_frame.groupFogs = {};
    return drawn;
}

uint32_t Buildings::FindPlace(const BuildingItem& item) {
    if (!item.placeCount || item.placeCount > Modern::BUILDING_MAX_PLACEMENTS || item.place >= this->m_places.size() || item.placeCount > this->m_places.size() - item.place) {
        return NONE;
    }

    const size_t bytes = Modern::BuildingPlacesBytes(item.placeCount);
    const uint32_t slots = static_cast<uint32_t>((bytes + PLACE_BYTES - 1) / PLACE_BYTES);

    // Two sets of coordinates are part of the block.
    Place& place = this->m_placeOf[{ item.building, HasOwnCoordinates(*item.material) ? item.batch : nullptr, 0 }];
    const bool isWritten = place.number && place.shownIn == this->m_submission && place.picture == this->m_picture;

    if (isWritten) {
        return place.number;
    }

    if (place.number && place.slots < slots) {
        this->m_placeNumbers.Free(place.number, place.slots, *this->m_frames);
        place.number = 0;
    }

    if (!place.number) {
        // With some more than it needs now, or a building that comes into view would move the block and have its records written again.
        place.slots = std::bit_ceil(slots);
        place.number = this->m_placeNumbers.Take(place.slots, *this->m_frames);
    }

    const std::span<uint8_t> to = place.number ? this->Write(this->m_pictures[this->m_picture].places, static_cast<VkDeviceSize>(place.number) * PLACE_BYTES, bytes) : std::span<uint8_t>();

    if (to.empty() || !Modern::FillBuildingPlaces(this->m_frame, this->m_places.subspan(item.place, item.placeCount), *item.material, std::as_writable_bytes(to))) {
        return NONE;
    }

    place.shownIn = this->m_submission;
    place.picture = this->m_picture;
    return place.number;
}

uint32_t Buildings::FindRecords(const BuildingItem& item, uint32_t place, DrawFields& own) {
    const Modern::BuildingMaterial& material = *item.material;
    const Modern::BuildingLight& light = *item.light;
    const bool hasOwnLight = Modern::BuildingLightIsOwn(light, material);
    Words words = {};
    WordWriter(words).Add(this->m_pictures[this->m_picture].frameVersion).Add(place).Add(static_cast<uint32_t>(hasOwnLight))
        .Add(material.shader << 8 | static_cast<uint32_t>(material.blend) << 4 | static_cast<uint32_t>(material.unlit) << 3 | static_cast<uint32_t>(material.unfogged) << 2 | static_cast<uint32_t>(material.clampU) << 1 | static_cast<uint32_t>(material.clampV))
        .Add(material.pictures).Add(material.glow).Add(material.tint)
        .Add(light.skyAmbient).Add(light.horizonAmbient).Add(light.groundAmbient).Add(light.sunColour).Add(light.highlight).Add(light.fogs).Add(light.fogCount).Add(light.fogShare)
        .Add(item.drawnShare).Add(item.paneShare);

    Kept& kept = this->m_kept[{ item.building, item.batch, this->m_picture }];
    const bool isDrawn = kept.number && kept.shownIn == this->m_submission;

    if (!kept.number || kept.words != words) {
        if (isDrawn) {
            // The same batch twice in a picture, not the same way.
            this->m_numbers.Free(kept.number, 1, *this->m_frames);
            kept.number = 0;
        }

        if (!kept.number) {
            kept.number = this->m_numbers.Take(1, *this->m_frames);
        }

        const bool isWritten = kept.number && this->ReserveRecords(kept.number + 1) && this->WriteItem(item, kept.number, place, kept.surface);

        if (!isWritten) {
            if (kept.number) {
                this->m_numbers.Free(kept.number, 1, *this->m_frames);
            }

            this->m_kept.erase({ item.building, item.batch, this->m_picture });
            return 0;
        }

        kept.words = words;
    }

    own = kept.surface;

    // It holds directions as the camera sees them.
    if (hasOwnLight && !this->WriteLight(item, kept.number, own)) {
        return 0;
    }

    kept.shownIn = this->m_submission;
    return kept.number;
}

bool Buildings::WriteItem(const BuildingItem& item, uint32_t number, uint32_t place, DrawFields& surface) {
    const PictureMemory& memory = this->m_pictures[this->m_picture];
    const Modern::BuildingMaterial& material = *item.material;
    const VkDeviceAddress blocks = this->BlockAddress(number);
    const std::span<uint8_t> toBlocks = this->Write(this->m_pages[number / PAGE_ITEMS], static_cast<VkDeviceSize>(number % PAGE_ITEMS) * ITEM_BYTES, OWN_LIGHT);
    const std::span<uint8_t> toPixel = this->Write(this->m_pixelRecords.Memory(), static_cast<VkDeviceSize>(number) * Modern::RECORD_BYTES, Modern::RECORD_BYTES);
    const std::span<uint8_t> toVertex = this->Write(this->m_vertexRecords.Memory(), static_cast<VkDeviceSize>(number) * Modern::RECORD_BYTES, Modern::RECORD_BYTES);

    if (toBlocks.empty() || toPixel.empty() || toVertex.empty()) {
        return false;
    }

    std::array<std::byte, Modern::BUILDING_SURFACE_BYTES> surfaceBlock;
    surface = {};

    if (Modern::FillBuildingSurface(this->m_frame, *item.light, material, this->m_quality, surfaceBlock, item.drawnShare, item.paneShare)) {
        surface.Take(FieldBlock::Surface, surfaceBlock);
        std::ranges::copy(surfaceBlock, Bytes(toBlocks, SURFACE, Modern::BUILDING_SURFACE_BYTES).begin());
    }

    Modern::FillBuildingMaterial(material, this->m_quality, Bytes(toBlocks, MATERIAL, Modern::BUILDING_MATERIAL_BYTES));
    Modern::FillBuildingCoordinates(material, this->m_quality, Bytes(toBlocks, COORDINATES, Modern::BUILDING_COORDINATES_BYTES));

    Modern::BuildingPixelBlocks pixel;
    pixel.surface = blocks + SURFACE;
    pixel.material = blocks + MATERIAL;
    pixel.cells = memory.view.address + CELLS;
    pixel.scene = memory.view.address + SCENE;
    pixel.screen = memory.view.address + SCREEN;
    pixel.extraLight = memory.view.address + EXTRA_LIGHT;
    pixel.light = Modern::BuildingLightIsOwn(*item.light, material) ? blocks + OWN_LIGHT : memory.view.address + LIGHT;
    pixel.shadows = memory.view.address + SHADOWS;
    pixel.unread = memory.view.address + UNREAD;
    Modern::BuildingVertexBlocks vertex;
    vertex.places = memory.places.address + static_cast<VkDeviceAddress>(place) * PLACE_BYTES;
    vertex.coordinates = blocks + COORDINATES;
    vertex.projection = memory.view.address + PROJECTION;
    vertex.unread = memory.view.address + UNREAD;
    this->m_written++;
    return Modern::FillBuildingPixelRecord(this->m_frame, material, this->m_quality, pixel, std::as_writable_bytes(toPixel)) && Modern::FillBuildingVertexRecord(this->m_frame, vertex, std::as_writable_bytes(toVertex));
}

bool Buildings::WriteLight(const BuildingItem& item, uint32_t number, DrawFields& own) {
    const std::span<uint8_t> to = this->Write(this->m_pages[number / PAGE_ITEMS], static_cast<VkDeviceSize>(number % PAGE_ITEMS) * ITEM_BYTES + OWN_LIGHT, Modern::BUILDING_LIGHT_BYTES);
    std::array<std::byte, Modern::BUILDING_LIGHT_BYTES> block;

    if (to.empty() || !Modern::FillBuildingLight(this->m_frame, *item.light, *item.material, block)) {
        return false;
    }

    own.Take(FieldBlock::Light, block);
    std::ranges::copy(block, std::as_writable_bytes(to).begin());
    return true;
}

bool Buildings::WriteView() {
    const std::span<uint8_t> view = this->Write(this->m_pictures[this->m_picture].view, 0, VIEW_BYTES);

    if (view.empty()) {
        return false;
    }

    // Filled apart, for the values in it to be read back.
    std::array<uint8_t, VIEW_BYTES> to = {};
    const bool isCarried = this->m_quality.localLights && std::ranges::any_of(this->m_lamps, [](const Modern::BuildingLamp& lamp) { return lamp.bearerReach > 0.0f; });
    const bool hasBearers = isCarried && this->MakeBearerCells(this->m_pictures[this->m_picture]);

    if (!this->m_pictures[this->m_picture].set) {
        return false;
    }

    const bool hasLamps = this->WriteLamps();
    this->m_hasBearerCells = hasLamps && hasBearers && this->WriteBearerLamps(Bytes(to, BEARER_CELLS, Modern::BUILDING_CELLS_BYTES));
    const bool isFilled = Modern::FillBuildingScene(this->m_frame, Bytes(to, SCENE, Modern::BUILDING_SCENE_BYTES)) && Modern::FillBuildingExtraLight(this->m_frame, Bytes(to, EXTRA_LIGHT, Modern::BUILDING_EXTRA_LIGHT_BYTES))
        && Modern::FillBuildingLight(this->m_frame, {}, {}, Bytes(to, LIGHT, Modern::BUILDING_LIGHT_BYTES)) && Modern::FillBuildingProjection(this->m_frame, Bytes(to, PROJECTION, Modern::BUILDING_PROJECTION_BYTES))
        && Modern::FillBuildingScreen(this->m_frame, Bytes(to, SCREEN, Modern::BUILDING_SCREEN_BYTES)) && Modern::FillBuildingCells(this->m_cellsOfView, hasLamps, Bytes(to, CELLS, Modern::BUILDING_CELLS_BYTES))
        && Modern::FillBuildingShadows(this->m_frame, this->m_sunMaps.Shadows(this->m_frame.frame), Bytes(to, SHADOWS, Modern::BUILDING_SHADOWS_BYTES));

    if (!isFilled) {
        return false;
    }

    this->m_fields = {};
    this->m_fields.Take(FieldBlock::Cells, Bytes(to, CELLS, Modern::BUILDING_CELLS_BYTES));
    this->m_fields.Take(FieldBlock::Scene, Bytes(to, SCENE, Modern::BUILDING_SCENE_BYTES));
    this->m_fields.Take(FieldBlock::ExtraLight, Bytes(to, EXTRA_LIGHT, Modern::BUILDING_EXTRA_LIGHT_BYTES));
    this->m_fields.Take(FieldBlock::Light, Bytes(to, LIGHT, Modern::BUILDING_LIGHT_BYTES));
    this->m_fields.Take(FieldBlock::Shadows, Bytes(to, SHADOWS, Modern::BUILDING_SHADOWS_BYTES));
    this->m_bearerFields = {};
    this->m_bearerFields.Take(FieldBlock::Cells, Bytes(to, BEARER_CELLS, Modern::BUILDING_CELLS_BYTES));
    std::ranges::copy(to, view.begin());
    return true;
}

bool Buildings::WriteLamps() {
    PictureMemory& memory = this->m_pictures[this->m_picture];

    if (this->m_lamps.empty() || !this->m_quality.localLights) {
        return false;
    }

    this->m_cells.resize(LampCellWords(this->m_cellsOfView));
    // The rows count from the bottom, whichever way up the card draws.
    Modern::Frame frame = this->m_frame.frame;
    frame.viewToClip = TurnOver(frame.viewToClip);
    const LampSlices slices = FillLampCells(frame, this->m_cellsOfView, this->m_lamps, this->m_cells);

    if (slices.first == slices.last) {
        return false;
    }

    // What the last picture named and this one does not is written over too.
    const bool hadAny = memory.slices.first != memory.slices.last;
    const uint32_t first = hadAny ? std::min(slices.first, memory.slices.first) : slices.first;
    const uint32_t last = std::max(slices.last, memory.slices.last);
    const std::span<uint8_t> toLamps = this->Write(memory.lamps, 0, this->m_lamps.size() * Modern::BUILDING_LAMP_BYTES);
    const std::span<uint8_t> toCells = this->Write(memory.cells, static_cast<VkDeviceSize>(first) * SLICE_WORDS * sizeof(uint32_t), static_cast<size_t>(last - first) * SLICE_WORDS * sizeof(uint32_t));

    if (toLamps.empty() || toCells.empty()) {
        return false;
    }

    for (size_t i = 0; i < this->m_lamps.size(); i++) {
        const std::span<std::byte> to = Bytes(toLamps, static_cast<uint32_t>(i * Modern::BUILDING_LAMP_BYTES), Modern::BUILDING_LAMP_BYTES);
        // The grid of the fog takes its lamps from the same list.
        this->m_quality.fogGrid ? Modern::FillFogLamp(this->m_frame, this->m_lamps[i], to) : Modern::FillBuildingLamp(this->m_frame, this->m_lamps[i], to);
    }

    std::ranges::copy(std::as_bytes(std::span(this->m_cells).subspan(static_cast<size_t>(first) * SLICE_WORDS, static_cast<size_t>(last - first) * SLICE_WORDS)), std::as_writable_bytes(toCells).begin());
    memory.slices = slices;
    return true;
}

bool Buildings::MakeBearerCells(PictureMemory& memory) {
    if (memory.cells.size >= ALL_CELLS_BYTES) {
        return true;
    }

    if (this->RefusedIn() == this->m_submission || this->m_context->m_properties.limits.maxTexelBufferElements < ALL_CELLS_BYTES / sizeof(uint32_t)) {
        return false;
    }

    Buffer cells = this->m_context->CreateBuffer(ALL_CELLS_BYTES, VK_BUFFER_USAGE_UNIFORM_TEXEL_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, BufferMemory::Device, "Building lamp cells");
    VkBufferView cellsView = VK_NULL_HANDLE;

    if (cells.handle) {
        VkBufferViewCreateInfo view = { VK_STRUCTURE_TYPE_BUFFER_VIEW_CREATE_INFO };
        view.buffer = cells.handle;
        view.format = VK_FORMAT_R32_UINT;
        view.range = VK_WHOLE_SIZE;

        if (!Check(vkCreateBufferView(this->m_context->m_device, &view, nullptr, &cellsView), "vkCreateBufferView")) {
            cellsView = VK_NULL_HANDLE;
        }
    }

    if (!cellsView) {
        this->m_context->DestroyBuffer(cells);
        return false;
    }

    // What was drawn in this submission keeps the set and the lists it was drawn with.
    this->m_frames->Retire(memory.cellsView);
    this->m_frames->Retire(memory.cells);
    memory.cells = cells;
    memory.cellsView = cellsView;
    memory.slices = {};
    memory.bearerSlices = {};
    this->m_memoryVersion++;
    const VkCommandBuffer uploads = this->m_frames->Uploads();
    vkCmdFillBuffer(uploads, cells.handle, 0, VK_WHOLE_SIZE, 0);
    WaitForWrites(uploads);
    this->RenewSet(memory);
    return true;
}

bool Buildings::WriteBearerLamps(std::span<std::byte> block) {
    const Modern::BuildingCells cells = CellsOfBearers(this->m_cellsOfView);
    PictureMemory& memory = this->m_pictures[this->m_picture];
    this->m_bearerLamps.assign(this->m_lamps.begin(), this->m_lamps.end());

    // The numbers of the others stay theirs.
    for (Modern::BuildingLamp& lamp : this->m_bearerLamps) {
        lamp.end = lamp.bearerReach > 0.0f ? 0.0f : lamp.end;
    }

    this->m_bearerCells.resize(LampCellWords(cells));
    Modern::Frame frame = this->m_frame.frame;
    frame.viewToClip = TurnOver(frame.viewToClip);
    LampSlices slices = FillLampCells(frame, cells, this->m_bearerLamps, this->m_bearerCells);
    // Nothing is seen so near that it falls into those of the view.
    slices.first = std::max(slices.first, this->m_cellsOfView.slices);

    if (slices.first >= slices.last) {
        return Modern::FillBuildingCells(cells, false, block);
    }

    const bool hadAny = memory.bearerSlices.first != memory.bearerSlices.last;
    const uint32_t first = hadAny ? std::min(slices.first, memory.bearerSlices.first) : slices.first;
    const uint32_t last = std::max(slices.last, memory.bearerSlices.last);
    const std::span<uint8_t> to = this->Write(memory.cells, first * SLICE_BYTES, (last - first) * SLICE_BYTES);

    if (to.empty()) {
        return false;
    }

    std::ranges::copy(std::as_bytes(std::span(this->m_bearerCells).subspan(static_cast<size_t>(first) * SLICE_WORDS, static_cast<size_t>(last - first) * SLICE_WORDS)), std::as_writable_bytes(to).begin());
    memory.bearerSlices = slices;
    return Modern::FillBuildingCells(cells, true, block);
}

void Buildings::Update(std::chrono::steady_clock::time_point now) {
    constexpr std::chrono::seconds KEEP_UNUSED(10);

    if (!this->m_context) {
        return;
    }

    this->Sweep();

    // The water that was mirrored may be far behind while the view of the screen goes on.
    if (PictureMemory& mirror = this->m_pictures[MIRROR_PICTURE]; mirror.view.handle && now - this->m_lastMirrored >= KEEP_UNUSED) {
        this->ReleasePicture(mirror);
    }

    // The records come with the first memory of a picture, and go with it.
    if (this->m_isUsed || (!this->m_pixelRecords.Capacity() && !this->m_vertexRecords.Capacity() && !this->m_sunMaps.Bytes())) {
        this->m_isUsed = false;
        this->m_unusedSince.reset();
    } else if (!this->m_unusedSince) {
        this->m_unusedSince = now;
    } else if (now - *this->m_unusedSince >= KEEP_UNUSED) {
        this->ReleaseMemory();
    }
}

void Buildings::ReleasePicture(PictureMemory& memory) {
    if (memory.set) {
        this->m_oldSets.push_back({ this->m_frames->Current(), memory.set });
        memory.set = VK_NULL_HANDLE;
    }

    this->m_frames->Retire(memory.cellsView);
    memory.cellsView = VK_NULL_HANDLE;

    for (Buffer* const buffer : { &memory.view, &memory.places, &memory.lamps, &memory.cells }) {
        this->m_frames->Retire(*buffer);
    }

    memory.slices = {};
    memory.bearerSlices = {};
    // The records that are kept name places in it, and so do the lists of who shares its scene.
    memory.frameVersion++;
    this->m_memoryVersion++;
}

void Buildings::ReleaseMemory() {
    this->m_scene.submission = 0;

    for (PictureMemory& memory : this->m_pictures) {
        this->ReleasePicture(memory);
    }

    for (Buffer& page : this->m_pages) {
        this->m_frames->Retire(page);
    }

    this->m_pages.clear();
    this->m_pixelRecords.Retire(*this->m_frames);
    this->m_vertexRecords.Retire(*this->m_frames);
    this->m_sunMaps.Leave();
    // They name places in the memory that goes: the next one has none that is still read.
    this->m_kept.clear();
    this->m_placeOf.clear();
    this->m_numbers.Create(1, MOST_ITEMS - 1);
    this->m_placeNumbers.Create(1, MOST_PLACES - 1);
    this->m_drawn.clear();
    this->m_unusedSince.reset();
}

void Buildings::Sweep() {
    const uint64_t submission = this->m_frames->Current();

    if (submission < this->m_sweptIn + SWEEP_EVERY) {
        return;
    }

    this->m_sweptIn = submission;
    const auto sweep = [this, submission](auto& all, SlotRuns& numbers, auto&& countOf) {
        std::erase_if(all, [&](const auto& entry) {
            const bool isOld = entry.second.shownIn + KEPT_FOR < submission;

            if (isOld && entry.second.number) {
                numbers.Free(entry.second.number, countOf(entry.second), *this->m_frames);
            }

            return isOld;
        });
    };
    sweep(this->m_kept, this->m_numbers, [](const Kept&) { return 1u; });
    sweep(this->m_placeOf, this->m_placeNumbers, [](const Place& place) { return place.slots; });
}

void Buildings::ShareScene() {
    if (this->m_context) {
        this->m_sharedIn = this->m_frames->Current();
    }
}

const SceneOfPicture* Buildings::Scene() const {
    return this->m_context && this->m_scene.submission && this->m_scene.submission == this->m_frames->Current() ? &this->m_scene : nullptr;
}

bool Buildings::CanDraw(uint32_t item) const {
    return item < this->m_drawn.size() && this->m_drawn[item].pipeline && this->m_submission == this->m_frames->Current();
}

void Buildings::SetAside() {
    Current& aside = this->m_aside;
    aside.submission = this->m_submission;
    aside.picture = this->m_picture;
    aside.isMirrored = this->m_isMirrored;
    aside.quality = this->m_quality;
    aside.ways = this->m_ways;
    aside.targets = this->m_targets;
    aside.passes = this->m_passes;
    aside.prepassTargets = this->m_prepassTargets;
    aside.choices = this->m_choices;
    aside.drawn.swap(this->m_drawn);
    aside.scene = this->m_scene;
    this->m_drawn.clear();
    this->m_scene.submission = 0;
}

bool Buildings::TakeBack() {
    Current& aside = this->m_aside;
    const bool isGood = this->m_context && aside.submission && aside.submission == this->m_frames->Current() && this->m_pictures[aside.picture].set;

    if (isGood) {
        this->m_picture = aside.picture;
        this->m_isMirrored = aside.isMirrored;
        this->m_quality = aside.quality;
        this->m_ways = aside.ways;
        this->m_targets = aside.targets;
        this->m_passes = aside.passes;
        this->m_prepassTargets = aside.prepassTargets;
        this->m_choices = aside.choices;
        this->m_drawn.swap(aside.drawn);
        this->m_scene = aside.scene;
    }

    aside.submission = 0;
    aside.drawn.clear();
    return isGood;
}

void Buildings::Begin(VkCommandBuffer commands) {
    this->m_bound = {};
    vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, this->m_bindless->RecordsLayout(), GXVK_RECORDS_SET, 1, &this->m_pictures[this->m_picture].set, 0, nullptr);
}

void Buildings::Draw(VkCommandBuffer commands, uint32_t item) {
    if (!this->CanDraw(item)) {
        return;
    }

    const Drawn& drawn = this->m_drawn[item];
    const bool isOther = this->m_bound.pipeline != drawn.pipeline;

    if (isOther) {
        vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, drawn.pipeline);
    }

#ifdef TOUNDRA_DEBUG_FEATURES
    FoldCheck::Get().NoteDraw(drawn.pipeline, this->m_pixelRecords.Memory().address + static_cast<VkDeviceAddress>(drawn.number) * Modern::RECORD_BYTES, isOther);
#endif

    for (uint32_t i = 0; i < STREAMS; i++) {
        const BuildingStream& stream = drawn.streams[i];
        const BuildingStream& bound = this->m_bound.streams[i];

        if (bound.buffer != stream.buffer || bound.offset != stream.offset || bound.stride != stream.stride) {
            vkCmdBindVertexBuffers2(commands, i, 1, &stream.buffer, &stream.offset, nullptr, &stream.stride);
        }
    }

    if (this->m_bound.indices != drawn.indices) {
        vkCmdBindIndexBuffer(commands, drawn.indices, 0, VK_INDEX_TYPE_UINT16);
    }

    vkCmdPushConstants(commands, this->m_bindless->RecordsLayout(), Bindless::PUSH_STAGES, Modern::RECORD_NUMBER_PUSH_OFFSET, sizeof(drawn.number), &drawn.number);
    vkCmdDrawIndexed(commands, drawn.indexCount, drawn.placeCount, drawn.firstIndex, 0, 0);
    this->m_bound = drawn;
}

void Buildings::DrawPrepass(VkCommandBuffer commands, uint32_t item) {
    if (!this->IsInPrepass(item)) {
        return;
    }

    Drawn drawn = this->m_drawn[item];
    drawn.pipeline = drawn.prepass;

    if (this->m_bound.pipeline != drawn.pipeline) {
        vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, drawn.pipeline);
    }

    for (uint32_t i = 0; i < STREAMS; i++) {
        const BuildingStream& stream = drawn.streams[i];
        const BuildingStream& bound = this->m_bound.streams[i];

        if (bound.buffer != stream.buffer || bound.offset != stream.offset || bound.stride != stream.stride) {
            vkCmdBindVertexBuffers2(commands, i, 1, &stream.buffer, &stream.offset, nullptr, &stream.stride);
        }
    }

    if (this->m_bound.indices != drawn.indices) {
        vkCmdBindIndexBuffer(commands, drawn.indices, 0, VK_INDEX_TYPE_UINT16);
    }

    vkCmdPushConstants(commands, this->m_bindless->RecordsLayout(), Bindless::PUSH_STAGES, Modern::RECORD_NUMBER_PUSH_OFFSET, sizeof(drawn.number), &drawn.number);
    vkCmdDrawIndexed(commands, drawn.indexCount, drawn.placeCount, drawn.firstIndex, 0, 0);
    this->m_bound = drawn;
}

void Buildings::PrepareSunAlone(const SunMapsView& sun) {
    if (this->m_context && !this->HasSunInSubmission()) {
        this->m_sunIn = this->m_frames->Current();
        this->m_sunMaps.Prepare(sun);
        // They go with the rest, some seconds after the last frame that asked for them.
        this->m_isUsed = true;
    }
}

Buildings::Use Buildings::InUse() const {
    Use use;
    use.bytes = this->m_pixelRecords.Memory().size + this->m_vertexRecords.Memory().size + this->m_constants.size;

    for (const Buffer& page : this->m_pages) {
        use.bytes += page.size;
    }

    for (const PictureMemory& memory : this->m_pictures) {
        use.bytes += memory.view.size + memory.places.size + memory.lamps.size + memory.cells.size;
    }

    use.bytes += this->m_sunMaps.Bytes();
    use.items = static_cast<uint32_t>(this->m_kept.size());
    use.pipelinesWaiting = this->m_maker.Waiting();
    use.written = this->m_written;
    return use;
}

} // namespace GxVk
