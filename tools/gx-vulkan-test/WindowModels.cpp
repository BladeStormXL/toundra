// The models of windows (WindowScenes.h) beside those of the world, in one submission and without any world. With small programs that show where a
// model is, so that a view that read the blocks of another one is seen; with the folder of a player's files on the command line by these, lit.
#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <map>
#include <string>
#include <thread>
#include <vector>
#include "engine/graphics/device/modern-programs/Model.h"
#include "engine/graphics/device/vulkan/Models.h"
#include "engine/graphics/device/vulkan/TranslatedPrograms.h"
#include "engine/graphics/device/vulkan/ViewportRect.h"
#include "engine/graphics/device/vulkan/WindowScenes.h"
#include "engine/math/C44Matrix.h"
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

/// The matrix of the only bone, then the way to the clip space.
const char* const VERTEX = R"(
cbuffer Places : register(b0) { float4 rows[32]; };
cbuffer Projection : register(b4) { float4 toClip[4]; };
struct In { float3 place : P0; float4 weights : P1; uint4 bones : P2; float3 normal : P3; float2 coordinates : P4; };
struct Out { float4 position : SV_Position; float2 coordinates : A; };
Out main(In input) {
    float4 place = float4(input.place, 1);
    float4 view = float4(dot(rows[BONE], place), dot(rows[BONE + 1], place), dot(rows[BONE + 2], place), 1);
    Out result;
    result.position = float4(dot(toClip[0], view), dot(toClip[1], view), dot(toClip[2], view), dot(toClip[3], view));
    result.coordinates = input.coordinates;
    return result;
}
)";

const char* const PIXEL = R"(
struct In { float4 position : SV_Position; float2 coordinates : A; };
float4 main(In input) : SV_Target { return float4(input.coordinates, 0, 1); }
)";

/** A square one unit before the eye, as four views show it: the first and the last are of the world, the others are windows. */
class Stage {
    public:
    Stage(Test& test, const Files& files) : m_test(test) {
        test.MakeTargets(SIDE, SIDE);
        this->m_models.Create(test.context, test.frames, test.bindless, test.pipelines, std::make_shared<TranslatedPrograms>([files](const std::string& name, size_t most, std::vector<std::byte>& bytes) {
            const auto found = files.find(name);
            bytes = found != files.end() && found->second.size() <= most ? found->second : Bytes();
            return !bytes.empty();
        }, std::string()));
        this->m_windows.Create(test.context, test.frames);
        this->m_ofWorld.Create(test.context, test.frames);
        this->MakeSquare();
        this->m_material.textureCount = 1;
        this->m_material.pictures.fill(Modern::MODEL_NO_PICTURE);
        this->MakeWhite();
        this->m_material.pictures[0] = this->m_whiteSlot;
        this->m_run.copyCount = 1;
        this->m_item.vertexBuffer = this->m_square.handle;
        this->m_item.indices = this->m_square.handle;
        this->m_item.firstIndex = 4 * sizeof(ModelVertexGpu) / sizeof(uint16_t);
        this->m_item.indexCount = 6;
    }

    ~Stage() {
        this->m_test.frames.Finish();
        this->m_models.Destroy();
        this->m_windows.Destroy();
        this->m_ofWorld.Destroy();
        this->m_test.context.DestroyBuffer(this->m_square);
        this->m_test.bindless.RemoveImage(this->m_whiteSlot);
        this->m_test.context.DestroyImage(this->m_white);
    }

    Stage(const Stage&) = delete;
    Stage& operator=(const Stage&) = delete;

    static bool IsWindow(uint32_t view) { return view == 1 || view == 2; }

    /**
     * Draws some of the views in one submission, in their order.
     *
     * @return whether all of them were drawn
     */
    bool Draw(std::initializer_list<uint32_t> views) {
        const TargetFormats targets = { this->m_test.desc.colorFormat, this->m_test.desc.depthFormat, this->m_test.depth.samples };

        const auto isLate = [&](bool isWindow) { return this->m_models.FindKind(this->m_material, Modern::ModelVertices::OneBone, false, ModelCover::Whole, targets, isWindow) == ModelRenderer::Kind::Later; };

        // 20 seconds at most. The windows have programs of their own.
        for (uint32_t i = 0; i < 20000 && (isLate(false) || isLate(true)); i++) {
            this->m_test.frames.Submit();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }

        const VkCommandBuffer commands = this->m_test.BeginPass();
        this->m_test.bindless.Bind(commands);
        vkCmdSetDepthTestEnable(commands, VK_FALSE);
        vkCmdSetDepthWriteEnable(commands, VK_FALSE);
        vkCmdSetCullMode(commands, VK_CULL_MODE_NONE);
        bool isDrawn = true;

        for (const uint32_t view : views) {
            isDrawn &= this->DrawView(commands, view, targets);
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

    /// Red, green and blue in the middle of a view.
    std::array<int32_t, 3> Middle(uint32_t view) const {
        const uint8_t* const texel = this->m_test.Pixel(view % 2 * VIEW_SIDE + VIEW_SIDE / 2, view / 2 * VIEW_SIDE + VIEW_SIDE / 2);
        return { texel[2], texel[1], texel[0] };
    }

    /// Makes more scenes with lamps of their own than there are lists, in one submission.
    void CheckLists() {
        const Modern::SceneFrame frame;
        VkBufferView empty = VK_NULL_HANDLE;
        std::vector<VkBufferView> cells;

        for (uint32_t i = 0; i <= WindowScenes::LISTS + 1; i++) {
            Modern::Lamp lamp;
            lamp.end = 100.0f + static_cast<float>(i);
            const SceneOfPicture* const scene = this->m_windows.Make(frame, this->m_models.Ways(), i ? std::span<const Modern::Lamp>(&lamp, 1) : std::span<const Modern::Lamp>());
            Expect(scene != nullptr, "a scene is made");
            (i ? cells.emplace_back() : empty) = scene ? scene->lampCells : VK_NULL_HANDLE;
        }

        const bool isLast = cells.back() == empty;
        cells.pop_back();
        std::ranges::sort(cells);
        Expect(isLast && std::ranges::find(cells, empty) == cells.end() && std::ranges::adjacent_find(cells) == cells.end(), "each has a list of its own, and what is one too many has none");
    }

    Models m_models;
    /// In place of the suns: a blue lamp in the first window, one of this green in the second.
    bool m_hasLamps = false;
    float m_green = 1.0f;

    private:
    bool DrawView(VkCommandBuffer commands, uint32_t view, const TargetFormats& targets) {
        // Each its own way to the clip space, and its own sun.
        constexpr std::array<float, VIEWS> SCALES = { 1.6f, 0.8f, 1.2f, 1.6f };
        constexpr std::array<Modern::Vector3, VIEWS> SUNS = { Modern::Vector3{ 1.0f, 1.0f, 1.0f }, Modern::Vector3{ 1.0f, 0.0f, 0.0f }, Modern::Vector3{ 0.0f, 1.0f, 0.0f }, Modern::Vector3{ 1.0f, 1.0f, 1.0f } };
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
        Modern::Lamp lamp;
        lamp.colour = view == 1 ? Modern::Vector3{ 0.0f, 0.0f, 1.0f } : Modern::Vector3{ 0.0f, this->m_green, 0.0f };
        lamp.end = 10.0f;
        const SceneOfPicture* scene = IsWindow(view) ? this->m_windows.Make(frame, this->m_models.Ways(), std::span<const Modern::Lamp>(&lamp, this->m_hasLamps ? 1 : 0)) : this->m_ofWorld.Make(frame, { Modern::LightSource::Cells, true });
        SceneOfPicture ofWorld;

        if (scene && !IsWindow(view)) {
            // Another quality than the one a scene has by itself: a window that brought it would have the programs looked for again.
            ofWorld = *scene;
            ofWorld.quality.reflections = false;
            scene = &ofWorld;
        }

        Modern::Light light;
        light.sunColour = this->m_hasLamps ? Modern::Vector3() : SUNS[view];
        light.sunDirection = { 0.0f, 0.0f, 1.0f };
        light.skyAmbient = light.horizonAmbient = light.groundAmbient = { 0.2f, 0.2f, 0.2f };
        Modern::ModelPlacement place;
        place.bonesToView = true;
        place.light = &light;
        const C44Matrix bone(1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 1.0f);
        const C44Matrix* const bones[] = { &bone };
        const Modern::ModelState state;
        ModelPass pass;
        pass.scene = scene;
        pass.window = IsWindow(view);
        // What a window must not take up.
        pass.softEdges = !pass.window;
        pass.materials = { &this->m_material, 1 };
        pass.states = { &state, 1 };
        pass.places = { &place, 1 };
        pass.runs = { &this->m_run, 1 };
        pass.bones = bones;
        this->m_models.Prepare(pass, targets, { &this->m_item, 1 });

        if (!this->m_models.CanDraw(0)) {
            return false;
        }

        constexpr float WHOLE = static_cast<float>(VIEW_SIDE);
        const float left = static_cast<float>(view % 2) * WHOLE;
        const float top = static_cast<float>(view / 2) * WHOLE;
        const VkViewport viewport = { left + ViewportRect::HALF_PIXEL, top + WHOLE + ViewportRect::HALF_PIXEL, WHOLE, -WHOLE, 0.0f, 1.0f };
        vkCmdSetViewport(commands, 0, 1, &viewport);
        this->m_models.Begin(commands);
        this->m_models.Draw(commands, 0);
        return true;
    }

    void MakeWhite() {
        ImageDesc desc;
        desc.format = VK_FORMAT_R16G16B16A16_SFLOAT;
        desc.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        this->m_white = this->m_test.context.CreateImage(desc);
        const VkCommandBuffer uploads = this->m_test.frames.Uploads();
        const VkImageSubresourceRange all = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
        constexpr VkClearColorValue WHITE = { { 1.0f, 1.0f, 1.0f, 1.0f } };
        Transition(uploads, this->m_white, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
        vkCmdClearColorImage(uploads, this->m_white.handle, this->m_white.layout, &WHITE, 1, &all);
        Transition(uploads, this->m_white, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
        this->m_whiteSlot = this->m_test.bindless.AddImage(this->m_white.view);
    }

    void MakeSquare() {
        constexpr uint16_t INDICES[] = { 0, 1, 2, 2, 1, 3 };
        std::array<ModelVertexGpu, 4> vertices = {};

        for (uint32_t i = 0; i < vertices.size(); i++) {
            vertices[i].position[0] = i & 1 ? 0.5f : -0.5f;
            vertices[i].position[1] = i & 2 ? 0.5f : -0.5f;
            vertices[i].normal[2] = -1.0f;
            vertices[i].coordinates[0][0] = i & 1 ? 1.0f : 0.0f;
            vertices[i].coordinates[0][1] = i & 2 ? 1.0f : 0.0f;
        }

        this->m_square = this->m_test.context.CreateBuffer(sizeof(vertices) + sizeof(INDICES), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT, BufferMemory::Upload, "Square");
        memcpy(this->m_square.mapped, vertices.data(), sizeof(vertices));
        memcpy(this->m_square.mapped + sizeof(vertices), INDICES, sizeof(INDICES));
    }

    Test& m_test;
    WindowScenes m_windows;
    /// What stands for the scene of the buildings.
    WindowScenes m_ofWorld;
    Buffer m_square;
    Image m_white;
    uint32_t m_whiteSlot = 0;
    Modern::ModelMaterial m_material;
    ModelRun m_run;
    ModelItem m_item;
};

void CheckViews(Test& test, const Files& files, const char* of) {
    printf("  with %s\n", of);

    {
        Stage stage(test, files);
        Expect(stage.Draw({ 1, 2 }), "two windows are drawn before there is any world");
    }

    Stage stage(test, files);
    std::array<std::vector<uint8_t>, VIEWS> alone;
    bool isDrawn = true;

    for (uint32_t view = 0; view < VIEWS; view++) {
        isDrawn &= stage.Draw({ view });
        alone[view] = stage.Picture(view);
    }

    Expect(isDrawn, "a view of the world and one of a window are drawn, each in a submission of its own");
    Expect(alone[0] == alone[3] && alone[0] != alone[1] && alone[0] != alone[2] && alone[1] != alone[2], "with the projection of each");
    const uint32_t kinds = stage.m_models.InUse().kinds;

    for (const std::initializer_list<uint32_t>& order : { std::initializer_list<uint32_t>{ 0, 1, 2, 3 }, std::initializer_list<uint32_t>{ 1, 0, 3, 2 }, std::initializer_list<uint32_t>{ 2, 1, 3, 0 } }) {
        bool isSame = stage.Draw(order);

        for (uint32_t view = 0; view < VIEWS; view++) {
            isSame &= stage.Picture(view) == alone[view];
        }

        Expect(isSame, "all four in one submission are the same to the byte, whatever their order");
    }

    Expect(kinds && stage.m_models.InUse().kinds == kinds, "and no window has the programs of the world looked for again");
}

} // namespace

void CheckWindowModels(Test& test, const char* folder) {
    Modern::ModelMaterial material;
    material.textureCount = 1;
    Modern::ProgramPair names;
    Modern::ChooseModelPrograms(Modern::MakeModelKind(material, Modern::ModelVertices::OneBone, {}, { Modern::LightSource::Cells, true }), names);
    std::string vertexText = VERTEX;

    for (size_t at = vertexText.find("BONE"); at != std::string::npos; at = vertexText.find("BONE")) {
        vertexText.replace(at, 4, std::to_string(Modern::ModelBonesAt(0, 1) / (4 * sizeof(float))));
    }

    const ModernProgramsTest::Compiler compiler(DXC_EXECUTABLE);
    Bytes vertex;
    Bytes pixel;
    std::string message;
    const bool isMade = compiler.Compile(vertexText.c_str(), "vs_6_0", vertex, message) && compiler.Compile(PIXEL, "ps_6_0", pixel, message);
    Expect(isMade, "the small programs of the models of windows are compiled");

    if (!isMade) {
        printf("  %s\n", message.c_str());
        return;
    }

    // The entries of the windows, which have another light, come after those of the world.
    const std::vector<uint32_t> entries(std::max(names.vertex.entry, names.pixel.entry) + 2560, 0);
    Files files;
    files[TranslatedPrograms::FileName(names.vertex.container, names.vertex.stage)] = ModernProgramsTest::MakeContainer({ vertex }, entries);
    files[TranslatedPrograms::FileName(names.pixel.container, names.pixel.stage)] = ModernProgramsTest::MakeContainer({ pixel }, entries);
    CheckViews(test, files, "small programs");

    if (!folder) {
        return;
    }

    for (auto& [name, bytes] : files) {
        bytes = ModernProgramsTest::ReadFile(std::filesystem::path(folder) / name);
    }

    CheckViews(test, files, "the programs of the player's files");
    Stage stage(test, files);
    const bool isDrawn = stage.Draw({ 0, 1, 2 });
    const std::array<int32_t, 3> red = stage.Middle(1);
    const std::array<int32_t, 3> green = stage.Middle(2);
    printf("  the middle under a red sun: %d %d %d, under a green one: %d %d %d\n", red[0], red[1], red[2], green[0], green[1], green[2]);
    Expect(isDrawn && red[0] > red[1] + 50 && red[1] == red[2] && green[1] > green[0] + 50 && green[0] == green[2], "each window has its own sun, and neither a shadow nor a lamp");

    stage.m_hasLamps = true;
    bool isLit = true;
    int32_t before = 255;

    // More submissions than there are lists. A lamp so near is 1.37 times its colour, and with the ambient light it stays under white, where the light of windows is cut.
    for (uint32_t i = 0; i < 2 * WindowScenes::LISTS; i++) {
        stage.m_green = 0.5f - 0.01f * static_cast<float>(i);
        isLit &= stage.Draw({ 0, 1, 2 });
        const std::array<int32_t, 3> world = stage.Middle(0);
        const std::array<int32_t, 3> first = stage.Middle(1);
        const std::array<int32_t, 3> second = stage.Middle(2);
        isLit &= world[0] == world[1] && world[1] == world[2] && first[2] > first[1] + 50 && first[0] == first[1] && second[1] > second[0] + 20 && second[0] == second[2] && second[1] < before;
        before = second[1];

        if (!i || !isLit) {
            printf("  the middle without a lamp: %d %d %d, under a blue one: %d %d %d, under a green one: %d %d %d\n", world[0], world[1], world[2], first[0], first[1], first[2], second[0], second[1], second[2]);
        }

        if (!isLit) {
            break;
        }
    }

    Expect(isLit, "each window has its own lamps, those that change too, and the world has none of them");
    stage.CheckLists();
}
