#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>
#include "engine/graphics/fonts/IGxuFontGlyph.h"
#include "engine/graphics/fonts/GxuFontMiscClasses.h"
#include "engine/storm/storm.h"

/** `embedded` is set when the letter is a small picture of the font, not drawn from its outline: only for a letter in black and white. */
static int32_t FREETYPE_RenderGlyph(FT_Face face, uint32_t code, bool monochrome, bool& embedded) {
    FT_UInt index = FT_Get_Char_Index(face, code);

    if (!index || FT_Load_Glyph(face, index, monochrome ? FT_LOAD_NO_HINTING : FT_LOAD_NO_HINTING | FT_LOAD_NO_BITMAP)) {
        return 0;
    }

    embedded = face->glyph->format == FT_GLYPH_FORMAT_BITMAP;

    // A picture in greys is not one in black and white: the outline is.
    if (embedded && face->glyph->bitmap.pixel_mode != FT_PIXEL_MODE_MONO) {
        embedded = false;

        if (FT_Load_Glyph(face, index, FT_LOAD_NO_HINTING | FT_LOAD_NO_BITMAP)) {
            return 0;
        }
    }

    return FT_Render_Glyph(face->glyph, monochrome ? FT_RENDER_MODE_MONO : FT_RENDER_MODE_NORMAL) == FT_Err_Ok;
}

/** The pixels of a letter, where their first column is and the height of their first row above the line of writing. */
struct GlyphPixels {
    const uint8_t* data;
    int32_t left;
    int32_t top;
    uint32_t width;
    uint32_t rows;
    int32_t pitch;
};

/**
 * A letter in black and white, in the box of every pixel its outline touches: the place of a letter and the end of a line are counted from
 * that box. The library gives only the pixels it filled. A letter that is a picture of the font has the box of its filled pixels instead:
 * the font may leave empty ones around them.
 */
static GlyphPixels MonochromePixels(const FT_GlyphSlot glyph, bool embedded, std::vector<uint8_t>& kept) {
    const FT_Glyph_Metrics& metrics = glyph->metrics;
    const FT_Bitmap& bitmap = glyph->bitmap;
    if (!bitmap.buffer || bitmap.pixel_mode != FT_PIXEL_MODE_MONO) {
        return {};
    }

    const auto filled = [&bitmap](uint32_t x, uint32_t y) {
        return (bitmap.buffer[static_cast<ptrdiff_t>(y) * bitmap.pitch + x / 8] >> (7 - x % 8) & 1) != 0;
    };

    int32_t left = metrics.horiBearingX >> 6;
    int32_t right = (metrics.horiBearingX + metrics.width + 63) >> 6;
    int32_t top = (metrics.horiBearingY + 63) >> 6;
    int32_t bottom = (metrics.horiBearingY - metrics.height) >> 6;

    if (embedded) {
        uint32_t box[4] = { bitmap.width, 0, bitmap.rows, 0 };

        for (uint32_t y = 0; y < bitmap.rows; y++) {
            for (uint32_t x = 0; x < bitmap.width; x++) {
                if (filled(x, y)) {
                    box[0] = std::min(box[0], x);
                    box[1] = std::max(box[1], x + 1);
                    box[2] = std::min(box[2], y);
                    box[3] = std::max(box[3], y + 1);
                }
            }
        }

        left = glyph->bitmap_left + static_cast<int32_t>(box[0]);
        right = glyph->bitmap_left + static_cast<int32_t>(box[1]);
        top = glyph->bitmap_top - static_cast<int32_t>(box[2]);
        bottom = glyph->bitmap_top - static_cast<int32_t>(box[3]);
    }

    if (right <= left || top <= bottom) {
        return {};
    }

    const uint32_t width = right - left;
    const uint32_t rows = top - bottom;
    const uint32_t pitch = (width + 7) / 8;
    kept.assign(static_cast<size_t>(pitch) * rows, 0);

    for (uint32_t y = 0; y < bitmap.rows; y++) {
        const uint32_t row = top - glyph->bitmap_top + y;

        for (uint32_t x = 0; x < bitmap.width; x++) {
            const uint32_t column = glyph->bitmap_left - left + x;

            // Out of the box on any side, the number is too large.
            if (row < rows && column < width && filled(x, y)) {
                kept[row * pitch + column / 8] |= 0x80 >> column % 8;
            }
        }
    }

    return { kept.data(), left, top, width, rows, static_cast<int32_t>(pitch) };
}

static void CalculateYOffset(uint32_t pixelSize, int32_t baseline, int32_t top, uint32_t glyphHeight, int32_t* yOffsetPtr, uint32_t* glyphYStart) {
    STORM_ASSERT(yOffsetPtr);
    STORM_ASSERT(glyphYStart);
    STORM_ASSERT(glyphHeight);

    int32_t offset = 0;
    int32_t start;

    if (glyphHeight <= pixelSize) {
        if (top <= baseline) {
            start = baseline - top;
        } else {
            start = 0;
            offset = top - baseline;
        }
    } else {
        start = 0;
    }

    start = start <= 0 ? 0 : start;

    int32_t available = pixelSize - glyphHeight;

    if (available >= start) {
        *yOffsetPtr = offset;
        *glyphYStart = start;
    } else {
        *yOffsetPtr = pixelSize - start - glyphHeight;
        *glyphYStart = pixelSize - glyphHeight;
    }
}

bool IGxuFontGlyphRenderGlyph(FT_Face face, uint32_t pixelSize, uint32_t code, uint32_t baseline, GLYPHBITMAPDATA* dataPtr, int32_t monochrome, uint32_t padding) {
    if (!face || !pixelSize || !dataPtr) {
        SErrSetLastError(STORM_ERROR_INVALID_PARAMETER);
        return false;
    }

    if (!FT_Get_Char_Index(face, code)) {
        return false;
    }

    bool embedded = false;

    if (!FREETYPE_RenderGlyph(face, code, monochrome != 0, embedded)) {
        return false;
    }

    const FT_Bitmap& bitmap = face->glyph->bitmap;
    std::vector<uint8_t> kept;
    const GlyphPixels pixels = monochrome ? MonochromePixels(face->glyph, embedded, kept) : GlyphPixels{ bitmap.buffer, face->glyph->bitmap_left, face->glyph->bitmap_top, bitmap.width, bitmap.rows, bitmap.pitch };
    uint32_t width = pixels.width;
    uint32_t height = pixelSize >= pixels.rows ? pixels.rows : pixelSize;
    int32_t pitch = pixels.pitch;
    uint32_t size = pitch * pixels.rows;
    const uint8_t* source = pixels.data;
    uint32_t dataPitch = pitch;
    int32_t placeholder = 0;

    if (!width || !height || !source || !pitch || !size) {
        width = (pixelSize + 3) >> 2;
        height = pixelSize;

        if (!width) {
            width = pixelSize;
        }

        if (monochrome) {
            dataPitch = (width + 7) & ~7;
        } else {
            dataPitch = width;
        }

        size = pixelSize * dataPitch;
        placeholder = 1;
    }

    void* data = SMemAlloc(size, __FILE__, __LINE__, 0);

    if (data) {
        memset(data, 0, size);
    }

    if (source && !placeholder) {
        memcpy(data, source, size);
    }

    dataPtr->m_glyphCellWidth = width + padding;
    dataPtr->m_dataSize = size;
    dataPtr->m_glyphPitch = dataPitch;
    dataPtr->m_data = data;
    dataPtr->m_glyphWidth = width;
    dataPtr->m_glyphHeight = height;
    dataPtr->m_glyphAdvance = (face->glyph->metrics.horiAdvance / 64) + 1.0;
    dataPtr->m_yOffset = 0;
    dataPtr->m_yStart = 0;
    dataPtr->m_glyphBearing = embedded && !placeholder ? pixels.left : face->glyph->metrics.horiBearingX * (1.0 / 64.0);

    if (width && data && !placeholder) {
        CalculateYOffset(pixelSize, baseline, pixels.top, height, &dataPtr->m_yOffset, &dataPtr->m_yStart);
    }

    return true;
}
