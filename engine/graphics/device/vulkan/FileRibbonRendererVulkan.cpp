#include "engine/graphics/device/vulkan/FileRibbonRendererVulkan.h"
#include <algorithm>
#include <array>
#include <cstring>
#include <iterator>
#include <numeric>
#include "engine/base/Jobs.h"
#include "engine/graphics/device/CGxDevice.h"
#include "engine/graphics/device/GxPerf.h"
#include "engine/graphics/device/modern-programs/Layout.h"
#include "engine/graphics/device/vulkan/BuildingRendererVulkan.h"
#include "engine/graphics/device/vulkan/CGxDeviceVulkan.h"
#include "engine/graphics/device/vulkan/DrawState.h"
#include "engine/graphics/device/vulkan/ScreenPassRendererVulkan.h"
#include "engine/graphics/device/vulkan/ViewportRect.h"
#include "engine/graphics/device/vulkan/WorldRendererVulkan.h"
#include "engine/graphics/device/world-programs/GroundRecords.h"

using namespace GxVk;

namespace {

namespace Modern = ModernPrograms;

constexpr size_t PART_ALIGNMENT = 64;
/// Of a submission, record 0 aside.
constexpr uint32_t MOST_RECORDS = 4 * FileRibbonRendererVulkan::MOST_PARTS;
constexpr uint32_t SETS = 8;
constexpr VkDeviceSize FIRST_BYTES = 256 * 1024;
constexpr VkDeviceSize MOST_BYTES = 128 * 1024 * 1024;

constexpr size_t Aligned(size_t bytes) {
    return (bytes + PART_ALIGNMENT - 1) & ~(PART_ALIGNMENT - 1);
}

constexpr size_t NUMBERS_BYTES = Aligned(Modern::RIBBON_MOST_VERTICES * sizeof(uint32_t));
constexpr size_t LOOK_BYTES = Aligned(Modern::RIBBON_LOOK_BYTES);
constexpr size_t CURVE_BYTES = Aligned(Modern::RIBBON_CURVE_BYTES);
constexpr size_t PIXEL_BYTES = Aligned(Modern::RIBBON_PIXEL_BYTES);

static_assert(Modern::RECORDS_SET == GXVK_RECORDS_SET && Modern::RECORDS_BINDING == GXVK_PIXEL_RECORDS_BINDING && Modern::VERTEX_RECORDS_BINDING == GXVK_VERTEX_RECORDS_BINDING);

/// What multiplies what is behind it would turn it black where its edge fades.
bool HasSoftEdge(Modern::ModelBlend blend) {
    return blend >= Modern::ModelBlend::Blended && blend != Modern::ModelBlend::Multiplied && blend != Modern::ModelBlend::MultipliedTwice;
}

/// What is not blended, but while it fades.
bool IsMixed(const FileRibbonDraw& draw) {
    return draw.fades && draw.blend <= Modern::ModelBlend::CutOut;
}

void SetBlend(PipelineDesc& desc, Modern::ModelBlend blend) {
    desc.blend = blend >= Modern::ModelBlend::Blended;

    switch (blend) {
        case Modern::ModelBlend::Blended:
            desc.source = VK_BLEND_FACTOR_SRC_ALPHA;
            desc.destination = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
            break;

        case Modern::ModelBlend::AddedWhole:
            desc.source = VK_BLEND_FACTOR_ONE;
            desc.destination = VK_BLEND_FACTOR_ONE;
            break;

        case Modern::ModelBlend::Added:
            desc.source = VK_BLEND_FACTOR_SRC_ALPHA;
            desc.destination = VK_BLEND_FACTOR_ONE;
            break;

        case Modern::ModelBlend::Multiplied:
            desc.source = VK_BLEND_FACTOR_DST_COLOR;
            desc.destination = VK_BLEND_FACTOR_ZERO;
            break;

        case Modern::ModelBlend::MultipliedTwice:
            desc.source = VK_BLEND_FACTOR_DST_COLOR;
            desc.destination = VK_BLEND_FACTOR_SRC_COLOR;
            break;

        case Modern::ModelBlend::AddedOver:
            desc.source = VK_BLEND_FACTOR_ONE;
            desc.destination = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
            break;

        default:
            break;
    }
}

/**
 * The clip space of the ribbons: y up, as their programs look for what is behind a soft edge, with the half pixel in the places and not in
 * the viewport, so that they look at the middle of a pixel.
 *
 * @param viewToClip  of the pictures of this device, turned over
 */
Modern::Matrix ClipOf(const Modern::Matrix& viewToClip, const VkViewport& viewport) {
    Modern::Matrix clip = TurnOver(viewToClip);

    for (uint32_t row = 0; row < 4; row++) {
        const float w = clip.m[row * 4 + 3];
        clip.m[row * 4] += w * 2.0f * ViewportRect::HALF_PIXEL / viewport.width;
        clip.m[row * 4 + 1] -= w * 2.0f * ViewportRect::HALF_PIXEL / viewport.height;
    }

    return clip;
}

/// The viewport for the places of ClipOf: the same pixels as `viewport`.
VkViewport TurnedOver(const VkViewport& viewport) {
    return { viewport.x - ViewportRect::HALF_PIXEL, viewport.y - ViewportRect::HALF_PIXEL + viewport.height, viewport.width, -viewport.height, viewport.minDepth, viewport.maxDepth };
}

} // namespace

FileRibbonRendererVulkan::FileRibbonRendererVulkan(CGxDeviceVulkan& device)
    : m_device(device), m_pixelRecords(Modern::RECORD_BYTES, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, "Ribbon pixel records"), m_vertexRecords(Modern::RECORD_BYTES, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, "Ribbon vertex records") {}

FileRibbonRendererVulkan::~FileRibbonRendererVulkan() {
    this->Destroy();
}

void FileRibbonRendererVulkan::Create() {
    this->m_maker.Create(this->m_device.m_pipelines);
    this->m_created = true;
}

void FileRibbonRendererVulkan::Destroy() {
    if (!this->m_created) {
        return;
    }

    Context& context = this->m_device.m_vk;
    this->m_maker.Destroy();
    vkDestroyDescriptorPool(context.m_device, this->m_pool, nullptr);
    context.DestroyBuffer(this->m_blocks);
    this->m_pixelRecords.Destroy(context);
    this->m_vertexRecords.Destroy(context);
    this->m_pool = VK_NULL_HANDLE;
    this->m_sets.clear();
    this->m_choices.clear();
    this->m_targetsSeen.clear();
    this->m_drawn.clear();
    this->m_set = VK_NULL_HANDLE;
    this->m_submission = 0;
    this->m_blocksUsed = 0;
    this->m_isUsed = false;
    this->m_unusedSince.reset();
    this->m_hasNone = false;
    this->m_created = false;
}

void FileRibbonRendererVulkan::ReleaseMemory() {
    Frames& frames = this->m_device.m_frames;
    // What was recorded reads them until its submission has run.
    frames.Retire(this->m_blocks);
    this->m_pixelRecords.Retire(frames);
    this->m_vertexRecords.Retire(frames);

    // The sets name what is gone: each is written again before it is bound.
    for (Set& set : this->m_sets) {
        set.pixelRecords = set.vertexRecords = VK_NULL_HANDLE;
    }

    this->m_blocksUsed = 0;
    this->m_drawn = {};
    this->m_set = VK_NULL_HANDLE;
    this->m_unusedSince.reset();
}

bool FileRibbonRendererVulkan::HoldsMemory() const {
    return this->m_blocks.handle || this->m_pixelRecords.Capacity() || this->m_vertexRecords.Capacity();
}

void FileRibbonRendererVulkan::Update() {
    constexpr std::chrono::seconds KEEP_UNUSED(10);

    if (!this->m_created) {
        return;
    }

    const auto now = std::chrono::steady_clock::now();

    if (this->m_isUsed || !this->HoldsMemory()) {
        this->m_isUsed = false;
        this->m_unusedSince.reset();
    } else if (!this->m_unusedSince) {
        this->m_unusedSince = now;
    } else if (now - *this->m_unusedSince >= KEEP_UNUSED) {
        this->ReleaseMemory();
    }
}

bool FileRibbonRendererVulkan::HasPrograms() {
    return this->m_created && this->m_device.m_context && this->m_device.m_translated && (!this->m_hasNone || this->m_device.m_frames.Current() >= this->m_askedIn + ASK_EVERY);
}

bool FileRibbonRendererVulkan::HasFrame() const {
    return this->m_created && this->m_device.m_context && this->m_device.m_world->CanRecord() && this->m_device.m_buildings->Buildings().Scene();
}

bool FileRibbonRendererVulkan::Refuses(uint32_t textures, Modern::ModelBlend blend) {
    FileRibbonDraw draw;
    draw.look.textures = textures;
    draw.blend = blend;
    this->m_targets = this->m_device.m_world->CurrentFormats();
    return this->FindChoice(draw, false).state == State::Refused;
}

Modern::RibbonRoom FileRibbonRendererVulkan::Room() const {
    const uint32_t next = this->m_submission == this->m_device.m_frames.Current() ? this->m_nextRecord : 1;
    return { MOST_CURVES, std::min(MOST_PARTS, MOST_RECORDS - next) };
}

FileRibbonRendererVulkan::State FileRibbonRendererVulkan::FindPipeline(const FileRibbonDraw& draw, bool canBeSoft, Drawn& drawn) {
    const bool isSoft = canBeSoft && draw.look.softEdge && HasSoftEdge(draw.blend);
    Choice choice = this->FindChoice(draw, isSoft);
    drawn.isSoft = isSoft;

    // A hard edge until the soft one is there.
    if (isSoft && choice.state != State::Ready) {
        choice = this->FindChoice(draw, false);
        drawn.isSoft = false;
    }

    if (choice.state != State::Ready) {
        return choice.state;
    }

    WorldTables& tables = this->m_device.m_world->Tables();

    for (uint32_t texture = 0; texture < Modern::RibbonTextures(draw.look.textures); texture++) {
        if (!tables.TextureSlot(draw.textures[texture] & GXVK_TEXTURE_NUMBER_MASK)) {
            return State::Loading;
        }
    }

    drawn.pipeline = choice.pipeline;
    return State::Ready;
}

FileRibbonRendererVulkan::Choice FileRibbonRendererVulkan::FindChoice(const FileRibbonDraw& draw, bool isSoft) {
    auto seen = std::ranges::find(this->m_targetsSeen, this->m_targets);

    if (seen == this->m_targetsSeen.end()) {
        this->m_targetsSeen.push_back(this->m_targets);
        seen = this->m_targetsSeen.end() - 1;
    }

    const uint32_t textures = Modern::RibbonTextures(draw.look.textures);
    const Modern::ModelBlend blend = IsMixed(draw) ? Modern::ModelBlend::Blended : draw.blend;
    const uint64_t key = static_cast<uint64_t>(textures) | static_cast<uint64_t>(blend) << 2 | static_cast<uint64_t>(isSoft) << 8 | static_cast<uint64_t>(seen - this->m_targetsSeen.begin()) << 9;
    auto found = std::ranges::find(this->m_choices, key, &Choice::key);

    if (found == this->m_choices.end()) {
        this->m_choices.push_back({ key });
        found = this->m_choices.end() - 1;
    }

    Choice& choice = *found;
    const uint64_t now = this->m_device.m_frames.Current();
    const bool wasRefused = choice.state == State::Refused;

    if (choice.state == State::Ready || (choice.isAsked && choice.askedIn == now) || (wasRefused && now < choice.askedIn + ASK_EVERY)) {
        return choice;
    }

    choice.isAsked = true;
    choice.askedIn = now;

    if (choice.found.state != FoundPrograms::State::Ready) {
        choice.found = FindPlayerPrograms(*this->m_device.m_translated, this->m_maker, Modern::RibbonPrograms(textures, isSoft));
    }

    bool isRefused = choice.found.state == FoundPrograms::State::Never;

    if (choice.found.state == FoundPrograms::State::Ready) {
        PipelineDesc desc;
        desc.vertex = choice.found.vertex;
        desc.pixel = choice.found.pixel;
        desc.records = true;
        desc.attributeCount = 1;
        desc.attributes[0] = { 0, 0, 0, VK_FORMAT_R32_UINT };
        desc.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
        desc.SetTargets(this->m_targets);
        SetBlend(desc, blend);
        choice.pipeline = this->m_maker.Get(desc, &isRefused);
    }

    choice.state = choice.pipeline ? State::Ready : isRefused ? State::Refused : State::Loading;

    // One that is refused with a soft edge is drawn with a hard one.
    if (choice.state == State::Refused && !isSoft && !this->m_said) {
        this->m_said = true;
        CGxDevice::Log("Vulkan: ribbons of the newer models are drawn by the programs of the game. The first kind: %u textures and blend %u, its programs are missing or refused", textures, static_cast<uint32_t>(blend));
    }

    this->m_askedIn = now;
    this->m_hasNone = std::ranges::all_of(this->m_choices, [](const Choice& one) { return one.found.state == FoundPrograms::State::Never; });
    return choice;
}

VkDescriptorSet FileRibbonRendererVulkan::FindSet() {
    Frames& frames = this->m_device.m_frames;
    Set* free = nullptr;

    if (!this->m_pool) {
        constexpr std::array<VkDescriptorPoolSize, 2> SIZES = Bindless::RecordsPoolSizes(SETS);
        VkDescriptorPoolCreateInfo pool = { VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
        pool.maxSets = SETS;
        pool.poolSizeCount = static_cast<uint32_t>(SIZES.size());
        pool.pPoolSizes = SIZES.data();

        if (!Check(vkCreateDescriptorPool(this->m_device.m_vk.m_device, &pool, nullptr, &this->m_pool), "vkCreateDescriptorPool")) {
            return VK_NULL_HANDLE;
        }
    }

    for (Set& set : this->m_sets) {
        if (set.pixelRecords && set.pixelRecords == this->m_pixelRecords.Memory().handle && set.vertexRecords == this->m_vertexRecords.Memory().handle) {
            set.usedIn = this->m_submission;
            return set.set;
        }

        // One that no submission under way was drawn with.
        if (set.usedIn != this->m_submission && frames.Done(set.usedIn) && (!free || set.usedIn < free->usedIn)) {
            free = &set;
        }
    }

    if (!free) {
        if (this->m_sets.size() == SETS) {
            return VK_NULL_HANDLE;
        }

        const VkDescriptorSetLayout setLayout = this->m_device.m_bindless.RecordsSetLayout();
        VkDescriptorSetAllocateInfo info = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
        info.descriptorPool = this->m_pool;
        info.descriptorSetCount = 1;
        info.pSetLayouts = &setLayout;
        VkDescriptorSet set = VK_NULL_HANDLE;

        if (!Check(vkAllocateDescriptorSets(this->m_device.m_vk.m_device, &info, &set), "vkAllocateDescriptorSets")) {
            return VK_NULL_HANDLE;
        }

        free = &this->m_sets.emplace_back();
        free->set = set;
    }

    // The ribbon programs know no lamp: the bindings of the lamps stay empty.
    const VkDescriptorBufferInfo buffers[] = { { this->m_pixelRecords.Memory().handle, 0, VK_WHOLE_SIZE }, { this->m_vertexRecords.Memory().handle, 0, VK_WHOLE_SIZE } };
    constexpr uint32_t BINDINGS[] = { GXVK_PIXEL_RECORDS_BINDING, GXVK_VERTEX_RECORDS_BINDING };
    VkWriteDescriptorSet writes[std::size(BINDINGS)] = {};

    for (uint32_t i = 0; i < std::size(BINDINGS); i++) {
        writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[i].dstSet = free->set;
        writes[i].dstBinding = BINDINGS[i];
        writes[i].descriptorCount = 1;
        writes[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        writes[i].pBufferInfo = &buffers[i];
    }

    vkUpdateDescriptorSets(this->m_device.m_vk.m_device, static_cast<uint32_t>(std::size(writes)), writes, 0, nullptr);
    free->pixelRecords = buffers[0].buffer;
    free->vertexRecords = buffers[1].buffer;
    free->usedIn = this->m_submission;
    return free->set;
}

std::span<std::byte> FileRibbonRendererVulkan::Allocate(size_t bytes, VkDeviceSize& offset) {
    Frames& frames = this->m_device.m_frames;

    if (!this->m_blocks.handle || this->m_blocksUsed + bytes > this->m_blocks.size) {
        if (bytes > MOST_BYTES) {
            return {};
        }

        const VkDeviceSize wanted = std::min(std::max<VkDeviceSize>({ FIRST_BYTES, this->m_blocks.size * 2, bytes }), MOST_BYTES);

        // What was recorded reads the old memory until the submission has run.
        if (this->m_blocks.handle) {
            frames.Retire(this->m_blocks);
            this->m_blocks = {};
        }

        this->m_blocks = this->m_device.m_vk.CreateBuffer(wanted, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, BufferMemory::Device, "Ribbon blocks");
        this->m_blocksUsed = 0;

        if (!this->m_blocks.handle) {
            return {};
        }
    }

    if (!this->m_waited) {
        this->m_waited = true;
        WaitForDraws(frames.Uploads());
    }

    const std::span<uint8_t> memory = CopyTo(frames, frames.Uploads(), this->m_blocks, this->m_blocksUsed, static_cast<uint32_t>(bytes));

    if (memory.empty()) {
        return {};
    }

    offset = this->m_blocksUsed;
    this->m_blocksUsed += bytes;
    return std::as_writable_bytes(memory);
}

uint32_t FileRibbonRendererVulkan::Prepare(const FileRibbonView& view) {
    JOBS_ASSERT_SERIAL();
    WorldRendererVulkan& world = *this->m_device.m_world;
    Frames& frames = this->m_device.m_frames;
    const uint32_t count = static_cast<uint32_t>(view.draws.size());
    this->m_drawn.assign(count, {});
    this->m_parts.clear();
    this->m_counts = {};
    this->m_set = VK_NULL_HANDLE;
    const SceneOfPicture* const scene = this->HasFrame() ? this->m_device.m_buildings->Buildings().Scene() : nullptr;

    if (!scene || !count) {
        this->m_counts.notReady = count;
        return 0;
    }

    if (this->m_submission != frames.Current()) {
        this->m_submission = frames.Current();
        this->m_nextRecord = 1;
        this->m_waited = false;
        this->m_blocksUsed = 0;
    }

    this->m_isUsed = true;
    this->m_targets = world.CurrentFormats();
    WorldTables& tables = world.Tables();
    const ScreenPassRendererVulkan::ViewDepth depth = this->m_device.m_screenPasses->FindViewDepth();
    const VkViewport viewport = this->m_device.IViewport();
    // The programs take the whole picture of the depth for what their clip space covers.
    const bool coversTarget = viewport.x == ViewportRect::HALF_PIXEL && viewport.y == ViewportRect::HALF_PIXEL && viewport.width == static_cast<float>(this->m_device.m_targets.width) && viewport.height == static_cast<float>(this->m_device.m_targets.height);
    Modern::SceneFrame frame = scene->frame;
    frame.viewDepth = depth.picture;
    frame.nearestSampler = depth.picture ? depth.sampler : frame.nearestSampler;

    // Which are drawn, before anything is written: the records of a pass are one copy.
    uint32_t wanted = 0;
    uint32_t parts = 0;
    uint32_t curves = 0;

    for (uint32_t i = 0; i < count; i++) {
        const FileRibbonDraw& draw = view.draws[i];
        Drawn& drawn = this->m_drawn[i];
        const State state = this->FindPipeline(draw, depth.picture && coversTarget, drawn);
        this->m_counts.loading += state == State::Loading;
        this->m_counts.refused += state == State::Refused;

        if (state != State::Ready) {
            continue;
        }

        const Modern::RibbonCut& cut = view.cuts[i];

        if (!cut.partCount) {
            drawn.pipeline = VK_NULL_HANDLE;
            this->m_counts.notReady++;
            continue;
        }

        parts += cut.partCount;
        curves += Modern::RibbonCurves(cut.pieceCount);
        wanted++;
    }

    if (!wanted) {
        return 0;
    }

    // The scene of the buildings is made ready in the next frames too, even when no building is drawn.
    this->m_device.m_buildings->ShareScene();
    Context& context = this->m_device.m_vk;
    const uint32_t first = this->m_nextRecord;
    const VkBuffer pixelsBefore = this->m_pixelRecords.Memory().handle;
    const VkBuffer verticesBefore = this->m_vertexRecords.Memory().handle;
    const bool hasRoom = first + parts <= MOST_RECORDS && this->m_pixelRecords.Reserve(context, frames, first + parts, MOST_RECORDS) && this->m_vertexRecords.Reserve(context, frames, first + parts, MOST_RECORDS);

    // A buffer that has grown is another one, and a later one may be given the handle of one that is gone: no set is known to name
    // the records any more.
    if (pixelsBefore != this->m_pixelRecords.Memory().handle || verticesBefore != this->m_vertexRecords.Memory().handle) {
        for (Set& set : this->m_sets) {
            set.pixelRecords = set.vertexRecords = VK_NULL_HANDLE;
        }
    }

    VkDeviceSize blocksAt = 0;
    const std::span<std::byte> blocks = hasRoom ? this->Allocate(NUMBERS_BYTES + PIXEL_BYTES + parts * LOOK_BYTES + curves * CURVE_BYTES, blocksAt) : std::span<std::byte>();
    const std::span<uint8_t> pixelRecords = blocks.empty() ? std::span<uint8_t>() : this->m_pixelRecords.Write(frames, first, parts * Modern::RECORD_BYTES);
    const std::span<uint8_t> vertexRecords = pixelRecords.empty() ? std::span<uint8_t>() : this->m_vertexRecords.Write(frames, first, parts * Modern::RECORD_BYTES);
    this->m_set = vertexRecords.empty() ? VK_NULL_HANDLE : this->FindSet();

    if (!this->m_set) {
        this->m_counts.notReady += wanted;
        return 0;
    }

    this->m_nextRecord += parts;
    this->m_numbersAt = blocksAt;
    memset(blocks.data(), 0, blocks.size());
    std::array<uint32_t, Modern::RIBBON_MOST_VERTICES> numbers;
    std::iota(numbers.begin(), numbers.end(), 0u);
    memcpy(blocks.data(), numbers.data(), sizeof(numbers));
    size_t at = NUMBERS_BYTES;
    Modern::FillRibbonPixel(frame.frame.light.linear, blocks.subspan(at, Modern::RIBBON_PIXEL_BYTES));
    Modern::RibbonBlocks names;
    names.pixel = this->m_blocks.address + blocksAt + at;
    names.unread = scene->unread;
    at += PIXEL_BYTES;
    const Modern::Matrix toClip = ClipOf(frame.frame.viewToClip, viewport);
    uint32_t record = 0;

    for (uint32_t i = 0; i < count; i++) {
        Drawn& drawn = this->m_drawn[i];

        if (!drawn.pipeline) {
            continue;
        }

        const FileRibbonDraw& draw = view.draws[i];
        const Modern::RibbonCut& cut = view.cuts[i];
        Modern::RibbonLook look = draw.look;
        look.softEdge = drawn.isSoft;

        for (uint32_t texture = 0; texture < Modern::RibbonTextures(look.textures); texture++) {
            look.layers[texture].picture = tables.TextureSlot(draw.textures[texture] & GXVK_TEXTURE_NUMBER_MASK);
        }

        drawn.firstRecord = first + record;
        drawn.firstPart = static_cast<uint32_t>(this->m_parts.size());
        drawn.parts = cut.partCount;
        drawn.testsDepth = draw.testsDepth;
        drawn.writesDepth = draw.writesDepth && !IsMixed(draw);

        const std::span<const Modern::RibbonPiece> pieces = view.pieces.subspan(cut.firstPiece, cut.pieceCount);
        uint32_t piece = 0;

        for (const Modern::RibbonPart& part : view.parts.subspan(cut.firstPart, cut.partCount)) {
            const uint32_t before = piece % Modern::RIBBON_MOST_PIECES;

            // The first draw of a curve block.
            if (!before) {
                Modern::FillRibbonCurve(pieces.subspan(piece, std::min<size_t>(pieces.size() - piece, Modern::RIBBON_MOST_PIECES)), blocks.subspan(at, Modern::RIBBON_CURVE_BYTES));
                names.curve = this->m_blocks.address + blocksAt + at;
                at += CURVE_BYTES;
            }

            Modern::FillRibbonLook(view.toView, toClip, look, part, blocks.subspan(at, Modern::RIBBON_LOOK_BYTES));
            names.look = this->m_blocks.address + blocksAt + at;
            at += LOOK_BYTES;
            piece += part.pieces;
            this->m_parts.push_back({ Modern::RibbonFirstVertex(before), Modern::RibbonVertices(part.pieces) });
            const size_t place = static_cast<size_t>(record++) * Modern::RECORD_BYTES;
            Modern::FillRibbonPixelRecord(frame, look, names, std::as_writable_bytes(pixelRecords.subspan(place, Modern::RECORD_BYTES)));
            Modern::FillRibbonVertexRecord(frame, names, std::as_writable_bytes(vertexRecords.subspan(place, Modern::RECORD_BYTES)));
        }

        this->m_counts.drawn++;
    }

    return this->m_counts.drawn;
}

bool FileRibbonRendererVulkan::CanDraw(uint32_t draw) const {
    return draw < this->m_drawn.size() && this->m_drawn[draw].pipeline && this->m_set && this->m_device.m_context && this->m_submission == this->m_device.m_frames.Current()
        && this->m_targets == this->m_device.m_world->CurrentFormats();
}

bool FileRibbonRendererVulkan::Draw(uint32_t draw) {
    JOBS_ASSERT_SERIAL();

    if (!this->CanDraw(draw)) {
        return false;
    }

    const Drawn& drawn = this->m_drawn[draw];
    WorldPipeline states;
    // A ribbon is seen from both sides.
    states.culling = 0;
    states.depthTest = drawn.testsDepth;
    states.depthWrite = drawn.writesDepth;
    const VkCommandBuffer commands = this->m_device.m_frames.Commands();

    if (!this->m_device.m_world->BeginStates(commands, states)) {
        return false;
    }

    CGxDeviceVulkan::DrawState& state = *this->m_device.m_drawState;
    CGxDeviceVulkan::DrawState::Bound& bound = state.bound;
    bound.SetTopology(commands, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP);
    // The next draw of anything else sets its own viewport.
    bound.viewport = TurnedOver(this->m_device.IViewport());
    vkCmdSetViewport(commands, 0, 1, &bound.viewport);
    state.dirty |= CGxDeviceVulkan::DrawState::DIRTY_VIEWPORT;
    constexpr VkDeviceSize STRIDE = sizeof(uint32_t);
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, drawn.pipeline);
    vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, this->m_device.m_bindless.RecordsLayout(), GXVK_RECORDS_SET, 1, &this->m_set, 0, nullptr);
    vkCmdBindVertexBuffers2(commands, 0, 1, &this->m_blocks.handle, &this->m_numbersAt, nullptr, &STRIDE);
    // It binds the rest of its own too.
    bound.pipeline = VK_NULL_HANDLE;
    std::ranges::fill(bound.vertexBuffers, VkBuffer(VK_NULL_HANDLE));
    bound.indexBuffer = VK_NULL_HANDLE;
    bound.world = {};
    state.pushMin = 0;
    state.pushMax = sizeof(Push);

    for (uint32_t part = 0; part < drawn.parts; part++) {
        const uint32_t record = drawn.firstRecord + part;
        const auto [firstVertex, vertices] = this->m_parts[drawn.firstPart + part];
        vkCmdPushConstants(commands, this->m_device.m_bindless.RecordsLayout(), Bindless::PUSH_STAGES, Modern::RECORD_NUMBER_PUSH_OFFSET, sizeof(record), &record);
        vkCmdDraw(commands, vertices, 1, firstVertex, 0);

#ifdef WOWDECOMP_DEBUG_FEATURES
        GxPerfAdd(GxPerf_Batches, 1);
        GxPerfAdd(GxPerf_Primitives, vertices - 2);
#endif
    }

    return true;
}
