// The rays of the sun (SunRaysPass.h), against the same sums made here. The checks work on files made here, with small programs that do the
// steps in short; with the folder of a player's files on the command line these do them too.
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <map>
#include <thread>
#include <vector>
#include "engine/graphics/device/modern-programs/SunRays.h"
#include "engine/graphics/device/vulkan/SunRaysPass.h"
#include "engine/graphics/device/vulkan/TranslatedPrograms.h"
#include "tools/gx-vulkan-test/Test.h"
#include "tools/modern-programs-test/Test.h"

using namespace GxVk;

namespace {

namespace Modern = ModernPrograms;
using ModernProgramsTest::Bytes;
using Files = std::map<std::string, Bytes>;
using Numbers = std::vector<float>;

constexpr uint32_t SIDE = 512;
constexpr uint32_t SMALL = SIDE / 4;
/// As the game has them: the far end of the mountains of the horizon in the depth buffer, and where the sky begins.
constexpr float HORIZON = 0.9990234375f;
constexpr float SKY = HORIZON + 3.0e-7f;
/// All sky, after three spreads of 8 samples of 0.075.
constexpr float OPEN = 0.216f;
constexpr uint32_t SCENE = 0xFF202020;

const char* const CORNERS_VERTEX = R"(
cbuffer Turn : register(b1) { float4 turn; };
struct Out { float4 position : SV_Position; float2 place : A; };
Out main(uint number : SV_VertexID) {
    float2 corner = float2(number == 1 ? 3 : -1, number == 2 ? 3 : -1);
    Out result;
    result.position = float4(corner, 0, 1);
    result.place = corner * turn.xy;
    return result;
}
)";

const char* const MASK_PIXEL = R"(
cbuffer Mask : register(b1) { float4 unread; float4 threshold; float4 coordinates; };
Texture2D depth : register(t0);
SamplerState nearest : register(s0);
struct In { float4 position : SV_Position; float2 place : A; };
float4 main(In input) : SV_Target {
    return depth.Sample(nearest, input.place * coordinates.xy + coordinates.zw).r >= threshold.x ? 1 : 0;
}
)";

const char* const SPREAD_PIXEL = R"(
cbuffer Spread : register(b1) { float4 stepAndShift; float4 sun; float4 reach; };
cbuffer Factor : register(b2) { float4 factor; };
Texture2D image : register(t0);
SamplerState clamps : register(s0);
struct In { float4 position : SV_Position; float2 place : A; };
float4 main(In input) : SV_Target {
    float2 way = (input.place - float2(sun.x, -sun.y)) * stepAndShift.xy * reach.x * factor.x * 135;
    float sum = 0;
    for (int i = 1; i <= 8; i++) {
        sum += image.Sample(clamps, input.place * 0.5 + 0.5 - way * i).r;
    }
    return sum * 0.075;
}
)";

const char* const GLARE_VERTEX = R"(
cbuffer Move : register(b1) { float4 toClip[4]; };
struct In { float3 place : P0; float4 colour : P1; float2 texel : P2; };
struct Out { float4 position : SV_Position; float4 colour : A; float2 texel : B; float3 clip : C; };
Out main(In input) {
    Out result;
    result.position = input.place.x * toClip[0] + input.place.y * toClip[1] + input.place.z * toClip[2] + toClip[3];
    result.colour = input.colour;
    result.texel = input.texel;
    result.clip = result.position.xyw;
    return result;
}
)";

const char* const GLARE_PIXEL = R"(
Texture2D image : register(t0);
Texture2D rays : register(t1);
SamplerState clamps : register(s0);
SamplerState other : register(s1);
struct In { float4 position : SV_Position; float4 colour : A; float2 texel : B; float3 clip : C; };
float4 main(In input) : SV_Target {
    float4 colour = image.Sample(clamps, input.texel) * input.colour;
    colour.a *= 4 * rays.Sample(other, input.clip.xy / input.clip.z * float2(0.5, -0.5) + 0.5).r;
    return colour;
}
)";

Modern::Matrix Same() {
    Modern::Matrix matrix;
    matrix.m = {};
    matrix.m[0] = matrix.m[5] = matrix.m[10] = matrix.m[15] = 1.0f;
    return matrix;
}

/// The sun a little right of the middle, and up.
Modern::SunRayChoice Choose(const Modern::SunRaySettings& settings, const Modern::SunRayValues& values, float across = 0.1f, float up = 0.35f) {
    Modern::Frame frame;
    frame.groundToView = Same();
    frame.viewToClip = Same();
    frame.viewToClip.m[11] = 1.0f;
    frame.viewToClip.m[15] = 0.0f;
    return Modern::ChooseSunRays(settings, {}, frame, { across, up, 1.0f }, {}, values);
}

bool MakeFiles(Files& files) {
    const ModernProgramsTest::Compiler compiler(DXC_EXECUTABLE);
    const Modern::SunRayChoice choice = Choose({}, {});
    bool isMade = true;
    const auto make = [&](const Modern::ProgramName& name, const char* profile, const char* source) {
        Bytes program;
        std::string message;

        if (!compiler.Compile(source, profile, program, message)) {
            printf("  %s\n", message.c_str());
            isMade = false;
            return;
        }

        files[TranslatedPrograms::FileName(name.container, name.stage)] = ModernProgramsTest::MakeContainer({ program }, std::vector<uint32_t>(64, 0));
    };
    make(choice.mask.vertex, "vs_6_0", CORNERS_VERTEX);
    make(choice.mask.pixel, "ps_6_0", MASK_PIXEL);
    make(choice.spread.pixel, "ps_6_0", SPREAD_PIXEL);
    make(choice.glare.vertex, "vs_6_0", GLARE_VERTEX);
    make(choice.glare.pixel, "ps_6_0", GLARE_PIXEL);
    return isMade;
}

float Half(uint16_t bits) {
    const int exponent = bits >> 10 & 31;
    const float rest = static_cast<float>(bits & 1023) / 1024.0f;
    return exponent ? std::ldexp(1.0f + rest, exponent - 15) : std::ldexp(rest, -14);
}

/** Something solid in the depth buffer, in pixels of the small pictures. */
struct Thing {
    VkRect2D rect;
    float depth;
};

/// The ground, a mountain of the horizon left of the sun, and trunks before it.
const std::vector<Thing> THINGS = {
    { { { 0, 80 }, { SMALL, 48 } }, 0.7f },
    { { { 0, 40 }, { 40, 40 } }, HORIZON },
    { { { 60, 0 }, { 4, 80 } }, 0.5f },
    { { { 74, 0 }, { 6, 80 } }, 0.9f },
    { { { 100, 20 }, { 20, 20 } }, 0.5f },
};

/// What the three spreads of a mask come to, by the 512 places each pixel takes its light from on its line to the sun.
///
/// @return the distance of the picture from it, at the mean and at most
std::pair<double, double> Against(const Numbers& result, const std::vector<Thing>& things, const Modern::SunRayChoice& choice, const Modern::SunRayValues& values) {
    Numbers mask(SMALL * SMALL, 1.0f);

    for (const Thing& thing : things) {
        for (uint32_t i = 0; i < thing.rect.extent.width * thing.rect.extent.height; i++) {
            mask[(thing.rect.offset.y + i / thing.rect.extent.width) * SMALL + thing.rect.offset.x + i % thing.rect.extent.width] = 0.0f;
        }
    }

    const auto read = [&](float x, float y) {
        x = std::clamp(x - 0.5f, 0.0f, SMALL - 1.0f);
        y = std::clamp(y - 0.5f, 0.0f, SMALL - 1.0f);
        const uint32_t left = static_cast<uint32_t>(x);
        const uint32_t top = static_cast<uint32_t>(y);
        const uint32_t right = std::min(left + 1, SMALL - 1);
        const uint32_t bottom = std::min(top + 1, SMALL - 1);
        return std::lerp(std::lerp(mask[top * SMALL + left], mask[top * SMALL + right], x - left), std::lerp(mask[bottom * SMALL + left], mask[bottom * SMALL + right], x - left), y - top);
    };
    const float sunX = (choice.sun.x * 0.5f + 0.5f) * SMALL;
    const float sunY = (0.5f - choice.sun.y * 0.5f) * SMALL;
    double sum = 0.0;
    double most = 0.0;
    uint32_t count = 0;

    for (uint32_t y = 3; y < SMALL; y += 7) {
        for (uint32_t x = 3; x < SMALL; x += 7, count++) {
            double light = 0.0;

            for (uint32_t way = 0; way < 512; way++) {
                float left = 1.0f;

                for (uint32_t spread = 0, rest = way; spread < 3; spread++, rest /= 8) {
                    left *= 1.0f - choice.reach * static_cast<float>(rest % 8 + 1) / 8.0f * values.factors[spread] / values.factors[2];
                }

                light += read(sunX + (x + 0.5f - sunX) * left, sunY + (y + 0.5f - sunY) * left);
            }

            const double off = std::fabs(light * 0.075 * 0.075 * 0.075 - result[y * SMALL + x]);
            sum += off;
            most = std::max(most, off);
        }
    }

    return { sum / count, most };
}

/** A scene with its depth, the glare before it, and what draws it with rays. */
class Sun {
    public:
    Sun(Test& test, const Files& files) : m_test(test) {
        test.MakeTargets(SIDE, SIDE);
        this->m_pass.Create(test.context, test.frames, test.bindless, test.pipelines, std::make_shared<TranslatedPrograms>([files](const std::string& name, size_t most, std::vector<std::byte>& bytes) {
            const auto found = files.find(name);
            bytes = found != files.end() && found->second.size() <= most ? found->second : Bytes();
            return !bytes.empty();
        }, std::string()));
        ImageDesc scene;
        scene.format = VK_FORMAT_B8G8R8A8_UNORM;
        scene.width = scene.height = SIDE;
        scene.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
        scene.name = "Scene with a sun";
        this->m_scene = test.context.CreateImage(scene);
        // As that of the back buffer: with its stencil, which the view for the programs leaves out.
        ImageDesc depth;
        depth.format = test.context.m_depthFormat;
        depth.width = depth.height = SIDE;
        depth.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        depth.name = "Depth with a sun";
        this->m_depth = test.context.CreateImage(depth);
        this->m_readback = test.context.CreateBuffer(SIDE * SIDE * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT, BufferMemory::Readback, "Pixels with a sun");
        SamplerDesc sampler;
        sampler.wrapU = sampler.wrapV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        this->m_picture.clampSampler = this->m_picture.textureSampler = test.bindless.Sampler(sampler);
        sampler.mag = sampler.min = VK_FILTER_NEAREST;
        sampler.mip = VK_SAMPLER_MIPMAP_MODE_NEAREST;
        this->m_picture.depth = { test.bindless.AddImage(this->m_depth.view), test.bindless.Sampler(sampler), &this->m_depth };
        this->m_picture.targets = { VK_FORMAT_B8G8R8A8_UNORM, depth.format };
        this->m_picture.width = this->m_picture.height = SIDE;
        this->MakeWhite();
        this->m_values.skyDepth = SKY;
        this->m_view.toClip = Same();
        constexpr std::array<uint32_t, 6> ORDER = { 0, 2, 1, 1, 2, 3 };

        for (size_t i = 0; i < ORDER.size(); i++) {
            const float across = ORDER[i] & 1 ? 1.0f : 0.0f;
            const float down = ORDER[i] & 2 ? 1.0f : 0.0f;
            this->m_view.corners[i] = { { across - 0.5f, 0.5f - down, 0.5f }, { 1.0f, 0.5f, 0.0f, 0.5f }, { across, down } };
        }

        this->Set({}, Choose({}, this->m_values));
    }

    ~Sun() {
        this->m_test.frames.Finish();
        this->m_pass.Destroy();
        this->m_test.bindless.RemoveImage(this->m_picture.depth.slot);
        this->m_test.bindless.RemoveImage(this->m_picture.texture);
        this->m_test.context.DestroyImage(this->m_scene);
        this->m_test.context.DestroyImage(this->m_depth);
        this->m_test.context.DestroyImage(this->m_white);
        this->m_test.context.DestroyBuffer(this->m_readback);
    }

    Sun(const Sun&) = delete;
    Sun& operator=(const Sun&) = delete;

    void Set(const Modern::SunRaySettings& settings, const Modern::SunRayChoice& choice) {
        this->m_view.settings = settings;
        this->m_view.values = this->m_values;
        this->m_view.choice = choice;
    }

    /// Frames until the pass can draw or nothing is on its way, 20 seconds at most.
    SunRaysPass::State Wait() {
        SunRaysPass::State state = SunRaysPass::State::Loading;

        for (uint32_t i = 0; i < 20000 && state == SunRaysPass::State::Loading; i++) {
            state = this->m_pass.Find(this->m_view.settings, this->m_picture.targets);
            this->m_test.frames.Submit();
            std::this_thread::sleep_for(std::chrono::milliseconds(state == SunRaysPass::State::Loading ? 1 : 0));
        }

        return state;
    }

    /// Draws a frame: the solid things, the steps, then the glare over a scene of one colour. The pixels are in m_pixels, the rays in m_rays.
    ///
    /// @return whether the pass had something to draw
    bool Draw(const std::vector<Thing>& things) {
        const bool isReady = this->m_pass.Prepare(this->m_view, this->m_picture);
        // The pass of these targets leaves the states of a draw.
        this->m_test.BeginPass();
        const VkCommandBuffer commands = this->m_test.frames.Commands();
        vkCmdEndRendering(commands);
        this->m_test.bindless.Bind(commands);
        this->Begin(commands, true);

        for (const Thing& thing : things) {
            VkClearAttachment clear = { VK_IMAGE_ASPECT_DEPTH_BIT };
            clear.clearValue.depthStencil.depth = thing.depth;
            const VkClearRect rect = { { { thing.rect.offset.x * 4, thing.rect.offset.y * 4 }, { thing.rect.extent.width * 4, thing.rect.extent.height * 4 } }, 0, 1 };
            vkCmdClearAttachments(commands, 1, &clear, 1, &rect);
        }

        vkCmdEndRendering(commands);

        if (isReady) {
            this->m_pass.DrawSteps(commands);
            this->Begin(commands, false);
            const VkRect2D scissor = { {}, { SIDE, SIDE } };
            vkCmdSetScissor(commands, 0, 1, &scissor);
            this->m_pass.DrawGlare(commands, { 0.5f, 0.5f, static_cast<float>(SIDE), static_cast<float>(SIDE), 0.0f, 1.0f });
            vkCmdEndRendering(commands);
        }

        this->m_pixels = this->Read<uint32_t>(this->m_scene);
        this->m_rays.clear();

        if (isReady) {
            for (const uint16_t bits : this->Read<uint16_t>(this->m_pass.Result())) {
                this->m_rays.push_back(Half(bits));
            }
        }

        return isReady;
    }

    /// Whether the scene has nothing over it.
    bool IsPlain() const {
        return std::ranges::all_of(this->m_pixels, [](uint32_t pixel) { return pixel == SCENE; });
    }

    SunRaysPass m_pass;
    SunRaysPicture m_picture;
    Modern::SunRayValues m_values;
    SunRaysView m_view;
    std::vector<uint32_t> m_pixels;
    Numbers m_rays;

    private:
    void MakeWhite() {
        ImageDesc white;
        white.format = VK_FORMAT_R8G8B8A8_UNORM;
        white.width = white.height = 1;
        white.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        this->m_white = this->m_test.context.CreateImage(white);
        this->m_picture.texture = this->m_test.bindless.AddImage(this->m_white.view);
        const VkCommandBuffer commands = this->m_test.frames.Commands();
        const VkClearColorValue colour = { { 1.0f, 1.0f, 1.0f, 1.0f } };
        const VkImageSubresourceRange range = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
        Transition(commands, this->m_white, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
        vkCmdClearColorImage(commands, this->m_white.handle, this->m_white.layout, &colour, 1, &range);
        Transition(commands, this->m_white, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    }

    /// The pass of the scene, on a new picture or on what it holds.
    void Begin(VkCommandBuffer commands, bool isNew) {
        Transition(commands, this->m_scene, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
        Transition(commands, this->m_depth, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT, VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
        VkRenderingAttachmentInfo colour = { VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO };
        colour.imageView = this->m_scene.targetViews[0];
        colour.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        colour.loadOp = isNew ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
        colour.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        constexpr float GREY = static_cast<float>(SCENE & 0xFF) / 255.0f;
        colour.clearValue.color = { { GREY, GREY, GREY, 1.0f } };
        VkRenderingAttachmentInfo depth = { VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO };
        depth.imageView = this->m_depth.targetViews[0];
        depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        depth.loadOp = colour.loadOp;
        depth.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        depth.clearValue.depthStencil = { 1.0f, 0 };
        VkRenderingInfo rendering = { VK_STRUCTURE_TYPE_RENDERING_INFO };
        rendering.renderArea.extent = { SIDE, SIDE };
        rendering.layerCount = 1;
        rendering.colorAttachmentCount = 1;
        rendering.pColorAttachments = &colour;
        rendering.pDepthAttachment = &depth;
        vkCmdBeginRendering(commands, &rendering);
    }

    template <class Texel>
    std::vector<Texel> Read(Image& image) {
        const VkCommandBuffer commands = this->m_test.frames.Commands();
        Transition(commands, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
        VkBufferImageCopy region = {};
        region.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
        region.imageExtent = { image.width, image.height, 1 };
        vkCmdCopyImageToBuffer(commands, image.handle, image.layout, this->m_readback.handle, 1, &region);
        VkMemoryBarrier2 barrier = { VK_STRUCTURE_TYPE_MEMORY_BARRIER_2 };
        barrier.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
        barrier.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
        barrier.dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT;
        barrier.dstAccessMask = VK_ACCESS_2_HOST_READ_BIT;
        VkDependencyInfo dependency = { VK_STRUCTURE_TYPE_DEPENDENCY_INFO };
        dependency.memoryBarrierCount = 1;
        dependency.pMemoryBarriers = &barrier;
        vkCmdPipelineBarrier2(commands, &dependency);
        this->m_test.frames.Finish();
        std::vector<Texel> texels(static_cast<size_t>(image.width) * image.height);
        memcpy(texels.data(), this->m_readback.mapped, texels.size() * sizeof(Texel));
        return texels;
    }

    Test& m_test;
    Image m_scene;
    Image m_depth;
    Image m_white;
    Buffer m_readback;
};

/// What both kinds of programs do.
void CheckSteps(Sun& sun) {
    Expect(sun.Wait() == SunRaysPass::State::Ready && !sun.m_pass.Bytes(), "the programs of the rays are made from files, and no picture yet");

    for (const uint32_t level : { 2u, 1u }) {
        sun.Set({ level }, Choose({ level }, sun.m_values));
        const bool isDrawn = sun.Wait() == SunRaysPass::State::Ready && sun.Draw(THINGS);
        const auto [mean, most] = isDrawn ? Against(sun.m_rays, THINGS, sun.m_view.choice, sun.m_values) : std::pair(1.0, 1.0);
        printf("  level %u: the rays are off by %.4f at the mean and %.4f at most, of %.3f\n", level, mean, most, OPEN);
        Expect(isDrawn && mean < 0.003 && most < 0.03, "the rays are the light of the sky on the lines to the sun, and the mountains of the horizon hide it");
    }

    Expect(sun.m_pass.Bytes() == SMALL * SMALL * 4, "the two pictures have a quarter of the size");
    sun.Set({}, Choose({}, sun.m_values));
    Expect(sun.Draw({}), "a sky with nothing before it");
    const auto [least, most] = std::ranges::minmax(sun.m_rays);
    // 0.5 of the colour, its alpha, times four times the rays: added to the scene.
    const uint32_t middle = sun.m_pixels[SIDE / 2 * SIDE + SIDE / 2];
    const int32_t red = static_cast<int32_t>(middle >> 16 & 0xFF) - 0x20;
    const int32_t wanted = static_cast<int32_t>(255.0f * 0.5f * 4.0f * OPEN + 0.5f);
    printf("  open sky: rays from %.4f to %.4f; %d is added, %d wanted\n", least, most, red, wanted);
    Expect(std::fabs(least - OPEN) < 0.002f && std::fabs(most - OPEN) < 0.002f && std::abs(red - wanted) <= 2 && sun.m_pixels[0] == SCENE, "it has nearly the glare without rays, where the glare is and not beside it");
    Expect(sun.Draw({ { { {}, { SMALL, SMALL } }, 0.5f } }) && sun.IsPlain(), "behind a wall there is none, to the byte");
    Expect(sun.Draw({ { { {}, { SMALL, SMALL } }, HORIZON } }) && sun.IsPlain(), "nor behind a mountain of the horizon");
}

void CheckOutside(Sun& sun) {
    // One step after the other out of the picture, across: the glare goes down to nothing before the choice says there is none.
    float last = 1.0f;
    float greatestStep = 0.0f;
    uint32_t drawn = 0;

    for (float across = 0.9f; across < 1.6f; across += 0.02f) {
        const Modern::SunRayChoice choice = Choose({}, sun.m_values, across, 0.2f);
        const float share = choice.glareDraw == Modern::SunGlareDraw::WithRays ? choice.alpha : 0.0f;
        greatestStep = std::max(greatestStep, std::fabs(share - last));
        last = share;
        drawn += share > 0.0f;
    }

    Expect(greatestStep < 0.08f && last == 0.0f && drawn > 20, "the rays of a sun out of the picture fade without a jump");
    sun.Set({}, Choose({}, sun.m_values, 1.2f, 0.2f));
    const bool isDrawn = sun.Draw(THINGS);
    const auto [mean, most] = isDrawn ? Against(sun.m_rays, THINGS, sun.m_view.choice, sun.m_values) : std::pair(1.0, 1.0);
    printf("  the sun outside: off by %.4f at the mean and %.4f at most\n", mean, most);
    Expect(isDrawn && mean < 0.003 && most < 0.03, "and lie on the lines to it");
    sun.Set({}, Choose({}, sun.m_values));
}

#ifdef TOUNDRA_DEBUG_FEATURES
/// Pictures as large as the screen that find no room become smaller ones, and are asked for again later, not in every frame.
void CheckSmaller(Test& test, Sun& sun) {
    const Modern::SunRayValues before = sun.m_values;
    const auto bytesAt = [&](Modern::PictureScale scale) {
        Modern::SunRayValues values = before;
        values.scale = scale;
        return Modern::DescribeSunRayPictures({}, {}, sun.m_picture.width, sun.m_picture.height, values).bytes;
    };
    uint32_t asked = 0;
    uint32_t refused = 1;
    test.context.m_refuses = [&](const char* name) { return name && !strcmp(name, "Sun rays") && asked++ < refused; };
    const auto prepare = [&] {
        const bool isReady = sun.m_pass.Prepare(sun.m_view, sun.m_picture);
        test.frames.Submit();
        return isReady;
    };
    sun.m_values.scale = Modern::PictureScale::Screen;
    sun.Set({}, Choose({}, sun.m_values));
    Expect(prepare() && sun.m_pass.Bytes() == bytesAt(Modern::PictureScale::Half) && asked == 3, "rays that find no room at the size of the screen are made at half of it");
    Expect(prepare() && sun.m_pass.Bytes() == bytesAt(Modern::PictureScale::Half) && asked == 3, "and the large ones are not asked for in the next frame");
    bool isReady = true;

    for (uint32_t i = 0; i < 100 && sun.m_pass.Bytes() != bytesAt(Modern::PictureScale::Screen); i++) {
        isReady = prepare() && isReady;
    }

    Expect(isReady && sun.m_pass.Bytes() == bytesAt(Modern::PictureScale::Screen) && asked == 5, "but some frames later, and the rays are there all the while");
    sun.m_pass.Leave();
    asked = 0;
    refused = 2;
    Expect(prepare() && sun.m_pass.Bytes() == bytesAt(Modern::PictureScale::Quarter) && asked == 4, "or at a quarter where half has no room either");
    test.context.m_refuses = nullptr;
    sun.m_values = before;
    sun.Set({}, Choose({}, sun.m_values));
}
#endif

void CheckMemory(Test& test, Sun& sun) {
    const auto now = std::chrono::steady_clock::now();
    sun.m_pass.Update(now);
    sun.m_pass.Update(now + SunRaysPass::KEPT_FOR / 2);
    const bool isKept = sun.m_pass.Bytes() != 0;
    sun.m_pass.Update(now + SunRaysPass::KEPT_FOR * 2);
    Expect(isKept && !sun.m_pass.Bytes(), "the pictures go some seconds after the last rays");
    sun.Set({}, Choose({}, sun.m_values, 3.0f));
    Expect(!sun.Draw({}) && sun.IsPlain() && !sun.m_pass.Bytes(), "a sun out of the view has no step and takes nothing");
    sun.Set({ 0 }, Choose({ 0 }, sun.m_values));
    Expect(!sun.Draw({}) && sun.IsPlain() && !sun.m_pass.Bytes(), "nor has the setting at 0");
    sun.Set({}, Choose({}, sun.m_values));
#ifdef TOUNDRA_DEBUG_FEATURES
    test.context.m_refuses = [](const char* name) { return name && !strcmp(name, "Sun rays"); };
    Expect(!sun.Draw({}) && sun.IsPlain() && !sun.m_pass.Bytes() && sun.m_pass.Find({}, sun.m_picture.targets) == SunRaysPass::State::Loading, "a card that refuses the pictures has no rays, and the caller is told");
    test.context.m_refuses = nullptr;
    Expect(sun.Wait() == SunRaysPass::State::Ready && sun.Draw({}) && !sun.IsPlain(), "and it has them again some frames later, when it can");
    CheckSmaller(test, sun);
#endif
}

#ifdef TOUNDRA_DEBUG_FEATURES
/// For rays that were never drawn: the records are made once.
void CheckRecordsRefused(Test& test, Sun& sun) {
    sun.Set({}, Choose({}, sun.m_values));
    Expect(sun.Wait() == SunRaysPass::State::Ready, "the rays are ready before any memory is taken");
    uint32_t asked = 0;
    uint32_t pictures = 0;
    test.context.m_refuses = [&](const char* name) {
        const bool isRecords = name && !strcmp(name, "Sun ray records");
        asked += isRecords;
        pictures += name && !strcmp(name, "Sun rays");
        return isRecords;
    };
    const bool isPlain = !sun.Draw({}) && sun.IsPlain() && !sun.Draw({}) && sun.IsPlain();
    Expect(isPlain && asked == 1 && !pictures && !sun.m_pass.Bytes() && sun.m_pass.Find({}, sun.m_picture.targets) == SunRaysPass::State::Loading, "a card that refuses the records is asked once, and not for the pictures");
    test.context.m_refuses = nullptr;
    Expect(sun.Wait() == SunRaysPass::State::Ready && sun.Draw({}) && !sun.IsPlain(), "and the rays are there some frames later");
}
#endif

} // namespace

void CheckSunRays(Test& test, const char* folder) {
    {
        Sun sun(test, {});
        Expect(sun.Wait() == SunRaysPass::State::Never && !sun.Draw({}) && sun.IsPlain() && !sun.m_pass.Bytes(), "without the files the sun has no rays, and no memory is taken");
    }

    Files files;
    const bool isMade = MakeFiles(files);
    Expect(isMade, "the small programs of the rays are compiled");

    if (isMade) {
#ifdef TOUNDRA_DEBUG_FEATURES
        {
            Sun sun(test, files);
            CheckRecordsRefused(test, sun);
        }
#endif
        Sun sun(test, files);
        CheckSteps(sun);
        CheckOutside(sun);
        CheckMemory(test, sun);
    }

    if (folder) {
        for (auto& [name, bytes] : files) {
            bytes = ModernProgramsTest::ReadFile(std::filesystem::path(folder) / name);
        }

        Sun sun(test, files);
        CheckSteps(sun);
        CheckOutside(sun);
    }
}
