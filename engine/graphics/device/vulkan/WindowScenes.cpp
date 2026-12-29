#include "engine/graphics/device/vulkan/WindowScenes.h"
#include <algorithm>
#include <cstring>
#include "engine/graphics/device/CGxDevice.h"
#include "engine/graphics/device/modern-programs/Model.h"

namespace GxVk {

namespace Modern = ModernPrograms;

namespace {

/// Where a block starts after another: the programs read them by addresses of this alignment.
constexpr size_t ALIGNMENT = 64;

constexpr size_t After(size_t start, size_t bytes) {
    return (start + bytes + ALIGNMENT - 1) / ALIGNMENT * ALIGNMENT;
}

/// The blocks of a scene. The first is zeros, for the registers a program does not read.
constexpr size_t UNREAD = 0;
constexpr size_t UNREAD_BYTES = 256;
constexpr size_t EXTRA_LIGHT = After(UNREAD, UNREAD_BYTES);
constexpr size_t LIGHT = After(EXTRA_LIGHT, Modern::EXTRA_LIGHT_BYTES);
constexpr size_t PROJECTION = After(LIGHT, Modern::MODEL_LIGHT_BYTES);
constexpr size_t SCREEN = After(PROJECTION, Modern::PROJECTION_BYTES);
constexpr size_t CELLS = After(SCREEN, Modern::SCREEN_BYTES);
constexpr size_t SHADOWS = After(CELLS, Modern::LIGHT_CELLS_BYTES);
constexpr size_t SCENE_OF_WINDOW_BYTES = After(SHADOWS, Modern::SUN_SHADOWS_BYTES);

/// Of the lists. The view of a window is one cell: it has few lamps.
constexpr Modern::LightCells ONE_CELL = { .across = 1, .down = 1, .slices = 1 };
constexpr size_t LAMPS_OF_LIST_BYTES = WindowScenes::MOST_LAMPS * Modern::LAMP_BYTES;
/// No card asks for more between the starts of two views of a buffer.
constexpr size_t CELL_STRIDE = 256;
constexpr size_t CELL_BYTES = Modern::LIGHT_CELL_WORDS * sizeof(uint32_t);
static_assert(CELL_BYTES <= CELL_STRIDE);

} // namespace

void WindowScenes::Create(Context& context, Frames& frames) {
    this->m_context = &context;
    this->m_frames = &frames;
}

void WindowScenes::Destroy() {
    if (!this->m_context) {
        return;
    }

    for (List& list : this->m_lists) {
        vkDestroyBufferView(this->m_context->m_device, list.cell, nullptr);
        list = {};
    }

    vkDestroyBufferView(this->m_context->m_device, this->m_emptyCell, nullptr);
    this->m_context->DestroyBuffer(this->m_lamps);
    this->m_context->DestroyBuffer(this->m_cells);
    this->m_emptyCell = VK_NULL_HANDLE;
    this->m_context = nullptr;
}

bool WindowScenes::MakeLists() {
    // The last thing that is made.
    if (this->m_emptyCell) {
        return true;
    }

    const auto makeBuffer = [&](Buffer& buffer, VkDeviceSize bytes, VkBufferUsageFlags usage, const char* name) {
        if (!buffer.handle) {
            buffer = this->m_context->CreateBuffer(bytes, usage, BufferMemory::Upload, name);

            if (buffer.handle) {
                memset(buffer.mapped, 0, static_cast<size_t>(bytes));
            }
        }

        return buffer.handle != VK_NULL_HANDLE;
    };
    const auto makeView = [&](VkBufferView& view, uint32_t number) {
        VkBufferViewCreateInfo info = { VK_STRUCTURE_TYPE_BUFFER_VIEW_CREATE_INFO };
        info.buffer = this->m_cells.handle;
        info.format = VK_FORMAT_R32_UINT;
        info.offset = number * CELL_STRIDE;
        info.range = CELL_BYTES;

        if (!view && !Check(vkCreateBufferView(this->m_context->m_device, &info, nullptr, &view), "vkCreateBufferView")) {
            view = VK_NULL_HANDLE;
        }

        return view != VK_NULL_HANDLE;
    };

    if (!makeBuffer(this->m_lamps, LISTS * LAMPS_OF_LIST_BYTES, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, "Window lamps")
        || !makeBuffer(this->m_cells, (LISTS + 1) * CELL_STRIDE, VK_BUFFER_USAGE_UNIFORM_TEXEL_BUFFER_BIT, "Window lamp cells")) {
        return false;
    }

    for (uint32_t i = 0; i < LISTS; i++) {
        if (!makeView(this->m_lists[i].cell, i)) {
            return false;
        }
    }

    return makeView(this->m_emptyCell, LISTS);
}

const WindowScenes::List* WindowScenes::FindList(const Modern::SceneFrame& frame, std::span<const Modern::Lamp> lamps) {
    const size_t count = std::min<size_t>(lamps.size(), MOST_LAMPS);
    std::vector<std::byte> bytes(count * Modern::LAMP_BYTES);

    for (size_t i = 0; i < count; i++) {
        if (!Modern::FillLamp(frame, lamps[i], std::span(bytes).subspan(i * Modern::LAMP_BYTES, Modern::LAMP_BYTES))) {
            return nullptr;
        }
    }

    List* free = nullptr;

    for (List& list : this->m_lists) {
        if (list.lamps == bytes) {
            list.usedIn = this->m_frames->Current();
            return &list;
        }

        if (list.usedIn != this->m_frames->Current() && this->m_frames->Done(list.usedIn) && (!free || list.usedIn < free->usedIn)) {
            free = &list;
        }
    }

    if (!free) {
        if (!this->m_saidShort) {
            this->m_saidShort = true;
            CGxDevice::Log("Vulkan: a window is drawn without its lamps: the %u lists for them are in use", LISTS);
        }

        return nullptr;
    }

    const size_t number = static_cast<size_t>(free - this->m_lists.data());
    const uint32_t first = static_cast<uint32_t>(number * MOST_LAMPS);
    std::array<uint32_t, Modern::LIGHT_CELL_WORDS> cell = { static_cast<uint32_t>(count) };

    for (uint32_t i = 0; i < count; i++) {
        cell[1 + i] = first + i;
    }

    memcpy(this->m_lamps.mapped + number * LAMPS_OF_LIST_BYTES, bytes.data(), bytes.size());
    memcpy(this->m_cells.mapped + number * CELL_STRIDE, cell.data(), sizeof(cell));
    free->lamps = std::move(bytes);
    free->usedIn = this->m_frames->Current();
    return free;
}

const SceneOfPicture* WindowScenes::Make(const Modern::SceneFrame& frame, const Modern::SceneWays& ways, std::span<const Modern::Lamp> lamps, bool fogs) {
    if (!this->m_context || !this->MakeLists()) {
        return nullptr;
    }

    const List* const list = lamps.empty() ? nullptr : this->FindList(frame, lamps);

    const Slice slice = this->m_frames->Upload(SCENE_OF_WINDOW_BYTES, ALIGNMENT);

    if (!slice.data) {
        return nullptr;
    }

    // Filled apart, for the values in it to be read back.
    std::array<std::byte, SCENE_OF_WINDOW_BYTES> blocks = {};
    const std::span<std::byte> to = blocks;
    const bool isFilled = Modern::FillExtraLight(frame, to.subspan(EXTRA_LIGHT, Modern::EXTRA_LIGHT_BYTES)) && Modern::FillModelLight(frame, {}, to.subspan(LIGHT, Modern::MODEL_LIGHT_BYTES))
        && Modern::FillProjection(frame, to.subspan(PROJECTION, Modern::PROJECTION_BYTES)) && Modern::FillScreen(frame, to.subspan(SCREEN, Modern::SCREEN_BYTES))
        && Modern::FillLightCells(ONE_CELL, list != nullptr, to.subspan(CELLS, Modern::LIGHT_CELLS_BYTES)) && Modern::FillSunShadows(frame, {}, to.subspan(SHADOWS, Modern::SUN_SHADOWS_BYTES));

    if (!isFilled) {
        return nullptr;
    }

    memcpy(slice.data, blocks.data(), blocks.size());
    this->m_scene = {};
    this->m_scene.fields.Take(FieldBlock::Cells, to.subspan(CELLS, Modern::LIGHT_CELLS_BYTES));
    this->m_scene.fields.Take(FieldBlock::ExtraLight, to.subspan(EXTRA_LIGHT, Modern::EXTRA_LIGHT_BYTES));
    this->m_scene.fields.Take(FieldBlock::Light, to.subspan(LIGHT, Modern::MODEL_LIGHT_BYTES));
    this->m_scene.fields.Take(FieldBlock::Shadows, to.subspan(SHADOWS, Modern::SUN_SHADOWS_BYTES));
    this->m_scene.frame = frame;
    this->m_scene.frame.frame.fogs = {};
    this->m_scene.frame.groupFogs = {};
    this->m_scene.quality.fogs = fogs;
    // The grid of the fog is one of the view of the world.
    this->m_scene.quality.fogGrid = false;
    this->m_scene.ways = ways;
    this->m_scene.unread = slice.address + UNREAD;
    this->m_scene.extraLight = slice.address + EXTRA_LIGHT;
    this->m_scene.light = slice.address + LIGHT;
    this->m_scene.projection = slice.address + PROJECTION;
    this->m_scene.screen = slice.address + SCREEN;
    this->m_scene.cells = slice.address + CELLS;
    this->m_scene.shadows = slice.address + SHADOWS;
    this->m_scene.lamps = this->m_lamps.handle;
    this->m_scene.lampCells = list ? list->cell : this->m_emptyCell;
    this->m_scene.submission = this->m_frames->Current();
    return &this->m_scene;
}

} // namespace GxVk
