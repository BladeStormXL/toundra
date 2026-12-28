// The particles and the ribbons of the newer models in windows (WindowScenes.h) beside those of the world, in one submission. With small programs
// that show where they are and what colour they were given, so that a view that read the blocks of another one is seen; with the folder of a
// player's files on the command line by these. Then how the particles of the world fade before a depth, and by their own.
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <map>
#include <string>
#include <thread>
#include <vector>
#include "engine/graphics/device/modern-programs/Ribbon.h"
#include "engine/graphics/device/vulkan/FileParticles.h"
#include "engine/graphics/device/vulkan/FileRibbons.h"
#include "engine/graphics/device/vulkan/TranslatedPrograms.h"
#include "engine/graphics/device/vulkan/ViewportRect.h"
#include "engine/graphics/device/vulkan/WindowScenes.h"
#include "engine/graphics/device/vulkan/WorldTables.h"
#include "tools/gx-vulkan-test/Test.h"
#include "tools/modern-programs-test/Test.h"

using namespace GxVk;

namespace {

namespace Modern = ModernPrograms;
using ModernProgramsTest::Bytes;
using Files = std::map<std::string, Bytes>;

/// Four views: two across, two down.
constexpr uint32_t VIEW_SIDE = 48;
constexpr uint32_t SIDE = 2 * VIEW_SIDE;
constexpr uint32_t VIEWS = 4;

/// What a pass draws.
constexpr uint32_t PARTICLES = 1;
constexpr uint32_t RIBBONS = 2;

const char* const PARTICLE_VERTEX = R"(
cbuffer Projection : register(b4) { float4 toClip[4]; };
struct In { float3 place : P0; float4 colour : P1; float2 tile : P2; float2 cut : P3; };
struct Out { float4 position : SV_Position; float4 colour : A; float2 cut : B; };
Out main(In input) {
    float4 view = float4(input.place, 1);
    Out result;
    result.position = float4(dot(toClip[0], view), dot(toClip[1], view), dot(toClip[2], view), dot(toClip[3], view));
    result.colour = input.colour;
    result.cut = input.cut;
    return result;
}
)";

const char* const RIBBON_VERTEX = R"(
cbuffer Look : register(b0) { float4 look[13]; };
cbuffer Curve : register(b1) { float4 curve[209]; };
struct Out { float4 position : SV_Position; float4 colour : A; };
Out main(uint number : P0) {
    uint step = number >> 1;
    uint piece = step / 4;
    float t = (step % 4) / 4.0;
    uint row = 1 + piece * 8 + (number & 1) * 4;
    float3 place = curve[row].xyz + t * (curve[row + 1].xyz + t * (curve[row + 2].xyz + t * curve[row + 3].xyz));
    Out result;
    result.position = place.x * look[4] + place.y * look[5] + place.z * look[6] + look[7];
    result.colour = look[12];
    return result;
}
)";

const char* const PIXEL = R"(
struct In { float4 position : SV_Position; float4 colour : A; };
float4 main(In input) : SV_Target { return input.colour; }
)";

/// The one of a soft edge: a quarter of the rate, one over the farthest and the form. The unit of the depth is its alpha.
const char* const SOFT_PIXEL = R"(
cbuffer Surface : register(b0) { float4 rows[8]; };
struct In { float4 position : SV_Position; float4 colour : A; float2 cut : B; };
float4 main(In input) : SV_Target { return float4(input.cut.y / 4, rows[7].y, rows[7].w, rows[7].z); }
)";

/// How the particles of a view fade. They are one unit away.
struct Fade {
    /// There is a depth of the view: something is BEHIND units away, everywhere.
    static constexpr float BEHIND = 1.25f;
    bool hasDepth = false;
    bool softEdge = true;
    bool isWindow = false;
    float rate = 1.0f;
    float form = 0.0f;
    float oneOverFarthest = 0.0f;

    /// The share of them that is seen, as the programs of the newer clients count it.
    float Shown() const {
        const float share = std::min((BEHIND - 1.0f) * this->rate, 1.0f);
        const float edge = this->hasDepth && this->softEdge ? std::lerp(std::pow(share, 1.2f), std::pow(share, 0.7f), this->form) : 1.0f;
        const float ofDistance = this->oneOverFarthest > 0.0f && !this->isWindow ? std::pow(1.0f / 16.5f, 0.6f) * std::clamp(5.0f - 5.0f * this->oneOverFarthest, 0.0f, 1.0f) : 1.0f;
        return edge * ofDistance;
    }
};

/** A square of particles on the left and a ribbon on the right, one unit before the eye, as four views show them: the first and the last are of the world, the others are windows. */
class Stage {
    public:
    Stage(Test& test, const Files& files) : m_test(test) {
        test.MakeTargets(SIDE, SIDE);
        const auto programs = std::make_shared<TranslatedPrograms>([files](const std::string& name, size_t most, std::vector<std::byte>& bytes) {
            const auto found = files.find(name);
            bytes = found != files.end() && found->second.size() <= most ? found->second : Bytes();
            return !bytes.empty();
        }, std::string());
        this->m_particles.Create(test.context, test.frames, test.bindless, test.pipelines, programs);
        this->m_ribbons.Create(test.context, test.frames, test.bindless, test.pipelines, programs);
        this->m_windows.Create(test.context, test.frames);
        this->m_ofWorld.Create(test.context, test.frames);
        this->m_white = this->MakeFlat(1.0f, this->m_whiteSlot);
        this->m_behind = this->MakeFlat(Fade::BEHIND, this->m_behindSlot);
        this->m_texture = this->m_tables.CreateTexture();
        this->m_tables.SetTexture(this->m_texture, this->m_whiteSlot);
    }

    ~Stage() {
        this->m_test.frames.Finish();
        this->m_particles.Destroy();
        this->m_ribbons.Destroy();
        this->m_windows.Destroy();
        this->m_ofWorld.Destroy();
        this->m_test.bindless.RemoveImage(this->m_whiteSlot);
        this->m_test.context.DestroyImage(this->m_white);
        this->m_test.bindless.RemoveImage(this->m_behindSlot);
        this->m_test.context.DestroyImage(this->m_behind);
    }

    Stage(const Stage&) = delete;
    Stage& operator=(const Stage&) = delete;

    static bool IsWindow(uint32_t view) { return view == 1 || view == 2; }

    /**
     * Draws some of the views in one submission, in their order.
     *
     * @param what  PARTICLES, RIBBONS
     * @return whether all of them were drawn
     */
    bool Draw(std::initializer_list<uint32_t> views, uint32_t what) {
        const TargetFormats targets = { this->m_test.desc.colorFormat, this->m_test.desc.depthFormat, this->m_test.depth.samples };
        FileRibbonDraw ribbon;

        // 20 seconds at most.
        for (uint32_t i = 0; i < 20000; i++) {
            this->m_ribbons.Refuses(1, ribbon.blend, targets);

            if (this->m_particles.Find(this->Emitter(), targets, false, this->m_tables) != FileParticles::State::Loading && this->HasRibbons(targets)) {
                break;
            }

            this->m_test.frames.Submit();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }

        const VkCommandBuffer commands = this->m_test.BeginPass();
        this->m_test.bindless.Bind(commands);
        vkCmdSetDepthTestEnable(commands, VK_FALSE);
        vkCmdSetDepthWriteEnable(commands, VK_FALSE);
        bool isDrawn = true;

        for (const uint32_t view : views) {
            isDrawn &= this->DrawView(commands, view, what, targets);
        }

        vkCmdEndRendering(commands);
        this->m_test.ReadBack();
        return isDrawn;
    }

    /// The part of the last picture a view is in.
    std::vector<uint8_t> Picture(uint32_t view) const {
        std::vector<uint8_t> picture(4 * VIEW_SIDE * VIEW_SIDE);

        for (uint32_t y = 0; y < VIEW_SIDE; y++) {
            memcpy(picture.data() + 4 * VIEW_SIDE * y, this->m_test.Pixel(view % 2 * VIEW_SIDE, view / 2 * VIEW_SIDE + y), 4 * VIEW_SIDE);
        }

        return picture;
    }

    /// Red, green and blue in the middle of the particles or of the ribbon of a view.
    std::array<int32_t, 3> Middle(uint32_t view, bool isRibbon) const {
        const uint8_t* const texel = this->m_test.Pixel(view % 2 * VIEW_SIDE + VIEW_SIDE / 2 + (isRibbon ? 6 : -6), view / 2 * VIEW_SIDE + VIEW_SIDE / 2);
        return { texel[2], texel[1], texel[0] };
    }

    Fade m_fade;
    /// The particles are lit, by a light of each view; without, they show their colours.
    bool m_isLit = false;
    /// A fog that covers everything, in the second window alone.
    bool m_hasFog = false;
    /// In place of the light: a blue lamp in the first window.
    bool m_hasLamp = false;

    private:
    FileParticleDraw Emitter() const {
        FileParticleDraw emitter;
        emitter.vertexCount = 6;
        emitter.textures[0] = this->m_texture;
        emitter.unlit = !this->m_isLit;
        emitter.softEdge = this->m_fade.softEdge;
        return emitter;
    }

    /// Whether the programs of the ribbons are there, or never will be.
    bool HasRibbons(const TargetFormats& targets) {
        FileRibbonView view;
        FileRibbonPass pass;
        this->MakeRibbon(0, view);
        const SceneOfPicture* const scene = this->m_ofWorld.Make(this->Frame(0), { Modern::LightSource::Cells, true });
        pass.scene = scene;
        pass.viewport = { 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 1.0f };
        this->m_ribbons.Prepare(view, pass, targets, this->m_tables);
        return !this->m_ribbons.Counts().loading;
    }

    Modern::SceneFrame Frame(uint32_t view) const {
        // Each its own way to the clip space.
        constexpr std::array<float, VIEWS> SCALES = { 1.6f, 0.8f, 1.2f, 1.6f };
        Modern::SceneFrame frame;
        SamplerDesc sampler;
        frame.frame.layerSampler = frame.frame.clampSampler = frame.clampUSampler = frame.clampVSampler = frame.clampBothSampler = frame.nearestSampler = this->m_test.bindless.Sampler(sampler);
        frame.frame.width = frame.frame.height = SIDE;
        frame.black = frame.grey = frame.frame.shadowMask = frame.frame.light0 = frame.frame.light1 = Bindless::BLACK_SLOT;
        frame.frame.viewToClip = {};
        frame.frame.viewToClip.m[0] = frame.frame.viewToClip.m[5] = SCALES[view];
        frame.frame.viewToClip.m[10] = frame.frame.viewToClip.m[11] = 1.0f;
        frame.frame.viewToClip.m[14] = -0.1f;
        frame.frame.viewToClip.m[15] = 0.0f;
        return frame;
    }

    /// Up along the right side, in the colour of the view.
    void MakeRibbon(uint32_t view, FileRibbonView& to) {
        constexpr std::array<Modern::RibbonColour, VIEWS> COLOURS = { Modern::RibbonColour{ 1.0f, 1.0f, 1.0f, 1.0f }, Modern::RibbonColour{ 1.0f, 0.0f, 0.0f, 1.0f }, Modern::RibbonColour{ 0.0f, 1.0f, 0.0f, 1.0f },
            Modern::RibbonColour{ 1.0f, 1.0f, 1.0f, 1.0f } };
        std::array<Modern::RibbonPoint, 4> points;

        for (size_t i = 0; i < points.size(); i++) {
            const float height = -0.45f + 0.3f * static_cast<float>(i);
            points[i] = { { Modern::Vector3{ 0.05f, height, 1.0f }, Modern::Vector3{ 0.45f, height, 1.0f } }, 0.2f * static_cast<float>(i), COLOURS[view] };
        }

        this->m_pieces.clear();
        this->m_parts.clear();
        this->m_cut = {};
        this->m_cut.pieceCount = Modern::MakeRibbonCurve(points, 1.0f, this->m_pieces);
        Modern::CutRibbons(this->m_pieces, { &this->m_cut, 1 }, this->m_ribbons.Room(), this->m_parts);
        this->m_ribbon.textures[0] = this->m_texture;
        to.toView = {};
        to.toView.m[0] = to.toView.m[5] = to.toView.m[10] = to.toView.m[15] = 1.0f;
        to.pieces = this->m_pieces;
        to.parts = this->m_parts;
        to.draws = { &this->m_ribbon, 1 };
        to.cuts = { &this->m_cut, 1 };
    }

    bool DrawView(VkCommandBuffer commands, uint32_t view, uint32_t what, const TargetFormats& targets) {
        constexpr std::array<Modern::Vector3, VIEWS> COLOURS = { Modern::Vector3{ 1.0f, 1.0f, 1.0f }, Modern::Vector3{ 1.0f, 0.0f, 0.0f }, Modern::Vector3{ 0.0f, 1.0f, 0.0f }, Modern::Vector3{ 1.0f, 1.0f, 1.0f } };
        const Modern::SceneFrame frame = this->Frame(view);
        Modern::Lamp lamp;
        lamp.colour = { 0.0f, 0.0f, 1.0f };
        // Behind the particles, which face away from the eye.
        lamp.place = { 0.0f, 0.0f, 2.0f };
        lamp.end = 10.0f;
        const SceneOfPicture* scene = IsWindow(view) ? this->m_windows.Make(frame, { Modern::LightSource::Cells, true }, std::span<const Modern::Lamp>(&lamp, this->m_hasLamp && view == 1 ? 1 : 0)) : this->m_ofWorld.Make(frame, { Modern::LightSource::Cells, true });

        if (!scene) {
            return false;
        }

        constexpr float WHOLE = static_cast<float>(VIEW_SIDE);
        const VkViewport viewport = { static_cast<float>(view % 2) * WHOLE + ViewportRect::HALF_PIXEL, static_cast<float>(view / 2) * WHOLE + ViewportRect::HALF_PIXEL, WHOLE, WHOLE, 0.0f, 1.0f };
        bool isDrawn = true;

        if (what & PARTICLES) {
            const Modern::Vector3 colour = this->m_isLit ? Modern::Vector3{ 1.0f, 1.0f, 1.0f } : COLOURS[view];
            std::array<FileParticleVertex, 6> vertices = {};

            for (uint32_t i = 0; i < vertices.size(); i++) {
                constexpr uint32_t CORNERS[] = { 0, 1, 2, 2, 1, 3 };
                const uint32_t corner = CORNERS[i];
                vertices[i] = { { corner & 1 ? -0.05f : -0.45f, corner & 2 ? 0.45f : -0.45f, 1.0f }, { colour.x, colour.y, colour.z, 1.0f }, { corner & 1 ? 1.0f : 0.0f, corner & 2 ? 1.0f : 0.0f }, { 0.0f, this->m_fade.rate }, {}, {} };
            }

            Modern::Light light;
            light.sunColour = {};
            light.skyAmbient = light.horizonAmbient = light.groundAmbient = this->m_hasLamp ? Modern::Vector3() : COLOURS[view];
            Modern::Fog fog;
            fog.density = 100.0f;
            fog.end = 0.5f;
            fog.nearColour = fog.farColour = fog.lowNearColour = fog.lowFarColour = { 0.0f, 0.0f, 1.0f };
            FileParticleDraw emitter = this->Emitter();
            emitter.light = &light;
            FileParticleView given;
            given.frame.frame.fogs = { &fog, this->m_hasFog && view == 2 ? 1u : 0u };
            given.vertices = vertices;
            given.draws = { &emitter, 1 };
            given.edgeForm = this->m_fade.form;
            given.oneOverFarthest = this->m_fade.oneOverFarthest;
            given.window = this->m_fade.isWindow;
            FileParticlePass pass = FileParticlePass::Of(given);
            pass.scene = scene;
            pass.viewDepth = this->m_fade.hasDepth ? this->m_behindSlot : 0;
            pass.nearestSampler = frame.nearestSampler;
            pass.ownLights = true;
            this->m_particles.Prepare(pass, targets, this->m_tables);
            isDrawn &= this->m_particles.CanDraw(0, targets);

            if (this->m_particles.CanDraw(0, targets)) {
                vkCmdSetPrimitiveTopology(commands, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST);
                vkCmdSetViewport(commands, 0, 1, &viewport);
                this->m_particles.Begin(commands);
                this->m_particles.Draw(commands, 0);
            }
        }

        if (what & RIBBONS) {
            FileRibbonView ribbon;
            this->MakeRibbon(view, ribbon);
            FileRibbonPass pass;
            pass.scene = scene;
            pass.viewport = viewport;
            this->m_ribbons.Prepare(ribbon, pass, targets, this->m_tables);
            isDrawn &= this->m_ribbons.CanDraw(0, targets);

            if (this->m_ribbons.CanDraw(0, targets)) {
                const VkViewport turned = FileRibbons::Viewport(viewport);
                vkCmdSetPrimitiveTopology(commands, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP);
                vkCmdSetViewport(commands, 0, 1, &turned);
                this->m_ribbons.Draw(commands, 0);
            }
        }

        return isDrawn;
    }

    /// A picture of one number, and its slot.
    Image MakeFlat(float number, uint32_t& slot) {
        ImageDesc desc;
        desc.width = desc.height = SIDE;
        desc.format = VK_FORMAT_R16G16B16A16_SFLOAT;
        desc.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        Image image = this->m_test.context.CreateImage(desc);
        const VkCommandBuffer uploads = this->m_test.frames.Uploads();
        const VkImageSubresourceRange all = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
        const VkClearColorValue colour = { { number, number, number, number } };
        Transition(uploads, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
        vkCmdClearColorImage(uploads, image.handle, image.layout, &colour, 1, &all);
        Transition(uploads, image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
        slot = this->m_test.bindless.AddImage(image.view);
        return image;
    }

    Test& m_test;
    FileParticles m_particles;
    FileRibbons m_ribbons;
    WindowScenes m_windows;
    /// What stands for the scene of the buildings.
    WindowScenes m_ofWorld;
    WorldTables m_tables;
    Image m_white;
    uint32_t m_whiteSlot = 0;
    /// The depth of the view.
    Image m_behind;
    uint32_t m_behindSlot = 0;
    uint32_t m_texture = 0;
    FileRibbonDraw m_ribbon;
    Modern::RibbonCut m_cut;
    std::vector<Modern::RibbonPiece> m_pieces;
    std::vector<Modern::RibbonPart> m_parts;
};

void CheckViews(Stage& stage, uint32_t what, const char* of) {
    printf("  %s\n", of);
    std::array<std::vector<uint8_t>, VIEWS> alone;
    bool isDrawn = true;

    for (uint32_t view = 0; view < VIEWS; view++) {
        isDrawn &= stage.Draw({ view }, what);
        alone[view] = stage.Picture(view);
    }

    Expect(isDrawn, "those of the world and those of a window are drawn, each in a submission of its own");
    Expect(alone[0] == alone[3] && alone[0] != alone[1] && alone[0] != alone[2] && alone[1] != alone[2], "with the projection and the colours of each");

    for (const std::initializer_list<uint32_t>& order : { std::initializer_list<uint32_t>{ 0, 1, 2, 3 }, std::initializer_list<uint32_t>{ 1, 0, 3, 2 }, std::initializer_list<uint32_t>{ 2, 1, 3, 0 } }) {
        bool isSame = stage.Draw(order, what);

        for (uint32_t view = 0; view < VIEWS; view++) {
            isSame &= stage.Picture(view) == alone[view];
        }

        Expect(isSame, "all four in one submission are the same to the byte, whatever their order");
    }
}

void CheckFiles(Test& test, const Files& files) {
    {
        Stage stage(test, files);
        Expect(stage.Draw({ 1, 2 }, PARTICLES | RIBBONS), "two windows are drawn before there is any world");
    }

    Stage stage(test, files);
    CheckViews(stage, PARTICLES, "particles");
    CheckViews(stage, RIBBONS, "ribbons");
    CheckViews(stage, PARTICLES | RIBBONS, "both");
}

/// @param isSmall  the soft program is SOFT_PIXEL
void CheckFades(Test& test, const Files& files, bool isSmall) {
    Stage stage(test, files);
    const auto draw = [&](const Fade& fade) {
        stage.m_fade = fade;
        return stage.Draw({ 0 }, PARTICLES) ? stage.Middle(0, false) : std::array<int32_t, 3>{ -1, -1, -1 };
    };
    // Hard edges are drawn until the program of the soft ones is there.
    const std::array<int32_t, 3> hard = draw({});

    for (uint32_t i = 0; i < 500 && draw({ .hasDepth = true }) == hard; i++) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }

    const auto expect = [&](const Fade& fade, const char* what) {
        const std::array<int32_t, 3> seen = draw(fade);
        const bool isSoft = fade.hasDepth && fade.softEdge;
        const std::array<float, 3> wanted = isSmall && isSoft ? std::array{ fade.rate / 4.0f, fade.isWindow ? 0.0f : fade.oneOverFarthest, fade.form } : std::array{ isSmall ? 1.0f : fade.Shown(), 1.0f, 1.0f };
        // What is behind is blue: with the programs of the files the red says how much is seen.
        const size_t numbers = isSmall ? 3 : 1;
        bool isRight = true;

        for (size_t i = 0; i < numbers; i++) {
            isRight &= std::abs(static_cast<float>(seen[i]) - 255.0f * wanted[i]) <= 2.0f;
        }

        printf("  %s: %d %d %d, of %.1f\n", what, seen[0], seen[1], seen[2], static_cast<double>(255.0f * wanted[0]));
        Expect(isRight, what);
    };
    expect({ .hasDepth = true, .softEdge = false, .form = 1.0f }, "an emitter that is not soft is whole before a wall");
    expect({ .hasDepth = true }, "a soft one fades over one yard");
    expect({ .hasDepth = true, .rate = 2.0f }, "over half a yard it is seen more");
    expect({ .hasDepth = true, .form = 1.0f }, "with the other form of the edge too");
    expect({ .hasDepth = true, .rate = 2.0f, .form = 0.25f, .oneOverFarthest = 0.9f }, "the edge and the distance count together");
    expect({ .hasDepth = true, .isWindow = true, .form = 1.0f, .oneOverFarthest = 0.5f }, "those of a window do not fade by their distance");

    // The small program of a hard edge reads none of it.
    if (!isSmall) {
        expect({ .oneOverFarthest = 0.5f }, "a hard one near the eye fades by its distance");
    }
}

} // namespace

void CheckWindowEffects(Test& test, const char* folder) {
    // The entries the renderers take: one texture, all fogs and lights, a hard edge.
    constexpr std::string_view PARTICLE_VERTEX_FILE = "particle_color_t2";
    constexpr std::string_view PARTICLE_PIXEL_FILE = "particle_mod";
    const Modern::ProgramPair ribbon = Modern::RibbonPrograms(1, false);
    const ModernProgramsTest::Compiler compiler(DXC_EXECUTABLE);
    Bytes particleVertex;
    Bytes ribbonVertex;
    Bytes pixel;
    Bytes softPixel;
    std::string message;
    const bool isMade = compiler.Compile(PARTICLE_VERTEX, "vs_6_0", particleVertex, message) && compiler.Compile(RIBBON_VERTEX, "vs_6_0", ribbonVertex, message) && compiler.Compile(PIXEL, "ps_6_0", pixel, message) && compiler.Compile(SOFT_PIXEL, "ps_6_0", softPixel, message);
    Expect(isMade, "the small programs of the particles and the ribbons of windows are compiled");

    if (!isMade) {
        printf("  %s\n", message.c_str());
        return;
    }

    const std::vector<uint32_t> entries(1024, 0);
    // That of one texture with a soft edge and without a cut of the alpha.
    constexpr size_t SOFT_ENTRY = 18;
    std::vector<uint32_t> particleEntries = entries;
    particleEntries[SOFT_ENTRY] = 1;
    Files files;
    files[TranslatedPrograms::FileName(PARTICLE_VERTEX_FILE, Modern::Stage::Vertex)] = ModernProgramsTest::MakeContainer({ particleVertex }, entries);
    files[TranslatedPrograms::FileName(PARTICLE_PIXEL_FILE, Modern::Stage::Pixel)] = ModernProgramsTest::MakeContainer({ pixel, softPixel }, particleEntries);
    files[TranslatedPrograms::FileName(ribbon.vertex.container, ribbon.vertex.stage)] = ModernProgramsTest::MakeContainer({ ribbonVertex }, entries);
    files[TranslatedPrograms::FileName(ribbon.pixel.container, ribbon.pixel.stage)] = ModernProgramsTest::MakeContainer({ pixel }, entries);
    printf("  with small programs\n");
    CheckFiles(test, files);
    CheckFades(test, files, true);

    if (!folder) {
        return;
    }

    for (auto& [name, bytes] : files) {
        bytes = ModernProgramsTest::ReadFile(std::filesystem::path(folder) / name);
    }

    printf("  with the programs of the player's files\n");
    CheckFiles(test, files);
    CheckFades(test, files, false);
    Stage stage(test, files);
    const auto say = [&](const char* what) {
        const std::array<int32_t, 3> world = stage.Middle(0, false);
        const std::array<int32_t, 3> first = stage.Middle(1, false);
        const std::array<int32_t, 3> second = stage.Middle(2, false);
        printf("  the particles with %s: in the world %d %d %d, in the windows %d %d %d and %d %d %d\n", what, world[0], world[1], world[2], first[0], first[1], first[2], second[0], second[1], second[2]);
        return std::array{ world, first, second };
    };
    stage.m_isLit = true;
    bool isDrawn = stage.Draw({ 0, 1, 2 }, PARTICLES);
    const auto lit = say("a light each");
    Expect(isDrawn && lit[0][0] == lit[0][1] && lit[1][0] > lit[1][1] + 50 && lit[2][1] > lit[2][0] + 50, "each window has its own light");
    stage.m_hasFog = true;
    isDrawn = stage.Draw({ 0, 1, 2 }, PARTICLES);
    const auto fogged = say("a blue fog in the second window");
    Expect(isDrawn && fogged[0] == lit[0] && fogged[1] == lit[1] && fogged[2][2] > fogged[2][1] + 50, "and its own fog");
    stage.m_hasFog = false;
    stage.m_hasLamp = true;
    isDrawn = stage.Draw({ 0, 1, 2 }, PARTICLES);
    const auto lamps = say("a blue lamp in the first window");
    Expect(isDrawn && lamps[0] == lamps[2] && lamps[1][2] > lamps[1][0] + 50, "and its own lamps");
}
