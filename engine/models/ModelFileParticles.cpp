#include "engine/models/ModelFileParticles.h"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <deque>
#include <optional>
#include <vector>
#include "engine/base/Jobs.h"
#include "engine/graphics/device/BendingRenderer.h"
#include "engine/graphics/device/CGxDevice.h"
#include "engine/graphics/device/FileParticleRenderer.h"
#include "engine/graphics/device/WorldRenderer.h"
#include "engine/graphics/device/world-programs/Records.h"
#include "engine/graphics/device/gpu-resources/CGxTex.h"
#include "engine/graphics/particles/ParticleSystem2.h"
#include "engine/graphics/textures/Texture.h"
#include "engine/math/C2Vector.h"
#include "engine/math/C3Vector.h"
#include "engine/math/C44Matrix.h"
#include "engine/math/CImVector.h"
#include "engine/models/M2Model.h"
#include "engine/models/M2Cache.h"
#include "engine/models/M2Light.h"
#include "engine/models/M2Scene.h"
#include "engine/models/M2Shared.h"
#include "engine/models/ModelDraws.h"
#include "engine/models/ModelFilePrograms.h"
#include "engine/models/ParticleEdges.h"
#include "engine/models/data/ModelData.h"

namespace {

namespace Modern = ModernPrograms;

/// Flags of an emitter that only a newer file has: the colours of its three textures are doubled twice, and their alpha.
constexpr uint32_t F_COLOURS_TWICE = 0x40000000;
constexpr uint32_t F_ALPHA_TWICE = 0x20000000;
/// The last blend the programs are known to draw.
constexpr uint8_t LAST_BLEND = 7;
/// One unit of the strength of a packed gravity.
constexpr float GRAVITY_UNIT = 0.04238648f;

/** The corners the game writes for an emitter without light, and for one with. */
struct PlainCorner {
    C3Vector position;
    CImVector colour;
    C2Vector coordinates;
};

struct LitCorner {
    C3Vector position;
    C3Vector normal;
    CImVector colour;
    C2Vector coordinates;
};

static_assert(sizeof(PlainCorner) == 24 && sizeof(LitCorner) == 36);

/** An element of the pass that is drawn here. */
struct Drawn {
    /// In the order of the pass.
    uint32_t place = 0;
    CM2Shared* shared = nullptr;
};

/** How much of the lists of the pass its emitters take, or where one of them starts in each. */
struct Room {
    size_t vertices = 0;
    /// Bytes.
    size_t corners = 0;
    size_t sources = 0;
    size_t records = 0;
};

/** An emitter whose vertices are written, and where. */
struct Emission {
    CParticleEmitter2* emitter = nullptr;
    const C44Matrix* frameOfReference = nullptr;
    /// How much of the model shows, 0 to 1. The game counts it in the alpha of the corners already.
    float shown = 1.0f;
    Room first;
    /// How many vertices were written.
    uint32_t vertexCount = 0;
};

/// Emitters of one block of the loop that writes them. Most have few particles: one alone would be too little work for a block.
constexpr uint32_t EMITTER_BLOCK = 2;
/// Vertices of the two triangles of a quad.
constexpr uint32_t QUAD_VERTICES = 6;

uint32_t (*s_bending)() = nullptr;
ParticleEdges::Settings (*s_edges)() = nullptr;
bool s_enabled = true;
uint32_t s_pass = 0;
uint32_t s_cursor = 0;
uint32_t s_drawnUpTo = UINT32_MAX;
/// The vertices of the draws of the pass, from the first on, and what they are made in. They only grow until FreeMemory.
std::vector<FileParticleVertex> s_vertices;
std::vector<std::byte> s_corners;
std::vector<CParticleEmitter2::ParticleSource> s_sources;
std::vector<CSortableParticleRecord> s_records;
std::vector<FileParticleDraw> s_draws;
std::vector<Drawn> s_drawn;
/// Of each draw, until its vertices are written.
std::vector<Emission> s_emissions;
Room s_room;
/// The lights of the rooms of the pass, or of its window, one for each lighting met. A deque: the draws keep their addresses.
std::deque<Modern::Light> s_roomLights;
std::vector<const CM2Lighting*> s_roomLightings;
ModelFileParticles::Counts s_counts;
/// The emitters of a frame that bend what is behind them, until DrawBends.
std::vector<Modern::BendVertex> s_bendVertices;
std::vector<BendingEmitter> s_bendEmitters;
/// The view they were written for, without its lists of fogs.
Modern::SceneFrame s_bendView;
float s_bendEdgeForm = 0.0f;
int32_t s_bendFrame = -1;
/// What the log has its line of, one bit a kind (StartFrame).
uint32_t s_said = 0;
int32_t s_frameOfCounts = -1;

Modern::BendSettings BendSettingsNow() {
    return s_bending ? Modern::BendSettings{ s_bending() } : Modern::BendSettings();
}

/// The scale of the second or of the third texture: a signed byte, 32 for 1. That the byte has a sign is a guess.
float LayerScale(uint8_t byte) {
    return static_cast<float>(static_cast<int8_t>(byte)) / 32.0f;
}

/// How fast a layer scrolls, in turns a second: 15 bits, 512 for 1, under a bit that is read as a sign, which is a guess.
float ScrollOf(uint16_t word) {
    const float size = static_cast<float>(word & 0x7FFF) / 512.0f;
    return (word & 0x8000) ? -size : size;
}

/// A number from 0 to 1 that a particle keeps all its life, another for each `salt`.
float SeedShare(uint16_t seed, uint32_t salt) {
    uint32_t bits = (static_cast<uint32_t>(seed) + 1) * 0x9E3779B9u + salt * 0x85EBCA6Bu;
    bits ^= bits >> 16;
    bits *= 0x7FEB352Du;
    bits ^= bits >> 15;
    bits *= 0x846CA68Bu;
    bits ^= bits >> 16;
    return static_cast<float>(bits >> 8) * (1.0f / 16777216.0f);
}

/**
 * Where a layer of a particle starts in its texture, along one axis: at a place of its own, then moved by the scroll of the
 * emitter, the middle and a share of the range that the particle keeps. How the newer clients lay the layers is not known.
 */
float LayerOffset(const ModelEmitter& emitter, const CParticleEmitter2::ParticleSource& source, uint32_t layer, uint32_t axis) {
    const uint32_t salt = layer * 2 + axis;
    const float speed = ScrollOf(emitter.scrollMiddle[layer][axis]) + (SeedShare(source.seed, salt + 4) * 2.0f - 1.0f) * ScrollOf(emitter.scrollRange[layer][axis]);
    const float offset = SeedShare(source.seed, salt) + speed * source.age;
    return offset - std::floor(offset);
}

/// A value over the life of a particle, with straight lines between its keys.
float Sample(const ModelLifeTrack<ModelFixed16>& track, float share, float otherwise) {
    const size_t count = std::min(track.times.size(), track.values.size());

    if (!count) {
        return otherwise;
    }

    constexpr float UNIT = 1.0f / 32767.0f;
    size_t key = 0;

    while (key + 1 < count && static_cast<float>(track.times[key + 1].value) * UNIT <= share) {
        key++;
    }

    const float from = static_cast<float>(track.times[key].value) * UNIT;
    const float value = static_cast<float>(track.values[key].value) * UNIT;

    if (share <= from || key + 1 == count) {
        return value;
    }

    const float to = static_cast<float>(track.times[key + 1].value) * UNIT;
    const float next = static_cast<float>(track.values[key + 1].value) * UNIT;
    return to > from ? value + (next - value) * (share - from) / (to - from) : value;
}

/// The light of a model that stands in a room or in a window, null for one outside: its colours in place of those of the frame.
const Modern::Light* FindOwnLight(const CM2Lighting& lighting, const Modern::Light& ofFrame, const C44Matrix& toView, bool isWindow) {
    if (!isWindow && !(lighting.m_flags & CM2Lighting::INTERIOR)) {
        return nullptr;
    }

    const auto found = std::ranges::find(s_roomLightings, &lighting);

    if (found != s_roomLightings.end()) {
        return &s_roomLights[found - s_roomLightings.begin()];
    }

    s_roomLightings.push_back(&lighting);

    if (isWindow) {
        return &s_roomLights.emplace_back(ModelFilePrograms::WindowLight(lighting, toView));
    }

    Modern::Light& light = s_roomLights.emplace_back(ofFrame);
    const C3Vector& way = lighting.m_sunDir;
    light.sunColour = { lighting.m_sunDiffuse.x, lighting.m_sunDiffuse.y, lighting.m_sunDiffuse.z };
    light.sunDirection = { toView.a0 * way.x + toView.a1 * way.y + toView.a2 * way.z, toView.b0 * way.x + toView.b1 * way.y + toView.b2 * way.z, toView.c0 * way.x + toView.c1 * way.y + toView.c2 * way.z };
    light.skyAmbient = light.horizonAmbient = light.groundAmbient = { lighting.m_sunAmbient.x, lighting.m_sunAmbient.y, lighting.m_sunAmbient.z };
    return &light;
}

/**
 * The model whose file an emitter of a newer file comes from, with its textures: the one it is drawn with or, for the child of
 * another emitter, the model that one takes its children from. Null for none.
 */
const CM2Model* FindModelOf(const CM2Model& model, const CParticleEmitter2& emitter) {
    const std::span<const ModelEmitter> emitters = model.m_shared->GetDraws().emitters;

    if (std::ranges::any_of(emitters, [&](const ModelEmitter& one) { return &one == emitter.m_fileEmitter; })) {
        return &model;
    }

    for (const CParticleEmitter2* const parent : std::span(model.m_particleEmitters, emitters.size())) {
        for (uint32_t i = 0; parent && i < parent->GetChildEmitterCount(); i++) {
            if (parent->GetChildEmitter(i) == &emitter) {
                return parent->m_childModel;
            }
        }
    }

    return nullptr;
}

/// The word of a texture of an emitter. @return false when the model has none there
bool FindWord(WorldRenderer& world, const CM2Model& model, uint16_t number, uint32_t& word) {
    word = 0;

    if (number >= model.m_shared->Model().textures.size() || !model.m_textures[number]) {
        return false;
    }

    CGxTex* const texture = TextureGetGxTex(model.m_textures[number], 0, nullptr);
    word = texture ? world.TextureWord(texture) : 0;
    return true;
}

/**
 * What a number that the program multiplies by `factor`, and then cuts at 1, is multiplied by so that it fades evenly. By `shown` itself,
 * what is far above 1 would stay whole until the end of a fade.
 *
 * @param shown  0 to 1
 * @return the share that leaves `shown` of the mean of min(factor * t, 1), t from 0 to 1
 */
float FadeOf(float shown, float factor) {
    const float most = std::max(factor, 1.0f);
    const float mean = shown * (1.0f - 0.5f / most);
    return mean <= 0.5f ? 2.0f * mean / most : 0.5f / (most * (1.0f - mean));
}

/// The bytes of a corner as the game writes it.
size_t CornerStride(const CParticleEmitter2& emitter) {
    return emitter.m_particle.material.flags & CParticleMat::FLAGS::LIT ? sizeof(LitCorner) : sizeof(PlainCorner);
}

/// Sets places aside for all an emitter may write, after those of the emitters before it.
Emission TakeRoom(CParticleEmitter2& emitter, const C44Matrix* frameOfReference, float shown) {
    constexpr size_t CORNERS_ALIGNMENT = 16;
    const size_t particles = emitter.GetDrawnParticles();
    const size_t corners = particles * emitter.m_vertsPerParticle;
    const Emission emission = { &emitter, frameOfReference, shown, s_room };
    s_room.vertices += corners / CParticleEmitter2::VERTICES_PER_QUAD * QUAD_VERTICES;
    s_room.corners += (corners * CornerStride(emitter) + CORNERS_ALIGNMENT - 1) & ~(CORNERS_ALIGNMENT - 1);
    s_room.sources += particles;
    s_room.records += emitter.GetSortRecords();
    return emission;
}

/// Makes the lists long enough for all that has room in them.
void MakeRoom() {
    const auto grow = [](auto& list, size_t size) {
        if (list.size() < size) {
            list.resize(size);
        }
    };
    grow(s_vertices, s_room.vertices);
    grow(s_corners, s_room.corners);
    grow(s_sources, s_room.sources);
    grow(s_records, s_room.records);
}

/**
 * Writes the triangles of an emitter, from the first of its places on. For the threads: two emitters may be written at the same time.
 *
 * @param bends  its one texture is read three times, at the places of three, and it fades by its alpha whatever its blend
 * @param rule   what the length of its soft edge goes by. Not read for one that bends: its program has a length of its own
 * @return how many vertices
 */
uint32_t WriteEmitter(const Emission& emission, bool bends, ParticleEdges::Rule rule, const C44Matrix& view) {
    CParticleEmitter2& emitter = *emission.emitter;
    const ModelEmitter& data = *emitter.m_fileEmitter;
    const float shown = emission.shown;

    if (!emitter.BeginRender(1)) {
        return 0;
    }

    const bool lit = (emitter.m_particle.material.flags & CParticleMat::FLAGS::LIT) != 0;
    const size_t stride = CornerStride(emitter);
    const uint32_t most = emitter.GetDrawnParticles();
    std::byte* const corners = s_corners.data() + emission.first.corners;
    CParticleEmitter2::ParticleSource* const sources = s_sources.data() + emission.first.sources;
    FileParticleVertex* to = s_vertices.data() + emission.first.vertices;
    const FileParticleVertex* const start = to;
    const uint32_t written = emitter.WriteVertices(emission.frameOfReference, view, corners, s_records.data() + emission.first.records, sources);
    const float scales[2] = { LayerScale(data.textureScale[0]), LayerScale(data.textureScale[1]) };
    const bool threeTextures = data.textureCount == ModelEmitter::MAX_TEXTURES;
    const bool layers = threeTextures || bends;
    const Modern::ModelBlend blend = static_cast<Modern::ModelBlend>(data.blend);
    // What is added whole is not faded by its alpha. What is not blended reads no alpha but while it fades: that of the model alone.
    const bool isWhole = blend == Modern::ModelBlend::AddedWhole || blend == Modern::ModelBlend::AddedOver;
    const bool isSolid = !bends && blend <= Modern::ModelBlend::CutOut;
    const bool isFading = !bends && shown < 1.0f;
    const float colourFactor = (!threeTextures ? 1.0f : (data.flags & F_COLOURS_TWICE) ? 4.0f : 2.0f) * data.colorScale;
    const float programFactor = !threeTextures ? 1.0f : (data.flags & F_ALPHA_TWICE) ? 4.0f : 2.0f;
    const float alphaFactor = programFactor * data.alphaScale;
    uint32_t corner = 0;

    for (uint32_t i = 0; i < most && corner < written; i++) {
        const CParticleEmitter2::ParticleSource& source = sources[i];
        const float cut = Sample(data.alphaCutoff, source.lifeShare, 0.0f);
        const float edge = ParticleEdges::Rate(rule, source.halfSize.x, source.halfSize.y);
        float offsets[2][2] = {};

        for (uint32_t layer = 0; layers && layer < 2; layer++) {
            offsets[layer][0] = LayerOffset(data, source, layer, 0);
            offsets[layer][1] = LayerOffset(data, source, layer, 1);
        }

        // The corners of a quad: left top, left bottom, right top, right bottom. A particle with a tail has two quads.
        for (uint32_t quad = 0; quad + CParticleEmitter2::VERTICES_PER_QUAD <= source.corners && corner + CParticleEmitter2::VERTICES_PER_QUAD <= written; quad += CParticleEmitter2::VERTICES_PER_QUAD) {
            FileParticleVertex made[CParticleEmitter2::VERTICES_PER_QUAD];

            for (uint32_t k = 0; k < CParticleEmitter2::VERTICES_PER_QUAD; k++) {
                PlainCorner plain;

                if (lit) {
                    LitCorner read;
                    memcpy(&read, corners + (corner + k) * stride, sizeof(read));
                    plain = { read.position, read.colour, read.coordinates };
                } else {
                    memcpy(&plain, corners + (corner + k) * stride, sizeof(plain));
                }

                C3Vector colour(plain.colour.r / 255.0f, plain.colour.g / 255.0f, plain.colour.b / 255.0f);
                float alpha = plain.colour.a / 255.0f * data.alphaScale;

                if (isSolid) {
                    alpha = FadeOf(shown, programFactor);
                } else if (isFading && shown > 0.0f) {
                    alpha *= FadeOf(shown, alphaFactor * plain.colour.a / 255.0f / shown) / shown;

                    if (isWhole) {
                        colour = colour * FadeOf(shown, colourFactor * std::max({ colour.x, colour.y, colour.z }));
                    }
                }

                const float u = k >= 2 ? 1.0f : 0.0f;
                const float v = (k & 1) ? 1.0f : 0.0f;
                FileParticleVertex& vertex = made[k];
                vertex = { { plain.position.x, plain.position.y, plain.position.z },
                    { colour.x, colour.y, colour.z, alpha },
                    { plain.coordinates.x, plain.coordinates.y },
                    { cut, edge },
                    { u * scales[0] + offsets[0][0], v * scales[0] + offsets[0][1] },
                    { u * scales[1] + offsets[1][0], v * scales[1] + offsets[1][1] } };
            }

            for (const uint32_t k : { 0u, 1u, 2u, 2u, 1u, 3u }) {
                *to++ = made[k];
            }

            corner += CParticleEmitter2::VERTICES_PER_QUAD;
        }
    }

    return static_cast<uint32_t>(to - start);
}

/**
 * Has the vertices of the draws follow each other, and leaves out the draws without any: a twinkle hides some particles.
 *
 * @return how many vertices the pass has
 */
size_t CloseGaps() {
    size_t vertices = 0;
    size_t draws = 0;

    for (size_t i = 0; i < s_emissions.size(); i++) {
        const Emission& emission = s_emissions[i];

        if (!emission.vertexCount) {
            continue;
        }

        if (emission.first.vertices != vertices) {
            const auto from = s_vertices.begin() + static_cast<ptrdiff_t>(emission.first.vertices);
            std::copy(from, from + emission.vertexCount, s_vertices.begin() + static_cast<ptrdiff_t>(vertices));
        }

        s_draws[draws] = s_draws[i];
        s_draws[draws].firstVertex = static_cast<uint32_t>(vertices);
        s_draws[draws].vertexCount = emission.vertexCount;
        s_drawn[draws++] = s_drawn[i];
        vertices += emission.vertexCount;
    }

    s_draws.resize(draws);
    s_drawn.resize(draws);
    return vertices;
}

/**
 * Keeps an emitter that bends what is behind it for DrawBends, with what it is drawn with in the view of now.
 *
 * @param source  the model its texture is of
 * @param view    its frame and the form of its edges
 */
void KeepBend(WorldRenderer& world, const M2Element& element, const CM2Model& source, const FileParticleView& view, const C44Matrix& billboard) {
    CParticleEmitter2& emitter = *element.emitter;
    const ModelEmitter& data = *emitter.m_fileEmitter;
    const CM2Model& model = *element.m_model;
    BendingEmitter kept;

    // One that has no texture, or whose picture is on its way, is left out until it has.
    if (!FindWord(world, source, data.textures[0], kept.texture) || !(kept.texture & GXVK_TEXTURE_NUMBER_MASK)) {
        return;
    }

    if (s_bendFrame != g_theGxDevicePtr->m_frameCount) {
        s_bendFrame = g_theGxDevicePtr->m_frameCount;
        s_bendVertices.clear();
        s_bendEmitters.clear();
    }

    const uint32_t textureFlags = source.m_shared->Model().textures[data.textures[0]].flags;
    kept.clampU = !(textureFlags & ModelTexture::F_WRAP_U);
    kept.clampV = !(textureFlags & ModelTexture::F_WRAP_V);
    kept.firstVertex = static_cast<uint32_t>(s_bendVertices.size());
    // It gives its places back: its vertices are copied at once.
    const Room before = s_room;
    const Emission emission = TakeRoom(emitter, model.m_frameOfReference, std::clamp(element.m_alpha, 0.0f, 1.0f));
    MakeRoom();
    s_room = before;
    const uint32_t count = WriteEmitter(emission, true, ParticleEdges::Rule::OneYard, billboard);
    const std::span<const FileParticleVertex> made = std::span(s_vertices).subspan(emission.first.vertices, count);
    const std::array<float, 16>& toClip = view.frame.frame.viewToClip.m;

    for (size_t first = 0; first + QUAD_VERTICES <= made.size(); first += QUAD_VERTICES) {
        const std::span<const FileParticleVertex> quad = made.subspan(first, QUAD_VERTICES);
        const auto isFar = [&](const FileParticleVertex& corner) {
            const auto [x, y, z] = corner.position;
            return x * toClip[3] + y * toClip[7] + z * toClip[11] + toClip[15] >= Modern::FARTHEST_BENDING;
        };

        // The program counts the height down to 0 at that distance, and past it on under 0, where it would bend again.
        if (std::ranges::all_of(quad, isFar)) {
            continue;
        }

        for (const FileParticleVertex& corner : quad) {
            Modern::BendVertex& vertex = s_bendVertices.emplace_back();
            std::ranges::copy(corner.position, vertex.place);
            std::ranges::copy(corner.colour, vertex.colour);
            std::ranges::copy(corner.tile, vertex.first);
            std::ranges::copy(corner.second, vertex.second);
            std::ranges::copy(corner.third, vertex.third);
        }
    }

    kept.vertexCount = static_cast<uint32_t>(s_bendVertices.size()) - kept.firstVertex;

    if (kept.vertexCount) {
        model.m_shared->m_cache->LinkToSharedUpdateList(model.m_shared);
        s_bendEmitters.push_back(kept);
        s_bendView = view.frame;
        s_bendEdgeForm = view.edgeForm;
        s_bendView.frame.fogs = {};
        s_bendView.groupFogs = {};
    }
}

void StartFrame() {
    if (s_frameOfCounts == g_theGxDevicePtr->m_frameCount) {
        return;
    }

    // One line the first time something is drawn, and the first time something is left out for each reason.
    const uint32_t kinds = (s_counts.drawn ? 1u : 0u) | (s_counts.refused ? 2u : 0u) | (s_counts.noTexture ? 4u : 0u) | (s_counts.otherBlend ? 8u : 0u) | (s_counts.withoutQuads ? 16u : 0u) | (s_counts.bent ? 32u : 0u);

    if (kinds & ~s_said) {
        s_said |= kinds;
        CGxDevice::Log("Models: particles of the newer files: %u emitters in sight, %u drawn (%u particles), %u late; left out: %u without programs, memory or frame, %u without a texture, %u of another blend; %u bend what is behind them, %u of these drawn; of all files: %u emitters with neither a head nor a tail",
            s_counts.emitters, s_counts.drawn, s_counts.particles, s_counts.late, s_counts.refused, s_counts.noTexture, s_counts.otherBlend, s_counts.bends, s_counts.bent, s_counts.withoutQuads);
    }

    s_frameOfCounts = g_theGxDevicePtr->m_frameCount;
    s_counts = {};
}

/// The view the marked elements of a pass are drawn in. @return false when there is none
bool FindView(const CM2Scene& scene, const C44Matrix& toView, std::span<const M2Element> elements, std::span<const uint32_t> order, ModelFilePrograms::WindowView& ofWindow, FileParticleView& view) {
    if (!scene.m_isWindow) {
        return ModelFilePrograms::FindFrame(scene, toView, view.frame);
    }

    std::vector<const CM2Lighting*> lightings;

    for (const uint32_t place : order) {
        const M2Element& element = elements[place];

        if ((element.m_flags & M2Element::FLAGS::FILE_PARTICLES) && element.m_model->m_currentLighting) {
            lightings.push_back(element.m_model->m_currentLighting);
        }
    }

    if (!ModelFilePrograms::FindWindowView(scene, toView, lightings, ofWindow)) {
        return false;
    }

    view.frame = ofWindow.frame;
    view.window = true;
    view.lamps = ofWindow.lamps;
    return true;
}

/// Gives back what the passes were written in.
void FreeMemory() {
    s_vertices = {};
    s_draws = {};
    s_drawn = {};
    s_emissions = {};
    s_corners = {};
    s_sources = {};
    s_records = {};
    s_roomLights = {};
    s_roomLightings = {};
}

} // namespace

void ModelFileParticles::SetBending(uint32_t (*quality)()) {
    s_bending = quality;
}

void ModelFileParticles::SetEdges(ParticleEdges::Settings (*settings)()) {
    s_edges = settings;
}

void ModelFileParticles::SetEnabled(bool enabled) {
    s_enabled = enabled;
}

bool ModelFileParticles::IsWanted() {
    return s_enabled;
}

void ModelFileParticles::CountWithoutQuads(uint32_t emitters) {
    StartFrame();
    s_counts.withoutQuads += emitters;
}

float ModelFileParticles::Gravity(const ModelEmitter& emitter, float key) {
    if (!emitter.newer || !(emitter.flags & ModelEmitter::F_PACKED_GRAVITY)) {
        return key;
    }

    const uint32_t bits = std::bit_cast<uint32_t>(key);
    const float x = static_cast<float>(static_cast<int8_t>(bits & 0xFF)) / 128.0f;
    const float y = static_cast<float>(static_cast<int8_t>((bits >> 8) & 0xFF)) / 128.0f;
    const float strength = static_cast<float>(static_cast<int16_t>(bits >> 16)) * GRAVITY_UNIT;
    // The packed vector is the push itself; the game counts a gravity as a pull downward.
    return -std::sqrt(std::max(0.0f, 1.0f - x * x - y * y)) * strength;
}

uint32_t ModelFileParticles::Write(const CM2Scene& scene, const C44Matrix& toView, std::span<const M2Element> elements, std::span<const uint32_t> order) {
    JOBS_ASSERT_SERIAL();
    s_pass++;
    s_cursor = 0;
    s_drawnUpTo = UINT32_MAX;
    s_draws.clear();
    s_drawn.clear();
    s_emissions.clear();
    s_room = {};
    s_roomLights.clear();
    s_roomLightings.clear();
    FileParticleRenderer* const renderer = g_theGxDevicePtr->FileParticles();

    if (std::ranges::none_of(order, [&](uint32_t element) { return (elements[element].m_flags & M2Element::FLAGS::FILE_PARTICLES) != 0; })) {
        // The renderer gives the memory of the card back once nothing was drawn for a while.
        if (s_vertices.capacity() && !(renderer && renderer->HoldsMemory())) {
            FreeMemory();
        }

        return s_pass;
    }

    StartFrame();
    WorldRenderer* const world = g_theGxDevicePtr->World();
    const bool isWindow = scene.m_isWindow;
    ModelFilePrograms::WindowView ofWindow;
    FileParticleView view;
    const bool hasFrame = renderer && world && renderer->HasPrograms() && FindView(scene, toView, elements, order, ofWindow, view);
    const ParticleEdges::Settings edges = s_edges ? s_edges() : ParticleEdges::Settings();

    if (hasFrame) {
        // The way the eye looks is the axis of the depth, which the clip space says the sign of.
        const ParticleEdges::OfView ofView = ParticleEdges::FindView(edges, toView.c2 * view.frame.frame.viewToClip.m[11], isWindow);
        view.edgeForm = ofView.form;
        view.oneOverFarthest = ofView.oneOverFarthest;
    }

    uint32_t late = 0;
    // The quads face the eye, which the view of the scene has at its origin.
    C44Matrix billboard = scene.m_view;
    billboard.Translate(C3Vector(scene.m_viewInv.d0, scene.m_viewInv.d1, scene.m_viewInv.d2));
    // The lights of the models are in the view of the scene, whatever view is drawn.
    const C44Matrix ofLights = scene.m_otherView ? scene.m_viewInv.AffineInverse() : toView;
    // Whether those that bend can be drawn. Asked for with the first of them.
    std::optional<bool> canBend;

    for (uint32_t place = 0; place < order.size(); place++) {
        const M2Element& element = elements[order[place]];

        if (!(element.m_flags & M2Element::FLAGS::FILE_PARTICLES)) {
            continue;
        }

        s_counts.emitters++;
        CParticleEmitter2& emitter = *element.emitter;
        const ModelEmitter& data = *emitter.m_fileEmitter;
        const CM2Model& model = *element.m_model;

        // Never drawn as a colour: what cannot bend is left out. The other scenes are small pictures of one model.
        if (Modern::EmitterBends(data.flags)) {
            s_counts.bends++;

            if (hasFrame && scene.m_isWorld) {
                BendingRenderer* const bending = g_theGxDevicePtr->Bending();
                canBend = canBend.value_or(bending && bending->Find(BendSettingsNow()) == BendingRenderer::State::Ready);

                if (const CM2Model* const source = *canBend ? FindModelOf(model, emitter) : nullptr) {
                    KeepBend(*world, element, *source, view, billboard);
                }
            }

            continue;
        }

        if (!hasFrame || s_draws.size() == FileParticleRenderer::MOST_DRAWS) {
            s_counts.refused++;
            continue;
        }

        if (data.blend > LAST_BLEND) {
            s_counts.otherBlend++;
            continue;
        }

        FileParticleDraw draw;
        draw.threeTextures = data.textureCount == ModelEmitter::MAX_TEXTURES;
        const CM2Model* const source = FindModelOf(model, emitter);
        bool named = source != nullptr;
        bool there = true;

        for (uint32_t i = 0; i < data.textureCount && i < draw.textures.size(); i++) {
            named = named && FindWord(*world, *source, data.textures[i], draw.textures[i]);
            there = there && (draw.textures[i] & GXVK_TEXTURE_NUMBER_MASK) != 0;
        }

        if (!named) {
            s_counts.noTexture++;
            continue;
        }

        if (!there) {
            late++;
            continue;
        }

        const uint32_t textureFlags = source->m_shared->Model().textures[data.textures[0]].flags;
        draw.blend = static_cast<Modern::ModelBlend>(data.blend);
        draw.unlit = (data.flags & ModelEmitter::F_UNLIT) != 0;
        draw.unfogged = (data.flags & ModelEmitter::F_UNFOGGED) != 0 || (isWindow && !(model.m_currentLighting && ModelFilePrograms::HasWindowFog(*model.m_currentLighting)));
        draw.fades = element.m_alpha < CM2Model::WHOLE_ALPHA;
        draw.clampU = !(textureFlags & ModelTexture::F_WRAP_U);
        draw.clampV = !(textureFlags & ModelTexture::F_WRAP_V);
        draw.doubled = ((data.flags & F_COLOURS_TWICE) ? 1u : 0u) | ((data.flags & F_ALPHA_TWICE) ? 2u : 0u);
        draw.colourScale = data.colorScale;
        draw.softEdge = ParticleEdges::IsSoft(edges.rule, source->m_shared->Model().flags, data.flags);

        // Before its corners are written.
        switch (renderer->Find(draw, isWindow)) {
            case FileParticleRenderer::State::Ready:
                break;

            case FileParticleRenderer::State::Loading:
                late++;
                continue;

            case FileParticleRenderer::State::Refused:
                s_counts.refused++;
                continue;
        }

        draw.inRoom = model.m_currentLighting && (model.m_currentLighting->m_flags & CM2Lighting::INTERIOR) != 0;
        // A particle without light of its own reads none.
        draw.light = model.m_currentLighting && !draw.unlit ? FindOwnLight(*model.m_currentLighting, view.frame.frame.light, ofLights, isWindow) : nullptr;
        s_emissions.push_back(TakeRoom(emitter, model.m_frameOfReference, std::clamp(element.m_alpha, 0.0f, 1.0f)));
        s_draws.push_back(draw);
        s_drawn.push_back({ place, model.m_shared });
    }

    MakeRoom();
    Jobs::For(static_cast<uint32_t>(s_emissions.size()), EMITTER_BLOCK, [&](uint32_t begin, uint32_t end) {
        for (Emission& emission : std::span(s_emissions).subspan(begin, end - begin)) {
            emission.vertexCount = WriteEmitter(emission, false, edges.rule, billboard);
        }
    });
    const size_t vertices = CloseGaps();

    if (!s_draws.empty()) {
        view.vertices = std::span(s_vertices).first(vertices);
        view.draws = s_draws;
        renderer->Prepare(view);
        const FileParticleCounts counts = renderer->Counts();
        late += counts.loading;
        s_counts.refused += counts.refused + counts.notReady;
        ModelFilePrograms::NoteLateInWindow(isWindow ? counts.notReady : 0);
    }

    s_counts.late += late;
    ModelFilePrograms::NoteLateInWindow(isWindow ? late : 0);

    return s_pass;
}

bool ModelFileParticles::Draw(uint32_t pass, uint32_t index) {
    // Another scene may be drawn in the middle of a pass, by the callback of a model.
    if (pass != s_pass) {
        return false;
    }

    while (s_cursor < s_drawn.size() && s_drawn[s_cursor].place < index) {
        s_cursor++;
    }

    if (s_cursor == s_drawn.size() || s_drawn[s_cursor].place != index) {
        return false;
    }

    FileParticleRenderer& renderer = *g_theGxDevicePtr->FileParticles();
    const uint32_t draw = s_cursor++;

    if (!renderer.CanDraw(draw)) {
        return false;
    }

    s_drawn[draw].shared->m_cache->LinkToSharedUpdateList(s_drawn[draw].shared);

    if (s_drawnUpTo != index) {
        renderer.Begin();
    }

    renderer.Draw(draw);
    s_drawnUpTo = index + 1;
    s_counts.drawn++;
    s_counts.particles += s_draws[draw].vertexCount / 6;
    s_counts.roomLit += s_draws[draw].inRoom && s_draws[draw].light ? 1 : 0;
    return true;
}

void ModelFileParticles::DrawBends(bool underLiquid) {
    BendingRenderer* const bending = g_theGxDevicePtr->Bending();

    if (s_bendEmitters.empty()) {
        // As long as the renderer keeps its pictures, another one is likely to come.
        if (s_bendVertices.capacity() && !(bending && bending->Bytes())) {
            s_bendVertices = {};
            s_bendEmitters = {};
        }

        return;
    }

    JOBS_ASSERT_SERIAL();

    if (bending && s_bendFrame == g_theGxDevicePtr->m_frameCount) {
        BendingView view;
        view.settings = BendSettingsNow();
        view.frame = s_bendView;
        view.underLiquid = underLiquid;
        view.edgeForm = s_bendEdgeForm;
        view.vertices = s_bendVertices;
        view.emitters = s_bendEmitters;
        s_counts.bent += bending->Draw(view);
    }

    s_bendVertices.clear();
    s_bendEmitters.clear();
}

const ModelFileParticles::Counts& ModelFileParticles::FrameCounts() {
    static constexpr Counts NONE;
    // Those of an older frame stay when nothing newer is in sight. The device may have counted the frame already.
    return g_theGxDevicePtr->m_frameCount - s_frameOfCounts <= 1 ? s_counts : NONE;
}
