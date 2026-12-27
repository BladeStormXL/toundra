#pragma once

#include <cstddef>
#include <span>
#include "engine/graphics/device/vulkan/Bindless.h"

namespace GxVk {

/**
 * A square picture of values spread evenly between 0 and 1, which repeats: what hides the steps between two shades, or between two slices
 * of depth. All stages read it.
 */
class DitherPicture {
    public:
    /// How wide and how high it is.
    static constexpr uint32_t SIZE = 128;
    static constexpr uint32_t BYTES = SIZE * SIZE * 4;
    /// Writes the texels, R8G8B8A8, row by row. @return false when there is no room
    using Fill = bool (*)(std::span<std::byte> to);

    DitherPicture() : DitherPicture(FillEven, "Dither") {}
    /// Another pattern of the same size.
    DitherPicture(Fill fill, const char* name) : m_fill(fill), m_name(name) {}

    /**
     * Makes it, the first time.
     *
     * @return false without memory for it
     */
    bool Make(Context& context, Frames& frames, Bindless& bindless);
    /// The card is done with it. The slot goes with the device.
    void Destroy(Context& context);
    /// 0 before Make.
    uint32_t Slot() const { return this->m_slot; }

    private:
    static bool FillEven(std::span<std::byte> to);

    Fill m_fill;
    const char* m_name;
    Image m_image;
    uint32_t m_slot = 0;
};

} // namespace GxVk
