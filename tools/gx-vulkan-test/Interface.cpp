// The shapes of the interface with masks, a sweep, grey and soft edges (InterfacePass.h), against the same looks computed here from what the
// header of the programs says of each number. They are drawn by the programs of a player's files alone: without the folder of these on the
// command line, only that nothing is drawn.
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <functional>
#include <map>
#include <numbers>
#include <optional>
#include <string>
#include <thread>
#include <vector>
#include "engine/graphics/device/vulkan/InterfacePass.h"
#include "engine/graphics/device/vulkan/TranslatedPrograms.h"
#include "tools/gx-vulkan-test/Test.h"
#include "tools/modern-programs-test/Test.h"

using namespace GxVk;

extern uint32_t s_logLines;

namespace {

namespace Modern = ModernPrograms;
using ModernProgramsTest::Bytes;
using Files = std::map<std::string, Bytes>;
using Colour = std::array<float, 4>;

/// The target: cells of the same size, a look in each, with a margin around it.
constexpr uint32_t CELL = 128;
constexpr uint32_t COLUMNS = 5;
constexpr uint32_t ROWS = 3;
constexpr uint32_t WIDTH = COLUMNS * CELL;
constexpr uint32_t HEIGHT = ROWS * CELL;
constexpr uint32_t MARGIN = 16;
constexpr uint32_t SHAPE = CELL - 2 * MARGIN;
/// The places of the vertices count half as many units as there are pixels, from the lower left corner.
constexpr float PIXELS_A_UNIT = 2.0f;
/// The draws of the device are moved right and down by as much.
constexpr float SHIFT = 0.5f;
constexpr int32_t TOLERANCE = 2;
constexpr uint32_t PICTURE_SIDE = 64;
constexpr uint32_t FRAME_SIDE = 32;
constexpr float FRAME_BORDER = 8.0f;

/** A picture of red, green, blue and alpha, on the card and here. */
struct Picture {
    uint32_t side = 0;
    std::vector<uint8_t> texels;
    Image image;
    uint32_t slot = 0;

    /// As a sampler that mixes four texels and clamps. @param x, y  in texels
    Colour Read(float x, float y) const {
        const float most = static_cast<float>(this->side) - 1.0f;
        x = std::clamp(x - 0.5f, 0.0f, most);
        y = std::clamp(y - 0.5f, 0.0f, most);
        const uint32_t left = static_cast<uint32_t>(x);
        const uint32_t top = static_cast<uint32_t>(y);
        const uint32_t right = std::min(left + 1, this->side - 1);
        const uint32_t bottom = std::min(top + 1, this->side - 1);
        Colour colour;

        for (uint32_t i = 0; i < 4; i++) {
            const auto at = [&](uint32_t column, uint32_t row) { return static_cast<float>(this->texels[(row * this->side + column) * 4 + i]) / 255.0f; };
            colour[i] = std::lerp(std::lerp(at(left, top), at(right, top), x - static_cast<float>(left)), std::lerp(at(left, bottom), at(right, bottom), x - static_cast<float>(left)), y - static_cast<float>(top));
        }

        return colour;
    }
};

/** The coordinates of a picture at the sides of a shape. */
struct Laid {
    const Picture* picture = nullptr;
    Modern::InterfaceSides at = Modern::WHOLE_PICTURE;
    /// The share of the whole texture the picture is, when its largest levels are not there.
    float share = 1.0f;
};

/** A look in its cell. */
struct Case {
    const char* name;
    InterfaceDraw draw;
    Laid picture;
    std::array<Laid, Modern::MAX_INTERFACE_MASKS> masks;
    CImVector colour = { 0xFF, 0xFF, 0xFF, 0xFF };
    std::optional<VkRect2D> scissor;
};

/// Where a place on what is drawn is read, for a picture cut in nine whose middle is stretched. In texels, along one axis.
float Piece(float at, float drawn, float first, float last, float texels) {
    return at < first ? at : at > drawn - last ? texels - (drawn - at) : first + (at - first) / (drawn - first - last) * (texels - first - last);
}

/// The colour and the alpha of a picture at a place of the shape, 0 to 1 across and down.
Colour ReadLaid(const Laid& laid, const Modern::InterfaceSlices& slices, float across, float down) {
    const float side = static_cast<float>(laid.picture->side);
    float x = std::lerp(laid.at.left, laid.at.right, across);
    float y = std::lerp(laid.at.top, laid.at.bottom, down);

    if (!slices.on) {
        return laid.picture->Read(x * side, y * side);
    }

    x = Piece(x * slices.drawnAcross * laid.share, slices.drawnAcross * laid.share, slices.borders.left * laid.share, slices.borders.right * laid.share, side);
    y = Piece(y * slices.drawnDown * laid.share, slices.drawnDown * laid.share, slices.borders.top * laid.share, slices.borders.bottom * laid.share, side);
    return laid.picture->Read(x, y);
}

bool IsOutside(const Laid& laid, float across, float down) {
    const float x = std::lerp(laid.at.left, laid.at.right, across);
    const float y = std::lerp(laid.at.top, laid.at.bottom, down);
    return x < 0.0f || x > 1.0f || y < 0.0f || y > 1.0f;
}

/// How much of a sweep shows at a place of the shape. Nothing where a hard end or the middle is too near to tell.
std::optional<float> Swept(const Modern::InterfaceLook& look, float across, float down) {
    const float drawn = look.to >= look.from ? look.to - look.from : look.to - look.from + 1.0f;

    if (drawn >= 1.0f) {
        return 1.0f;
    }

    const float x = across - 0.5f;
    const float y = down - 0.5f;

    if (std::hypot(x, y) * SHAPE < 3.0f) {
        return std::nullopt;
    }

    // As the hand of a clock: 0 at the top, going right.
    const float turns = std::atan2(x, -y) / (2.0f * std::numbers::pi_v<float>);
    const float past = turns - (look.from + drawn * 0.5f);
    const float inside = drawn * 0.5f - std::fabs(past - std::round(past));

    if (look.softEnds <= 0.0f) {
        return std::fabs(inside) < 1.0e-4f ? std::nullopt : std::optional(inside > 0.0f ? 1.0f : 0.0f);
    }

    const float share = std::clamp(inside / look.softEnds + 0.5f, 0.0f, 1.0f);
    return share * share * (3.0f - 2.0f * share);
}

/// What the shape gives at a pixel of it, @p x and @p y from its upper left corner.
std::optional<Colour> Expected(const Case& one, float x, float y) {
    const Modern::InterfaceLook& look = one.draw.look;
    const float across = x / SHAPE;
    const float down = y / SHAPE;
    Colour colour = ReadLaid(one.picture, look.slices, across, down);
    const float grey = 0.299f * colour[0] + 0.587f * colour[1] + 0.114f * colour[2];
    const Colour tint = { static_cast<float>(one.colour.r) / 255.0f, static_cast<float>(one.colour.g) / 255.0f, static_cast<float>(one.colour.b) / 255.0f, static_cast<float>(one.colour.a) / 255.0f };

    for (uint32_t i = 0; i < 4; i++) {
        colour[i] = (i < 3 ? std::lerp(colour[i], grey, look.grey) : colour[i]) * tint[i];
    }

    for (uint32_t i = 0; i < look.masks; i++) {
        const bool isHidden = look.mask[i].across == Modern::InterfaceOutside::NothingShows && IsOutside(one.masks[i], across, down);
        colour[3] *= isHidden ? 0.0f : ReadLaid(one.masks[i], look.mask[i].slices, across, down)[3];
    }

    const auto edge = [](float distance, float softness) { return softness > 0.0f ? std::clamp(distance / (softness * PIXELS_A_UNIT), 0.0f, 1.0f) : 1.0f; };
    colour[3] *= edge(x, look.soft.left) * edge(y, look.soft.top) * edge(SHAPE - x, look.soft.right) * edge(SHAPE - y, look.soft.bottom);
    const std::optional<float> swept = Swept(look, across, down);

    if (!swept) {
        return std::nullopt;
    }

    colour[3] *= *swept;
    return colour;
}

/** The pictures, the looks and what draws them. */
class Shapes {
    public:
    Shapes(Test& test, const Files& files) : m_test(test) {
        test.MakeTargets(WIDTH, HEIGHT);
        this->m_pass.Create(test.context, test.frames, test.bindless, test.pipelines, std::make_shared<TranslatedPrograms>([files](const std::string& name, size_t most, std::vector<std::byte>& bytes) {
            const auto found = files.find(name);
            bytes = found != files.end() && found->second.size() <= most ? found->second : Bytes();
            return !bytes.empty();
        }, std::string()));
        // Squares in a frame, a disc, two slopes, and a mask with round corners in a hard frame of its own size.
        this->Make(this->m_art, PICTURE_SIDE, [](uint32_t x, uint32_t y) -> std::array<uint8_t, 4> {
            const bool isRim = std::min(x, y) < 6 || std::max(x, y) >= PICTURE_SIDE - 6;
            const uint8_t square = (x / 8 + y / 8) % 2 ? 60 : 0;
            return isRim ? std::array<uint8_t, 4>{ 230, 190, 60, 255 } : std::array<uint8_t, 4>{ static_cast<uint8_t>(40 + 2 * x), static_cast<uint8_t>(60 + square), static_cast<uint8_t>(220 - 2 * y), 255 };
        });
        this->Make(this->m_disc, PICTURE_SIDE, [](uint32_t x, uint32_t y) -> std::array<uint8_t, 4> {
            const float inside = 31.0f - std::hypot(static_cast<float>(x) - 31.5f, static_cast<float>(y) - 31.5f);
            return { 0, 0, 0, static_cast<uint8_t>(std::clamp(inside, 0.0f, 1.0f) * 255.0f) };
        });
        this->Make(this->m_across, PICTURE_SIDE, [](uint32_t x, uint32_t) -> std::array<uint8_t, 4> { return { 9, 9, 9, static_cast<uint8_t>(x * 4 + 3) }; });
        this->Make(this->m_down, PICTURE_SIDE, [](uint32_t, uint32_t y) -> std::array<uint8_t, 4> { return { 9, 9, 9, static_cast<uint8_t>(y * 4 + 3) }; });
        this->Make(this->m_frame, FRAME_SIDE, [](uint32_t x, uint32_t y) -> std::array<uint8_t, 4> {
            const float column = std::max(FRAME_BORDER - 0.5f - std::min(static_cast<float>(x), 31.0f - static_cast<float>(x)), 0.0f);
            const float row = std::max(FRAME_BORDER - 0.5f - std::min(static_cast<float>(y), 31.0f - static_cast<float>(y)), 0.0f);
            const float inside = FRAME_BORDER - std::hypot(column, row);
            const bool isLine = std::min({ x, y, 31 - x, 31 - y }) == 5;
            return { 200, static_cast<uint8_t>(x * 8), static_cast<uint8_t>(y * 8), static_cast<uint8_t>(std::clamp(inside, 0.0f, 1.0f) * (isLine ? 120.0f : 255.0f)) };
        });
    }

    ~Shapes() {
        this->m_test.frames.Finish();
        this->m_pass.Destroy();

        for (Picture* const picture : { &this->m_art, &this->m_disc, &this->m_across, &this->m_down, &this->m_frame }) {
            this->m_test.bindless.RemoveImage(picture->slot);
            this->m_test.context.DestroyImage(picture->image);
        }
    }

    /// Asks for all pipelines until they are there, a few seconds at most.
    bool Wait(uint32_t tries) {
        bool isReady = false;

        for (uint32_t i = 0; i < tries && !isReady; i++) {
            this->m_pass.PrepareAll(this->Targets());
            isReady = true;

            for (uint32_t masks = 0; masks <= Modern::MAX_INTERFACE_MASKS; masks++) {
                isReady &= this->m_pass.FindPipeline(masks, InterfaceBlend::Over, this->Targets()) && this->m_pass.FindPipeline(masks, InterfaceBlend::Added, this->Targets());
            }

            this->m_test.frames.Submit();
            std::this_thread::sleep_for(std::chrono::milliseconds(isReady ? 0 : 1));
        }

        return isReady;
    }

    TargetFormats Targets() const { return { this->m_test.color.format, this->m_test.depth.format }; }

    std::vector<Case> Cases() const {
        std::vector<Case> cases;
        const auto add = [&](const char* name) -> Case& {
            Case one = { name };
            one.picture.picture = &this->m_art;
            cases.push_back(one);
            return cases.back();
        };
        const auto mask = [&](Case& one, const Picture& picture) -> Modern::InterfaceMask& {
            one.masks[one.draw.look.masks].picture = &picture;
            return one.draw.look.mask[one.draw.look.masks++];
        };

        mask(add("1 mask"), this->m_disc);

        Case& two = add("2 masks, one of them smaller than the shape");
        mask(two, this->m_across);
        Modern::InterfaceMask& small = mask(two, this->m_disc);
        small.across = small.down = Modern::InterfaceOutside::NothingShows;
        two.masks[1].at = { -0.25f, -0.125f, 1.125f, 1.25f };

        Case& three = add("3 masks");
        mask(three, this->m_disc);
        mask(three, this->m_across);
        mask(three, this->m_down);

        // A pixel a texel of its borders.
        const auto cut = [](float drawn, const Modern::InterfaceSides& borders) {
            Modern::InterfaceSlices slices;
            slices.on = 1;
            slices.borders = borders;
            slices.drawnAcross = slices.drawnDown = drawn;
            return slices;
        };
        mask(add("a mask in nine pieces"), this->m_frame).slices = cut(SHAPE, { FRAME_BORDER, FRAME_BORDER, FRAME_BORDER, FRAME_BORDER });

        constexpr struct {
            const char* name;
            float from;
            float to;
            float softEnds;
        } SWEEPS[] = { { "a sweep from 0 to 0.25, with hard ends", 0.0f, 0.25f, 0.0f }, { "a sweep from 0.3 to 0.7", 0.3f, 0.7f, 0.02f }, { "a sweep from 0.8 across the top to 0.3", 0.8f, 0.3f, 0.02f }, { "a sweep from 0.1 to 1", 0.1f, 1.0f, 0.1f } };

        for (const auto& sweep : SWEEPS) {
            Case& one = add(sweep.name);
            one.draw.look.from = sweep.from;
            one.draw.look.to = sweep.to;
            one.draw.look.softEnds = sweep.softEnds;
        }

        add("half grey").draw.look.grey = 0.5f;
        add("four soft edges").draw.look.soft = { 4.0f, 8.0f, 16.0f, 24.0f };

        Case& behind = add("a mask in a scissor");
        mask(behind, this->m_disc);
        behind.scissor = VkRect2D{ { 30, 40 }, { 61, 37 } };

        Case& added = add("a mask, added");
        mask(added, this->m_disc);
        added.draw.blend = InterfaceBlend::Added;
        added.colour = { 0x40, 0xFF, 0xC0, 0x90 };

        // The whole texture is twice as large as what the card has of it.
        Case& levels = add("a picture in nine pieces without its first level");
        levels.picture = { &this->m_frame, Modern::WHOLE_PICTURE, 0.5f };
        levels.draw.look.slices = cut(SHAPE, { 2 * FRAME_BORDER, 2 * FRAME_BORDER, 2 * FRAME_BORDER, 2 * FRAME_BORDER });

        Case& all = add("3 masks, a sweep, grey, soft edges and a colour");
        mask(all, this->m_disc);
        mask(all, this->m_frame).slices = cut(SHAPE, { FRAME_BORDER, FRAME_BORDER, FRAME_BORDER, FRAME_BORDER });
        mask(all, this->m_down);
        all.draw.look.from = 0.6f;
        all.draw.look.to = 0.4f;
        all.draw.look.softEnds = 0.05f;
        all.draw.look.grey = 0.25f;
        all.draw.look.soft = { 8.0f, 0.0f, 4.0f, 12.0f };
        all.colour = { 0x80, 0xC0, 0xFF, 0xE0 };
        return cases;
    }

    /// Records a look in a cell.
    bool Draw(const Case& one, uint32_t cell) {
        static constexpr std::array<uint16_t, 6> INDICES = { 0, 1, 2, 2, 1, 3 };
        const float left = static_cast<float>(cell % COLUMNS * CELL + MARGIN) / PIXELS_A_UNIT;
        const float top = static_cast<float>(HEIGHT - cell / COLUMNS * CELL - MARGIN) / PIXELS_A_UNIT;
        const float side = SHAPE / PIXELS_A_UNIT;
        std::array<InterfaceVertex, 4> corners;

        for (uint32_t i = 0; i < corners.size(); i++) {
            const bool isRight = i & 1;
            const bool isLow = i & 2;
            corners[i].place = { left + (isRight ? side : 0.0f), top - (isLow ? side : 0.0f), 0.0f };
            corners[i].colour = one.colour;

            for (uint32_t set = 0; set < corners[i].coordinates.size(); set++) {
                const Modern::InterfaceSides& at = set ? one.masks[set - 1].at : one.picture.at;
                corners[i].coordinates[set] = { isRight ? at.right : at.left, isLow ? at.bottom : at.top };
            }
        }

        InterfaceDraw draw = one.draw;
        draw.look.sides = { left, top, left + side, top - side };
        draw.vertices = corners;
        draw.indices = INDICES;
        InterfaceImages images;
        const auto give = [&](InterfaceImage& image, const Laid& laid) {
            image = { laid.picture->slot, this->m_test.bindless.Sampler({}), { laid.picture->side, laid.picture->side }, laid.share, laid.share };
        };
        give(images[0], one.picture);

        for (uint32_t i = 0; i < draw.look.masks; i++) {
            give(images[1 + i], one.masks[i]);
        }

        Modern::InterfaceView view;
        view.toClip.m = { 2.0f * PIXELS_A_UNIT / WIDTH, 0.0f, 0.0f, 0.0f, 0.0f, 2.0f * PIXELS_A_UNIT / HEIGHT, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, -1.0f, -1.0f, 0.0f, 1.0f };
        view.left = view.top = SHIFT;
        view.width = static_cast<float>(WIDTH);
        view.height = static_cast<float>(HEIGHT);
        const VkCommandBuffer commands = this->m_test.frames.Commands();
        const VkRect2D all = { {}, { WIDTH, HEIGHT } };
        VkRect2D scissor = one.scissor.value_or(all);

        if (one.scissor) {
            scissor.offset.x += static_cast<int32_t>(cell % COLUMNS * CELL);
            scissor.offset.y += static_cast<int32_t>(cell / COLUMNS * CELL);
        }

        vkCmdSetScissor(commands, 0, 1, &scissor);
        const bool isDrawn = this->m_pass.Draw(commands, this->m_pass.FindPipeline(draw.look.masks, draw.blend, this->Targets()), draw, view, images);
        vkCmdSetScissor(commands, 0, 1, &all);
        return isDrawn;
    }

    /// Opens a pass on a target cleared to blue, as the draws of the interface have it: no depth, and moved by half a pixel.
    VkCommandBuffer Begin() {
        const VkCommandBuffer commands = this->m_test.BeginPass();
        const VkViewport viewport = { SHIFT, SHIFT, static_cast<float>(WIDTH), static_cast<float>(HEIGHT), 0.0f, 1.0f };
        vkCmdSetViewport(commands, 0, 1, &viewport);
        vkCmdSetDepthTestEnable(commands, VK_FALSE);
        vkCmdSetDepthWriteEnable(commands, VK_FALSE);
        return commands;
    }

    /// A triangle by the old program of the game, which binds all it reads: the lower left half of a square.
    void DrawPlain(VkCommandBuffer commands, float left, float top, float side) {
        const auto x = [](float pixels) { return pixels / WIDTH * 2.0f - 1.0f; };
        // This program gives the clip space of the card, where y goes down.
        const auto y = [](float pixels) { return pixels / HEIGHT * 2.0f - 1.0f; };
        const float vertices[3][3] = { { x(left), y(top), 0.5f }, { x(left), y(top + side), 0.5f }, { x(left + side), y(top + side), 0.5f } };
        static constexpr float REGISTERS[2][4] = { {}, { 1.0f, 0.5f, 0.0f, 1.0f } };
        static constexpr float PIXEL[4] = { 0.5f, 0.5f, 0.5f, 1.0f };
        const auto give = [&](const void* data, size_t bytes, VkDeviceSize alignment) {
            const Slice slice = this->m_test.frames.Upload(bytes, alignment);
            memcpy(slice.data, data, bytes);
            return slice;
        };
        const Slice corners = give(vertices, sizeof(vertices), 4);
        PipelineDesc desc = this->m_test.desc;
        desc.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        desc.blend = false;
        Push push = {};
        push.vertexRegisters = give(REGISTERS, sizeof(REGISTERS), 16).address;
        push.pixelRegisters = give(PIXEL, sizeof(PIXEL), 16).address;
        push.stages[0] = this->m_test.bindless.Sampler({}) << GXVK_STAGE_SAMPLER_SHIFT;
        constexpr VkDeviceSize STRIDE = sizeof(vertices[0]);
        vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, this->m_test.pipelines.Get(desc));
        vkCmdBindVertexBuffers2(commands, 0, 1, &corners.buffer, &corners.offset, nullptr, &STRIDE);
        vkCmdPushConstants(commands, this->m_test.bindless.Layout(), Bindless::PUSH_STAGES, 0, sizeof(push), &push);
        vkCmdDraw(commands, 3, 1, 0, 0);
    }

    std::vector<uint8_t> End(VkCommandBuffer commands) {
        vkCmdEndRendering(commands);
        this->m_test.ReadBack();
        return { this->m_test.readback.mapped, this->m_test.readback.mapped + size_t(WIDTH) * HEIGHT * 4 };
    }

    Test& m_test;
    InterfacePass m_pass;

    private:
    void Make(Picture& picture, uint32_t side, const std::function<std::array<uint8_t, 4>(uint32_t, uint32_t)>& texel) {
        picture.side = side;

        for (uint32_t i = 0; i < side * side; i++) {
            const std::array<uint8_t, 4> colour = texel(i % side, i / side);
            picture.texels.insert(picture.texels.end(), colour.begin(), colour.end());
        }

        ImageDesc desc;
        desc.format = VK_FORMAT_R8G8B8A8_UNORM;
        desc.width = desc.height = side;
        desc.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        desc.name = "Picture of a shape";
        picture.image = this->m_test.context.CreateImage(desc);
        picture.slot = this->m_test.bindless.AddImage(picture.image.view);
        const Slice slice = this->m_test.frames.Upload(picture.texels.size(), 16);
        memcpy(slice.data, picture.texels.data(), picture.texels.size());
        const VkCommandBuffer uploads = this->m_test.frames.Uploads();
        VkBufferImageCopy region = {};
        region.bufferOffset = slice.offset;
        region.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
        region.imageExtent = { side, side, 1 };
        Transition(uploads, picture.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
        vkCmdCopyBufferToImage(uploads, slice.buffer, picture.image.handle, picture.image.layout, 1, &region);
        Transition(uploads, picture.image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    }

    Picture m_art;
    Picture m_disc;
    Picture m_across;
    Picture m_down;
    Picture m_frame;
};

/// The pixels of a cell against the sums. @return the largest distance, in units of 8 bits
int32_t Compare(const Case& one, const std::vector<uint8_t>& pixels, uint32_t cell) {
    constexpr Colour BEHIND = { 0.0f, 0.0f, 1.0f, 1.0f };
    int32_t most = 0;
    uint32_t drawn = 0;

    for (uint32_t i = 0; i < CELL * CELL; i++) {
        const uint32_t column = i % CELL;
        const uint32_t row = i / CELL;
        const bool isCut = one.scissor && (column - one.scissor->offset.x >= one.scissor->extent.width || row - one.scissor->offset.y >= one.scissor->extent.height);
        std::optional<Colour> colour = Colour{};

        // The middle of a pixel is half a pixel right of its number, and so is all that is drawn.
        if (!isCut && column - MARGIN < SHAPE && row - MARGIN < SHAPE) {
            colour = Expected(one, static_cast<float>(column - MARGIN), static_cast<float>(row - MARGIN));
        }

        if (!colour) {
            continue;
        }

        const float alpha = (*colour)[3];
        const float kept = one.draw.blend == InterfaceBlend::Added ? 1.0f : 1.0f - alpha;
        const uint8_t* const pixel = pixels.data() + ((cell / COLUMNS * CELL + row) * WIDTH + cell % COLUMNS * CELL + column) * 4;
        drawn += alpha > 0.0f;

        for (uint32_t part = 0; part < 4; part++) {
            const float wanted = std::min((*colour)[part] * alpha + BEHIND[part] * kept, 1.0f) * 255.0f;
            const uint8_t is = pixel[part == 0 ? 2 : part == 2 ? 0 : part];
            most = std::max(most, static_cast<int32_t>(std::ceil(std::fabs(static_cast<float>(is) - wanted) - 0.5f)));
        }
    }

    // A cell nothing was to be drawn in would prove nothing.
    return drawn > 500 ? most : 255;
}

void WriteSheet(const std::vector<uint8_t>& pixels) {
    const char* const folder = getenv("WOW_VK_SHOTS");
    FILE* const file = folder ? fopen((std::string(folder) + "\\interface-looks.bmp").c_str(), "wb") : nullptr;

    if (!file) {
        return;
    }

    BITMAPFILEHEADER header = {};
    header.bfType = 0x4D42;
    header.bfOffBits = sizeof(header) + sizeof(BITMAPINFOHEADER);
    header.bfSize = header.bfOffBits + static_cast<DWORD>(pixels.size());
    BITMAPINFOHEADER info = {};
    info.biSize = sizeof(info);
    info.biWidth = WIDTH;
    info.biHeight = -static_cast<LONG>(HEIGHT);
    info.biPlanes = 1;
    info.biBitCount = 32;
    fwrite(&header, sizeof(header), 1, file);
    fwrite(&info, sizeof(info), 1, file);
    fwrite(pixels.data(), 1, pixels.size(), file);
    fclose(file);
}

void CheckLooks(Shapes& shapes) {
    const std::vector<Case> cases = shapes.Cases();
    const VkCommandBuffer commands = shapes.Begin();
    bool isDrawn = true;

    for (uint32_t i = 0; i < cases.size(); i++) {
        isDrawn &= shapes.Draw(cases[i], i);
    }

    const std::vector<uint8_t> pixels = shapes.End(commands);
    Expect(isDrawn, "every look is drawn");

    for (uint32_t i = 0; i < cases.size(); i++) {
        const int32_t most = Compare(cases[i], pixels, i);
        printf("  %s: off by %d of 255 at most\n", cases[i].name, most);
        Expect(most <= TOLERANCE, cases[i].name);
    }

    WriteSheet(pixels);
}

/// Draws of the game before and after a look, against the same without it.
void CheckBetween(Shapes& shapes) {
    const Case look = shapes.Cases()[2];
    std::array<std::vector<uint8_t>, 2> pixels;

    for (uint32_t i = 0; i < pixels.size(); i++) {
        const VkCommandBuffer commands = shapes.Begin();
        shapes.DrawPlain(commands, 0.0f, 0.0f, HEIGHT);

        if (i) {
            shapes.Draw(look, 6);
        }

        shapes.DrawPlain(commands, CELL + 40.0f, CELL + 40.0f, 200.0f);
        pixels[i] = shapes.End(commands);
    }

    uint32_t outside = 0;
    uint32_t inside = 0;
    uint32_t over = 0;

    for (uint32_t i = 0; i < WIDTH * HEIGHT; i++) {
        const uint32_t column = i % WIDTH - CELL - MARGIN;
        const uint32_t row = i / WIDTH - CELL - MARGIN;
        const bool isOther = memcmp(&pixels[0][i * 4], &pixels[1][i * 4], 4) != 0;
        const bool isUnderPlain = i % WIDTH > CELL + 40 && i % WIDTH - CELL < i / WIDTH - CELL;
        (column >= SHAPE || row >= SHAPE ? outside : isUnderPlain ? over : inside) += isOther;
    }

    printf("  %u pixels are others inside the shape, %u outside, %u under what is drawn after it\n", inside, outside, over);
    Expect(!outside && !over && inside > 1000, "what the game draws before and after a look is the same with and without it, and lies under and over it");
}

void CheckShared(Shapes& shapes) {
    const std::vector<Case> cases = shapes.Cases();
    const VkCommandBuffer commands = shapes.Begin();
    Case moved = cases[0];
    bool isDrawn = shapes.Draw(moved, 0) && shapes.Draw(moved, 1);
    const uint32_t shared = shapes.m_pass.RecordCount();
    moved.draw.look.grey = 1.0f;
    isDrawn &= shapes.Draw(moved, 2);
    const uint32_t parted = shapes.m_pass.RecordCount();
    // More than there is room for: the rest is the caller's.
    uint32_t count = parted;

    while (count <= InterfacePass::MOST_RECORDS) {
        moved.draw.look.grey = static_cast<float>(count) / (2.0f * InterfacePass::MOST_RECORDS);

        if (!shapes.Draw(moved, 3)) {
            break;
        }

        count++;
    }

    shapes.End(commands);
    Expect(isDrawn && shared == 1 && parted == 2, "two draws of one look share their numbers, another look has its own");
    Expect(count == InterfacePass::MOST_RECORDS, "a submission has room for so many looks, and says so for the next one");
}

void CheckCost(Shapes& shapes) {
    constexpr uint32_t DRAWS = 200;
    Case one = shapes.Cases()[0];
    double milliseconds = 0.0;
    uint64_t allocations = 0;

    // Each slot takes its memory first.
    for (uint32_t frame = 0; frame < 6; frame++) {
        const VkCommandBuffer commands = shapes.Begin();
        const uint64_t before = Allocations();
        const auto start = std::chrono::steady_clock::now();

        for (uint32_t i = 0; i < DRAWS; i++) {
            one.draw.look.to = static_cast<float>(i + 1) / (DRAWS + 1);
            shapes.Draw(one, i % (COLUMNS * ROWS));
        }

        milliseconds = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        allocations = Allocations() - before;
        vkCmdEndRendering(commands);
        shapes.m_test.frames.Submit();
    }

    shapes.m_test.frames.Finish();
    printf("  %u different looks recorded in %.3f ms, %llu allocations\n", DRAWS, milliseconds, static_cast<unsigned long long>(allocations));
    Expect(!allocations, "drawing them allocates nothing");
}

} // namespace

void CheckInterface(Test& test, const char* folder) {
    {
        const uint32_t lines = s_logLines;
        Shapes shapes(test, {});
        const bool isReady = shapes.Wait(50);
        const VkCommandBuffer commands = shapes.Begin();
        const bool isDrawn = shapes.Draw(shapes.Cases()[0], 0);
        const std::vector<uint8_t> pixels = shapes.End(commands);
        bool isPlain = true;

        for (size_t i = 0; i < pixels.size(); i += 4) {
            isPlain &= pixels[i] == 0xFF && !pixels[i + 1] && !pixels[i + 2];
        }

        Expect(!isReady && !shapes.m_pass.HasPrograms() && !isDrawn && isPlain && s_logLines == lines, "without the files no shape of the interface is drawn, the caller is told, and the log says nothing");
    }

    if (!folder) {
        printf("  skipped: the looks of the interface, which need the folder of a player's files\n");
        return;
    }

    Files files;

    for (const Modern::ProgramName& name : { Modern::InterfacePrograms(0).vertex, Modern::InterfacePrograms(0).pixel }) {
        const std::string file = TranslatedPrograms::FileName(name.container, name.stage);
        files[file] = ModernProgramsTest::ReadFile(std::filesystem::path(folder) / file);
    }

    Shapes shapes(test, files);
    const bool isReady = shapes.Wait(20000);
    Expect(isReady, "the pipelines of the interface are made for every number of masks and both blends");

    if (!isReady) {
        return;
    }

#ifdef WOWDECOMP_DEBUG_FEATURES
    test.context.m_refuses = [](const char* name) { return name && !strcmp(name, "Interface records"); };
    const VkCommandBuffer commands = shapes.Begin();
    const bool isRefused = !shapes.Draw(shapes.Cases()[0], 0);
    shapes.End(commands);
    test.context.m_refuses = nullptr;
    Expect(isRefused, "a card without memory for the records leaves the shape to the caller");
#endif
    CheckLooks(shapes);
    CheckBetween(shapes);
    CheckShared(shapes);
    CheckCost(shapes);
}
