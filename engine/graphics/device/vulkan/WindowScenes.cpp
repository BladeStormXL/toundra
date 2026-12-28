#include "engine/graphics/device/vulkan/WindowScenes.h"
#include <cstring>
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

/// More than the programs need to find no lamp.
constexpr VkDeviceSize EMPTY_BYTES = 1024;

} // namespace

void WindowScenes::Create(Context& context, Frames& frames) {
    this->m_context = &context;
    this->m_frames = &frames;
}

void WindowScenes::Destroy() {
    if (!this->m_context) {
        return;
    }

    vkDestroyBufferView(this->m_context->m_device, this->m_cells, nullptr);
    this->m_context->DestroyBuffer(this->m_empty);
    this->m_cells = VK_NULL_HANDLE;
    this->m_context = nullptr;
}

bool WindowScenes::MakeEmptyList() {
    if (this->m_cells) {
        return true;
    }

    if (!this->m_empty.handle) {
        this->m_empty = this->m_context->CreateBuffer(EMPTY_BYTES, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_UNIFORM_TEXEL_BUFFER_BIT, BufferMemory::Upload, "Window lamps");

        if (!this->m_empty.handle) {
            return false;
        }

        memset(this->m_empty.mapped, 0, EMPTY_BYTES);
    }

    VkBufferViewCreateInfo view = { VK_STRUCTURE_TYPE_BUFFER_VIEW_CREATE_INFO };
    view.buffer = this->m_empty.handle;
    view.format = VK_FORMAT_R32_UINT;
    view.range = VK_WHOLE_SIZE;

    if (!Check(vkCreateBufferView(this->m_context->m_device, &view, nullptr, &this->m_cells), "vkCreateBufferView")) {
        this->m_cells = VK_NULL_HANDLE;
        return false;
    }

    return true;
}

const SceneOfPicture* WindowScenes::Make(const Modern::SceneFrame& frame, const Modern::SceneWays& ways) {
    if (!this->m_context || !this->MakeEmptyList()) {
        return nullptr;
    }

    const Slice slice = this->m_frames->Upload(SCENE_OF_WINDOW_BYTES, ALIGNMENT);

    if (!slice.data) {
        return nullptr;
    }

    const std::span<std::byte> to = std::as_writable_bytes(std::span(slice.data, SCENE_OF_WINDOW_BYTES));
    memset(slice.data + UNREAD, 0, UNREAD_BYTES);
    const bool isFilled = Modern::FillExtraLight(frame, to.subspan(EXTRA_LIGHT, Modern::EXTRA_LIGHT_BYTES)) && Modern::FillModelLight(frame, {}, to.subspan(LIGHT, Modern::MODEL_LIGHT_BYTES))
        && Modern::FillProjection(frame, to.subspan(PROJECTION, Modern::PROJECTION_BYTES)) && Modern::FillScreen(frame, to.subspan(SCREEN, Modern::SCREEN_BYTES))
        && Modern::FillLightCells({}, false, to.subspan(CELLS, Modern::LIGHT_CELLS_BYTES)) && Modern::FillSunShadows(frame, {}, to.subspan(SHADOWS, Modern::SUN_SHADOWS_BYTES));

    if (!isFilled) {
        return nullptr;
    }

    this->m_scene = {};
    this->m_scene.frame = frame;
    this->m_scene.frame.frame.fogs = {};
    this->m_scene.frame.groupFogs = {};
    this->m_scene.ways = ways;
    this->m_scene.unread = slice.address + UNREAD;
    this->m_scene.extraLight = slice.address + EXTRA_LIGHT;
    this->m_scene.light = slice.address + LIGHT;
    this->m_scene.projection = slice.address + PROJECTION;
    this->m_scene.screen = slice.address + SCREEN;
    this->m_scene.cells = slice.address + CELLS;
    this->m_scene.shadows = slice.address + SHADOWS;
    this->m_scene.lamps = this->m_empty.handle;
    this->m_scene.lampCells = this->m_cells;
    this->m_scene.submission = this->m_frames->Current();
    return &this->m_scene;
}

} // namespace GxVk
