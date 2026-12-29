// The checks of what a spell puts on models that need no graphics device: the draws of a batch, their programs, the rows each fill writes,
// and with a player's files what the programs read.

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <iterator>
#include <map>
#include <set>
#include <string>
#include <vector>
#include "engine/graphics/device/modern-programs/Container.h"
#include "engine/graphics/device/modern-programs/ModelEffect.h"
#include "engine/graphics/device/modern-programs/Translate.h"
#include "tools/modern-programs-test/Blocks.h"
#include "tools/modern-programs-test/Test.h"

namespace ModernProgramsTest {

using namespace ModernPrograms;

namespace {

uint32_t g_failures = 0;

void Expect(bool right, const char* what) {
    if (!right) {
        g_failures++;
        printf("wrong: effects on models: %s\n", what);
    }
}

constexpr ModelEffectPart PARTS[] = { ModelEffectPart::Glow, ModelEffectPart::Look, ModelEffectPart::Layer, ModelEffectPart::Band, ModelEffectPart::CutBatch, ModelEffectPart::CutDepth };
constexpr ModelPixelBlocks PIXEL_BLOCKS = { 0x10, 0x20, 0x30, 0x40, 0x50, 0x60, 0x70, 0x80, 0x90, 0x1000 };

/// The shaders of the files: one texture, two multiplied with the second on the second set, two multiplied twice, one on the second set, a
/// mirror added, three textures, an edge that fades, vertices with a colour.
constexpr uint16_t ONE = 0x0010;
constexpr uint16_t TWO = 0x4011;
constexpr uint16_t TWICE = 0x0014;
constexpr uint16_t ON_SECOND_SET = 0x4010;
constexpr uint16_t MIRROR = 0x8001;
constexpr uint16_t THREE = 0x8003;
constexpr uint16_t FADING = 0x8013;
constexpr uint16_t COLOURED = 0x801F;

ModelMaterial SomeMaterial(uint16_t shader, ModelBlend blend) {
    ModelMaterial material;
    material.shader = shader;
    material.textureCount = 3;
    material.blend = blend;
    material.writesDepth = blend < ModelBlend::Blended;
    material.pictures = { 31, 32, 33, 34 };

    if (shader == ONE || shader == ON_SECOND_SET) {
        material.textureCount = 1;
    }

    return material;
}

ModelKind SomeKind(uint16_t shader, ModelBlend blend, ModelVertices vertices = ModelVertices::FourBones) {
    return MakeModelKind(SomeMaterial(shader, blend), vertices, {}, {});
}

ModelEffects SomeEffects(bool laidOver) {
    ModelEffects effects;
    effects.glow = ModelEdgeGlow{ { 0.1f, 0.2f, 0.3f }, 1.5f, 0.8f, false };
    effects.look = ModelShadowLook{ { 0.4f, 0.5f, 0.6f }, 0.7f, { 0.3f, 0.2f, 0.1f }, 0.9f };
    ModelCover cover;
    cover.isLaidOver = laidOver;
    cover.share = 0.25f;
    cover.ramp = 4.0f;
    cover.lay = 7;
    cover.pictures = { ModelCoverPicture{ { 1.0f, 2.0f }, { 3.0f, 4.0f } }, ModelCoverPicture{ { 5.0f, 6.0f }, { 7.0f, 8.0f } }, ModelCoverPicture{ { 9.0f, 10.0f }, { 11.0f, 12.0f } } };
    cover.factors = { 1.0f, 2.0f, 3.0f, 4.0f };
    cover.channels = { 2, 1, 0, 9 };
    cover.edgePower = 0.6f;
    cover.hasEdge = laidOver;
    cover.edgeColour = { 0.9f, 0.5f, 0.2f };
    cover.edgeAlpha = 0.75f;
    cover.edgeStrength = 1.6f;
    effects.cover = cover;
    return effects;
}

void CheckPlans() {
    const auto plan = [](uint16_t shader, ModelBlend blend, bool laidOver, ModelVertices vertices = ModelVertices::FourBones) {
        return PlanModelEffects(SomeKind(shader, blend, vertices), SomeEffects(laidOver));
    };
    const auto isEmpty = [](const ModelEffectPlan& one) { return !one.depth && !one.batch && one.addedCount == 0 && !one.addedNeedsEqualDepth; };

    Expect(isEmpty(PlanModelEffects(SomeKind(ONE, ModelBlend::Opaque), {})), "without an effect the batch is drawn as it was");

    ModelEffectPlan one = plan(ONE, ModelBlend::Opaque, true);
    Expect(!one.depth && one.batch == ModelEffectPart::Look && one.addedCount == 2 && one.added[0] == ModelEffectPart::Layer && one.added[1] == ModelEffectPart::Glow && !one.addedNeedsEqualDepth && !one.BatchNeedsEqualDepth(), "a look, a layer and a glow on an opaque batch");
    one = plan(ONE, ModelBlend::CutOut, true);
    Expect(one.addedNeedsEqualDepth && !one.depth && !one.BatchNeedsEqualDepth(), "a layer on a cut out batch leaves its holes, and the batch writes its own depth");

    ModelEffects glow;
    glow.glow = SomeEffects(true).glow;
    one = PlanModelEffects(SomeKind(ONE, ModelBlend::CutOut), glow);
    Expect(one.addedCount == 1 && one.addedNeedsEqualDepth && !one.BatchNeedsEqualDepth(), "so does a glow");
    Expect(!PlanModelEffects(SomeKind(ONE, ModelBlend::Opaque), glow).addedNeedsEqualDepth, "a glow on an opaque batch compares as ever");
    ModelMaterial withoutDepth = SomeMaterial(ONE, ModelBlend::CutOut);
    withoutDepth.writesDepth = false;
    one = PlanModelEffects(MakeModelKind(withoutDepth, ModelVertices::FourBones, {}, {}), glow);
    Expect(one.addedCount == 1 && !one.addedNeedsEqualDepth, "a glow on a batch that writes no depth waits for none");

    one = plan(ONE, ModelBlend::Opaque, false);
    Expect(one.depth == ModelEffectPart::CutDepth && one.batch == ModelEffectPart::Look && one.addedCount == 2 && one.added[0] == ModelEffectPart::Band && one.addedNeedsEqualDepth && one.BatchNeedsEqualDepth(), "a cut is in the depth, and burns");

    one = plan(TWO, ModelBlend::Blended, false);
    Expect(!one.depth && one.batch == ModelEffectPart::CutBatch && one.addedCount == 1 && one.added[0] == ModelEffectPart::Glow && !one.addedNeedsEqualDepth, "a cut stands in place of a blended batch");
    Expect(plan(TWO, ModelBlend::Added, true).addedCount == 1, "no layer on what writes no depth");

    for (const ModelBlend blend : { ModelBlend::Multiplied, ModelBlend::MultipliedTwice, static_cast<ModelBlend>(8) }) {
        Expect(isEmpty(plan(ONE, blend, true)) && isEmpty(plan(ONE, blend, false)), "nothing on what multiplies the picture, nor on a refused blend");
    }

    Expect(isEmpty(plan(FADING, ModelBlend::Blended, false)) && isEmpty(plan(COLOURED, ModelBlend::Blended, false)) && isEmpty(plan(0x80FF, ModelBlend::Opaque, false)), "nothing on an edge that fades, without normals, or on a refused shader");

    one = plan(ONE, ModelBlend::Opaque, true, ModelVertices::InView);
    Expect(!one.batch && one.addedCount == 1 && one.added[0] == ModelEffectPart::Glow, "vertices in view space take the glow alone");

    Expect(ModelEffectBlending(ModelEffectPart::Glow, ModelBlend::Opaque) == ModelBlend::Added && ModelEffectBlending(ModelEffectPart::Band, ModelBlend::Opaque) == ModelBlend::Added
            && ModelEffectBlending(ModelEffectPart::Layer, ModelBlend::Opaque) == ModelBlend::AddedOver && ModelEffectBlending(ModelEffectPart::CutBatch, ModelBlend::Blended) == ModelBlend::Blended,
        "how each part is blended");
}

void CheckPrograms() {
    const auto is = [](const ModelKind& kind, ModelEffectPart part, const char* vertex, uint32_t vertexEntry, const char* pixel, uint32_t pixelEntry) {
        ProgramPair programs;
        const bool chosen = ChooseModelEffectPrograms(kind, part, programs);
        const bool right = chosen && programs.vertex.container == vertex && programs.vertex.entry == vertexEntry && programs.vertex.stage == Stage::Vertex
            && programs.pixel.container == pixel && programs.pixel.entry == pixelEntry && programs.pixel.stage == Stage::Pixel;

        if (!right) {
            printf("       %s %u, %s %u in place of %s %u, %s %u\n", std::string(programs.vertex.container).c_str(), programs.vertex.entry, std::string(programs.pixel.container).c_str(), programs.pixel.entry, vertex, vertexEntry, pixel, pixelEntry);
        }

        return right;
    };

    using enum ModelEffectPart;
    ModelKind kind = SomeKind(TWO, ModelBlend::CutOut);
    Expect(is(kind, Glow, "diffuse_t1_env_t1", 17, "edgeglow", 128), "the glow has a vertex program that gives three coordinates");
    Expect(is(kind, Look, "shadowmonk", 65, "shadowmonk", 160), "a look with two textures, one a set");
    Expect(is(kind, CutDepth, "procedural", 33, "procedural", 1634), "the depth of a cut of what is cut out");
    Expect(is(kind, Band, "procedural", 9, "procedural", 1920), "the band of what is cut out");
    Expect(is(kind, Layer, "procedural", 9, "procedural", 1968), "a layer on what is cut out");

    kind = SomeKind(ONE, ModelBlend::Opaque, ModelVertices::OneBone);
    kind.unfogged = true;
    Expect(is(kind, Glow, "diffuse_t1_env_t1", 9, "edgeglow", 136) && is(kind, Look, "shadowmonk", 9, "shadowmonk", 136), "without fogs");
    Expect(is(kind, CutDepth, "procedural", 5, "procedural", 1154) && is(kind, Band, "procedural", 5, "procedural", 1158) && is(kind, Layer, "procedural", 5, "procedural", 1206), "an opaque batch is not read");

    kind = SomeKind(TWICE, ModelBlend::Blended, ModelVertices::Still);
    kind.softEdge = true;
    Expect(is(kind, Look, "shadowmonk", 1, "shadowmonk", 196) && is(kind, CutBatch, "procedural", 1, "procedural", 1728), "two textures multiplied twice, with a soft edge");
    kind.quality.softEdges = false;
    kind.quality.layers = false;
    Expect(is(kind, Look, "shadowmonk", 1, "shadowmonk", 192), "a second texture that makes the alpha stays");
    Expect(is(SomeKind(MIRROR, ModelBlend::Opaque), Look, "shadowmonk", 17, "shadowmonk", 128) && is(SomeKind(THREE, ModelBlend::Opaque), Look, "shadowmonk", 17, "shadowmonk", 128), "the first layer stands for what is not multiplied");

    ProgramPair programs;
    Expect(!ChooseModelEffectPrograms(kind, Layer, programs) && !ChooseModelEffectPrograms(kind, CutDepth, programs) && programs.pixel.container.empty(), "a part the batch has not is refused");
    Expect(!ChooseModelEffectPrograms(SomeKind(ONE, ModelBlend::Opaque), CutBatch, programs), "an opaque batch is cut by the depth");

    std::array<ModelVertexData, MODEL_MAX_VERTEX_INPUTS> inputs;
    uint32_t count = ListModelEffectInputs(SomeKind(ON_SECOND_SET, ModelBlend::Opaque), Look, inputs);
    Expect(count == 6 && inputs[1] == ModelVertexData::Weights && inputs[3] == ModelVertexData::Normal && inputs[4] == ModelVertexData::Coordinates2 && inputs[5] == ModelVertexData::Coordinates2, "a texture on the second set is laid by the first one of the program");
    count = ListModelEffectInputs(SomeKind(ONE, ModelBlend::Opaque, ModelVertices::Still), Layer, inputs);
    Expect(count == 4 && inputs[2] == ModelVertexData::Coordinates1 && inputs[3] == ModelVertexData::Coordinates2, "a cover names both sets");
    Expect(ListModelEffectInputs(kind, CutDepth, inputs) == 0, "no inputs for a part the batch has not");
    count = ListModelEffectInputs(SomeKind(ONE, ModelBlend::Opaque, ModelVertices::InView), Glow, inputs);
    Expect(count == 3 && inputs[1] == ModelVertexData::Normal && inputs[2] == ModelVertexData::Coordinates1, "a glow names one set, and no bones of what is in view already");
    Expect(HasOwnPlaces(SomeKind(ON_SECOND_SET, ModelBlend::Opaque), Glow) && !HasOwnPlaces(SomeKind(ONE, ModelBlend::Opaque), Glow) && HasOwnPlaces(SomeKind(ONE, ModelBlend::Opaque), CutDepth), "the places of its own of a part");
}

/// What a fill of the surface of a part changes of the block of the batch.
void CheckSurface() {
    const SceneFrame frame = SomeFrame();
    const ModelPlacement copies[2];
    ModelState state;
    state.alpha = 0.5f;
    const size_t size = ModelSurfaceBytes(std::size(copies));

    for (const ModelBlend blend : { ModelBlend::Opaque, ModelBlend::Blended }) {
        const ModelMaterial material = SomeMaterial(TWO, blend);
        const float number = static_cast<float>(blend);
        Bytes batch(size);
        FillModelSurface(frame, material, state, {}, copies, batch);

        for (const ModelEffectPart part : PARTS) {
            const ModelEffects effects = SomeEffects(part == ModelEffectPart::Layer);
            ModelEffectDraw draw;
            draw.part = part;
            draw.isTwoSided = true;
            Bytes bytes(size);
            Expect(FillModelEffectSurface(frame, material, state, {}, copies, effects, draw, bytes), "a surface is filled");
            Expect(!FillModelEffectSurface(frame, material, state, {}, copies, effects, draw, std::span(bytes).first(size - 1)), "a surface refuses memory that is too small");
            Expect(!FillModelEffectSurface(frame, material, state, {}, copies, {}, draw, bytes), "a surface without its effect is refused");

            std::set<size_t> may = { 7, 8 };

            if (part == ModelEffectPart::Glow) {
                Expect(RowIs(bytes, 7, 0.1f, 0.2f, 0.3f, 1.5f) && RowIs(bytes, 8, 0.0f, 0.8f, number, 1.0f), "the rows of a glow");
                may.insert({ 2, 26 });
                Expect(WordAt(bytes, 26 * ROW) == 4 && RowIs(bytes, 2, 1.0f, 0.0f, 0.0f, 0.0f), "a glow is added");
            } else if (part == ModelEffectPart::Look) {
                Expect(RowIs(bytes, 7, 0.4f, 0.5f, 0.6f, 0.7f) && RowIs(bytes, 8, 0.3f, 0.2f, 0.1f, 0.9f), "the rows of a look");
            } else {
                Expect(RowIs(bytes, 7, 0.25f, 4.0f, 1.0f, 2.0f) && RowIs(bytes, 8, 0.0f, 0.0f, 3.0f, 4.0f) && RowIs(bytes, 9, 5.0f, 6.0f, 7.0f, 8.0f) && RowIs(bytes, 10, 9.0f, 10.0f, 11.0f, 12.0f), "the rows of a cover");
                may.insert({ 9, 10 });
            }

            if (part == ModelEffectPart::Layer) {
                may.insert({ 2, 18, 26 });
                Expect(WordAt(bytes, 26 * ROW) == 1 && RowIs(bytes, 2, 4.0f, 0.0f, 0.0f, 0.0f) && RowIs(bytes, 18, 0.5f, 1.0f, 0.0f, 0.0f), "a layer covers by its alpha, and the opacity fades its colour");
            } else if (part == ModelEffectPart::Band) {
                may.insert({ 2, 26 });
                Expect(WordAt(bytes, 26 * ROW) == 4, "a band is added");
            }

            const std::set<size_t> differ = RowsThatDiffer(batch, bytes);
            Expect(std::includes(may.begin(), may.end(), differ.begin(), differ.end()), "nothing else of the surface moves, nor the lights of the copies");
        }
    }
}

void CheckPlaces() {
    const SceneFrame frame = SomeFrame();
    const ModelPlacement copies[2];
    ModelState state;
    state.inRoom = true;
    state.transforms[1].move = { 0.25f, 0.5f };
    state.transforms[1].rowU = { 2.0f, 3.0f };
    Bytes batch(ModelPlacesApartBytes(std::size(copies)));
    FillModelPlacesApart(frame, state, copies, batch);

    ModelBone toAttachment;

    for (size_t i = 0; i < toAttachment.rows.size(); i++) {
        toAttachment.rows[i] = 100.0f + static_cast<float>(i);
    }

    const ModelEffects effects = SomeEffects(true);
    ModelEffectDraw draw;
    draw.toAttachment = &toAttachment;
    const auto filled = [&](uint16_t shader) {
        Bytes bytes = batch;
        Expect(FillModelEffectPlaces(SomeKind(shader, ModelBlend::Opaque), state, effects, draw, bytes), "the places are filled");
        return bytes;
    };

    draw.part = ModelEffectPart::Glow;
    Expect(filled(TWO) == batch, "a glow takes the places of its batch");
    Expect(filled(ON_SECOND_SET) != batch, "but where the texture is on the second set");
    draw.part = ModelEffectPart::Look;
    Expect(filled(TWO) == batch, "a look too");
    Bytes bytes = filled(ON_SECOND_SET);
    Expect(RowsThatDiffer(batch, bytes) == std::set<size_t>{ 3, 4 } && RowIs(bytes, 3, 2.0f, 3.0f, 0.0f, 0.25f) && RowIs(bytes, 4, 0.0f, 1.0f, 0.0f, 0.5f), "a texture on the second set moves by the second transform");
    draw.part = ModelEffectPart::Layer;
    bytes = filled(ONE);
    Expect(RowsThatDiffer(batch, bytes) == std::set<size_t>{ 1, 9, 10, 11 } && RowIs(bytes, 1, 1.0f, 0.0f, 7.0f, 1.0f) && RowIs(bytes, 9, 100.0f, 101.0f, 102.0f, 103.0f) && RowIs(bytes, 11, 108.0f, 109.0f, 110.0f, 111.0f), "a cover is laid from its attachment");
    draw.toAttachment = nullptr;
    bytes = filled(ONE);
    Expect(RowsThatDiffer(batch, bytes) == std::set<size_t>{ 1 } && RowIs(bytes, 1, 1.0f, 0.0f, 7.0f, 0.0f), "a cover is laid from the places of the file");
    Expect(!FillModelEffectPlaces(SomeKind(ONE, ModelBlend::Opaque), state, {}, draw, bytes) && !FillModelEffectPlaces(SomeKind(ONE, ModelBlend::Opaque), state, effects, draw, std::span(bytes).first(ROW)), "no cover, or no room, is refused");
}

void CheckCoverAndRecord() {
    ModelEffectDraw draw;
    draw.part = ModelEffectPart::Layer;
    draw.isTwoSided = true;
    draw.pictures = { 501, MODEL_NO_PICTURE, 503 };
    Bytes bytes(MODEL_COVER_BYTES);
    ModelCover cover = *SomeEffects(true).cover;
    Expect(FillModelCover(cover, draw, bytes) && RowIs(bytes, 0, 0.0f, 0.6f, 7.0f, 1.0f) && RowIs(bytes, 1, 1.0f, 2.0f, 3.0f, 4.0f) && RowIs(bytes, 2, 2.0f, 1.0f, 0.0f, 3.0f) && RowIs(bytes, 3, 0.9f, 0.5f, 0.2f, 0.75f) && RowIs(bytes, 4, 1.0f, 1.0f, 1.6f, 0.0f), "the block of a cover; a channel past the last is the last");
    cover.lay = 200;
    cover.edgePower = 0.0f;
    Expect(FillModelCover(cover, draw, bytes) && FloatAt(bytes, 0, 1) > 0.0f && FloatAt(bytes, 0, 2) == 8.0f, "a lay past the last is the last, and no power of 0 with an edge");
    Expect(!FillModelCover(cover, draw, std::span(bytes).first(MODEL_COVER_BYTES - 1)), "a cover refuses memory that is too small");

    const SceneFrame frame = SomeFrame();
    const ModelMaterial material = SomeMaterial(TWO, ModelBlend::CutOut);
    Bytes batch(RECORD_BYTES);
    Bytes record(RECORD_BYTES);
    FillModelPixelRecord(frame, material, {}, PIXEL_BLOCKS, batch);
    Expect(FillModelEffectPixelRecord(frame, material, {}, PIXEL_BLOCKS, draw, record), "a record is filled");
    Expect(ImageAt(record, 0) == 31 && ImageAt(record, 1) == 32 && ImageAt(record, 3) == 501 && ImageAt(record, 4) == frame.white && ImageAt(record, 17) == 503, "the pictures of the batch, then of the cover");
    Expect(SamplerAt(record, 3) == SamplerAt(record, 4) && SamplerAt(record, 4) == SamplerAt(record, 15), "the pictures of a cover repeat");
    Expect(AddressAt(record, 2 * sizeof(uint64_t)) == PIXEL_BLOCKS.glow, "the block of the cover has the place of the glow");
    draw.part = ModelEffectPart::Glow;
    FillModelEffectPixelRecord(frame, material, {}, PIXEL_BLOCKS, draw, record);
    Expect(record == batch, "a glow has the record of its batch");
}

} // namespace

uint32_t RunModelEffectChecks() {
    g_failures = 0;
    CheckPlans();
    CheckPrograms();
    CheckSurface();
    CheckPlaces();
    CheckCoverAndRecord();
    return g_failures;
}

uint32_t RunModelEffectFolderChecks(const std::filesystem::path& folder, const Validator& validator) {
    namespace fs = std::filesystem;

    g_failures = 0;

    // By the file and the stage.
    std::map<std::pair<std::string, Stage>, std::map<uint32_t, std::set<uint32_t>>> wanted;
    using Program = std::pair<std::string, uint32_t>;
    // Of the vertex programs what they give, of the pixel programs what they name.
    std::map<Program, std::set<uint32_t>> given;
    std::map<Program, std::set<uint32_t>> named;
    std::set<std::pair<Program, Program>> pairs;

    for (const uint16_t shader : { ONE, TWO, TWICE, ON_SECOND_SET, MIRROR }) {
        for (const ModelBlend blend : { ModelBlend::Opaque, ModelBlend::CutOut, ModelBlend::Blended, ModelBlend::Added }) {
            for (const ModelVertices vertices : { ModelVertices::Still, ModelVertices::OneBone, ModelVertices::FourBones }) {
                for (uint32_t bits = 0; bits < 4; bits++) {
                    for (const ModelEffectPart part : PARTS) {
                        ModelKind kind = SomeKind(shader, blend, vertices);
                        kind.unfogged = bits & 1;
                        kind.softEdge = bits & 2;
                        ProgramPair programs;

                        if (!ChooseModelEffectPrograms(kind, part, programs)) {
                            continue;
                        }

                        std::set<uint32_t> places;

                        if (part == ModelEffectPart::Glow || part == ModelEffectPart::Look) {
                            places = { 0, 100 };
                        } else if (programs.pixel.entry / 384 == 4) {
                            // The textures of the batch, cut: the mask alone is read of the cover.
                            places = { 0, 100, 103 };
                        } else if (part == ModelEffectPart::CutDepth) {
                            places = { 0, 2, 103 };
                        } else {
                            places = { 0, 2, 103, 104, 117 };
                        }

                        std::array<ModelVertexData, MODEL_MAX_VERTEX_INPUTS> inputs;
                        std::set<uint32_t> locations = { 0 };

                        for (uint32_t i = 0; i < ListModelEffectInputs(kind, part, inputs); i++) {
                            locations.insert(300 + i);
                        }

                        wanted[{ std::string(programs.pixel.container), Stage::Pixel }][programs.pixel.entry] = places;

                        wanted[{ std::string(programs.vertex.container), Stage::Vertex }][programs.vertex.entry] = locations;
                        pairs.insert({ { std::string(programs.vertex.container), programs.vertex.entry }, { std::string(programs.pixel.container), programs.pixel.entry } });
                    }
                }
            }
        }
    }

    uint32_t checked = 0;
    size_t programCount = 0;
    std::error_code error;

    for (const auto& [file, entries] : wanted) {
        programCount += entries.size();
    }

    for (const fs::directory_entry& entry : fs::recursive_directory_iterator(folder, error)) {
        if (!entry.is_regular_file() || entry.path().extension() != ".bls") {
            continue;
        }

        std::string name = entry.path().stem().string();
        std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

        if (!wanted.contains({ name, Stage::Pixel }) && !wanted.contains({ name, Stage::Vertex })) {
            continue;
        }

        const Bytes bytes = ReadFile(entry.path());
        Container container;

        if (!container.Open(bytes, nullptr) || !wanted.contains({ name, container.ProgramStage() })) {
            continue;
        }

        const Stage stage = container.ProgramStage();

        for (const auto& [number, must] : wanted[{ name, stage }]) {
            Bytes program;
            Translation translation;
            std::string message;
            TranslateOptions options;
            options.bonesApart = stage == Stage::Vertex;
            const bool read = container.Present(number) && container.Program(number, program, nullptr);
            const bool translated = read && Translate(program, options, translation, &message) && translation.stage == stage && translation.readsRecords;
            Expect(translated, "a program of an effect is there, translates for its stage, and reads its record");

            if (!translated) {
                printf("       %s %s %u: %s\n", name.c_str(), StageName(stage), number, message.c_str());
                continue;
            }

            Expect(!validator.Available() || validator.Validate(translation.spirv, message), "a program of an effect is valid once translated");
            (stage == Stage::Vertex ? given : named)[{ name, number }] = NumbersBetweenStages(translation.spirv, stage == Stage::Vertex);
            const Reads reads = ReadsOf(translation.spirv, stage);
            bool right = std::includes(reads.places.begin(), reads.places.end(), must.begin(), must.end());

            if (stage == Stage::Vertex) {
                // The place, the normal and one or two sets; with bones two more, which are read from the bones of the frame.
                const auto locations = std::count_if(reads.places.begin(), reads.places.end(), [](uint32_t place) { return place >= 300; });
                right = right && static_cast<size_t>(locations) + 1 == must.size() && translation.readsBonesApart == (number % 24 >= (name == "procedural" ? 4 : 8));
            }

            Expect(right, "a program of an effect reads what its draw gives");

            if (!right) {
                printf("       %s %s %u, bones apart %d, reads:", name.c_str(), StageName(stage), number, translation.readsBonesApart);

                for (const uint32_t place : reads.places) {
                    printf(" %u", place);
                }

                printf("\n");
            }

            checked++;
        }
    }

    for (const auto& [vertex, pixel] : pairs) {
        Expect(!named[pixel].empty() && std::ranges::includes(given[vertex], named[pixel]), "the vertex program gives all that the pixel program names");
    }

    Expect(checked == programCount, "every program of the effects is checked once");
    printf("programs of the effects on models: %u checked\n", checked);
    return g_failures;
}

} // namespace ModernProgramsTest
