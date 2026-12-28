#include "engine/ui/frames/SpecialBatch.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <optional>
#include <span>
#include "engine/graphics/device/CGxDevice.h"
#include "engine/graphics/device/InterfaceRenderer.h"
#include "engine/graphics/device/Gx.h"
#include "engine/graphics/device/gpu-resources/CGxVertexPCT.h"
#include "engine/graphics/fonts/GxuFont.h"
#include "engine/base/Coordinate.h"
#include "engine/graphics/textures/Texture.h"
#include "engine/math/CImVector.h"
#include "engine/storm/storm.h"
#include "engine/ui/frames/CRenderBatch.h"
#include "engine/ui/frames/CSimpleBatchedMesh.h"
#include "engine/ui/frames/CSimpleFrame.h"
#include "engine/ui/frames/CSimpleRender.h"
#include "engine/ui/frames/ShapeCut.h"
#include "engine/ui/regions/CSimpleTexture.h"
#include "engine/ui/regions/TextureLook.h"
#include "engine/ui/regions/TextureShape.h"

namespace {
    constexpr std::size_t MOST_INDICES = 0x20000;
    constexpr std::size_t MOST_VERTICES = 0x10000;

    static_assert(ShapeCut::MASKED_SETS == 1 + ModernPrograms::MAX_INTERFACE_MASKS);

    /** What two shapes need in common to go in one draw, as the sort of a batch compares it. */
    struct Look {
        CGxTex* texture;
        int32_t blend;
        CGxShader* shader;

        bool operator==(const Look&) const = default;
    };

    Look LookOf(const CSimpleBatchedMesh& mesh) {
        const int32_t blend = mesh.m_color && mesh.m_alphaMode < GxBlend_Alpha ? GxBlend_Alpha : mesh.m_alphaMode;
        return { mesh.m_texSort, blend, mesh.m_shader };
    }

    /** A shape, and where its corners are drawn: those of its own when its frame is where the layout has it. */
    struct PlacedMesh {
        const CSimpleBatchedMesh& mesh;
        std::span<const C3Vector> places;
    };

    /** The colour as the interface keeps it, and the place on the picture. */
    ShapeCut::Corner<ShapeCut::PLAIN_SETS> CornerOf(const PlacedMesh& placed, uint32_t index) {
        const CSimpleBatchedMesh& mesh = placed.mesh;
        ShapeCut::Corner<ShapeCut::PLAIN_SETS> corner = { placed.places[index], CImVector(0xFF, 0xFF, 0xFF, 0xFF), { mesh.m_texCoord[index] } };

        if (mesh.m_color) {
            corner.color = mesh.m_color[(index * mesh.m_colorCount) >> 2];
        }

        if (mesh.m_onAtlas) {
            C2Vector& coordinate = corner.coordinates[0];
            coordinate.x = mesh.m_atlasScale * coordinate.x + mesh.m_atlasOffset.x;
            coordinate.y = mesh.m_atlasScale * coordinate.y + mesh.m_atlasOffset.y;
        }

        return corner;
    }

    void DrawShapes(const CSimpleBatchedMesh& like);

    /** The corners of the next draw of the stock interface. */
    struct PlainCorners {
        std::vector<CGxVertexPCT0> vertices;
        std::vector<uint16_t> indices;

        /** What comes next has to fit in the numbers of the indices. */
        void MakeRoom(const CSimpleBatchedMesh& mesh, std::size_t newVertices, std::size_t newIndices) {
            if (vertices.size() + newVertices >= MOST_VERTICES || indices.size() + newIndices >= MOST_INDICES) {
                DrawShapes(mesh);
            }
        }

        ShapeCut::Corner<ShapeCut::PLAIN_SETS> Read(const PlacedMesh& placed, uint32_t index) const {
            ShapeCut::Corner<ShapeCut::PLAIN_SETS> corner = CornerOf(placed, index);

            if (placed.mesh.m_color) {
                GxFormatColor(corner.color);
            }

            return corner;
        }

        void Add(const ShapeCut::Corner<ShapeCut::PLAIN_SETS>& corner) {
            CGxVertexPCT0 vertex;
            vertex.p = corner.place;
            vertex.c = corner.color;
            vertex.tc = corner.coordinates[0];
            vertices.push_back(vertex);
        }
    };

    /** A draw of the newer program: textures of one file that have the same masks and the same numbers. */
    struct LookedDraw {
        TextureLook look;
        std::vector<InterfaceVertex> vertices;
        std::vector<uint16_t> indices;
        /** Those it holds, for the plain way when the program cannot draw them. */
        std::vector<const CSimpleBatchedMesh*> meshes;

        bool IsFor(const TextureLook& other) const {
            return look.masks == other.masks && !std::memcmp(&look.look, &other.look, sizeof(other.look));
        }

        bool HasRoom(const CSimpleBatchedMesh& mesh) const {
            // A cut triangle has more corners than it had.
            const std::size_t most = std::max<std::size_t>(mesh.m_positionCount, mesh.m_indexCount / 3 * ShapeCut::MOST_CORNERS);
            return vertices.size() + most < MOST_VERTICES;
        }

        void MakeRoom(const CSimpleBatchedMesh&, std::size_t, std::size_t) const {}

        ShapeCut::Corner<ShapeCut::MASKED_SETS> Read(const PlacedMesh& placed, uint32_t index) const;

        void Add(const ShapeCut::Corner<ShapeCut::MASKED_SETS>& corner) { vertices.push_back({ corner.place, corner.color, corner.coordinates }); }
    };

    // What the next draws hold. Kept between two draws for its memory only.
    PlainCorners s_plain;
    std::vector<LookedDraw> s_looked;
    std::size_t s_lookedCount;
    /** Where the places of the texture that is added now fall on its masks: two textures of one draw lie at different places. */
    TextureLook s_look;
    /** The corners of the shape that is added now, where they are drawn. */
    std::vector<C3Vector> s_places;
    /** What the shape that is added now lies across. */
    std::vector<const ShapeCut::Edges*> s_cuts;
    std::vector<const CSimpleBatchedMesh*> s_refused;
    /** Drawn the plain way in the stock grey. */
    std::vector<const CSimpleBatchedMesh*> s_greyed;

    ShapeCut::Corner<ShapeCut::MASKED_SETS> LookedDraw::Read(const PlacedMesh& placed, uint32_t index) const {
        const ShapeCut::Corner<ShapeCut::PLAIN_SETS> plain = CornerOf(placed, index);
        ShapeCut::Corner<ShapeCut::MASKED_SETS> corner = { plain.place, plain.color, {} };
        corner.coordinates.fill(C2Vector(0.0f, 0.0f));
        corner.coordinates[0] = plain.coordinates[0];

        for (uint32_t mask = 0; mask < s_look.look.masks; mask++) {
            corner.coordinates[1 + mask] = s_look.planes[mask].Of(placed.mesh.m_position[index]);
        }

        return corner;
    }

    template <typename Corners>
    void AddWhole(const PlacedMesh& placed, Corners& to) {
        const CSimpleBatchedMesh& mesh = placed.mesh;
        to.MakeRoom(mesh, mesh.m_positionCount, mesh.m_indexCount);
        const std::size_t first = to.vertices.size();

        for (uint32_t i = 0; i < mesh.m_positionCount; i++) {
            to.Add(to.Read(placed, i));
        }

        for (uint32_t i = 0; i < mesh.m_indexCount; i++) {
            to.indices.push_back(static_cast<uint16_t>(first + mesh.m_indices[i]));
        }
    }

    template <typename Corners, std::size_t SETS>
    void AddCutTriangle(const CSimpleBatchedMesh& mesh, std::span<const ShapeCut::Edges* const> cuts, const std::array<ShapeCut::Corner<SETS>, 3>& triangle, Corners& to) {
        const auto kept = ShapeCut::CutTriangle(*cuts.front(), triangle);

        // What a turned rectangle and an upright one leave has more sides than one of them can give: what is left is cut again.
        if (cuts.size() > 1) {
            for (uint32_t corner = 2; corner < kept.count; corner++) {
                AddCutTriangle(mesh, cuts.subspan(1), std::array{ kept.corners[0], kept.corners[corner - 1], kept.corners[corner] }, to);
            }

            return;
        }

        to.MakeRoom(mesh, ShapeCut::MOST_CORNERS, 3 * (ShapeCut::MOST_CORNERS - 2));
        const std::size_t first = to.vertices.size();

        // A strip of hundreds of moving pieces with a mask, cut along all of its length: rather a gap than wrong numbers.
        if (first + kept.count > MOST_VERTICES) {
            return;
        }

        for (uint32_t corner = 0; corner < kept.count; corner++) {
            to.Add(kept.corners[corner]);
        }

        for (uint32_t corner = 2; corner < kept.count; corner++) {
            to.indices.push_back(static_cast<uint16_t>(first));
            to.indices.push_back(static_cast<uint16_t>(first + corner - 1));
            to.indices.push_back(static_cast<uint16_t>(first + corner));
        }
    }

    template <typename Corners>
    void AddCut(const PlacedMesh& placed, std::span<const ShapeCut::Edges* const> cuts, Corners& to) {
        const CSimpleBatchedMesh& mesh = placed.mesh;

        for (uint32_t i = 0; i + 2 < mesh.m_indexCount; i += 3) {
            const std::array triangle = { to.Read(placed, mesh.m_indices[i]), to.Read(placed, mesh.m_indices[i + 1]), to.Read(placed, mesh.m_indices[i + 2]) };
            AddCutTriangle(mesh, cuts, triangle, to);
        }
    }

    void DrawShapes(const CSimpleBatchedMesh& like) {
        auto& [vertices, indices] = s_plain;

        if (indices.empty()) {
            return;
        }

        GxRsSet(GxRs_Texture0, TextureGetGxTex(like.m_texture, 1, nullptr));
        GxRsSet(GxRs_BlendingMode, LookOf(like).blend);
        GxRsDefault(GxRs_AlphaRef);
        GxRsSet(GxRs_PixelShader, like.m_shader);

        const auto vertexCount = static_cast<uint32_t>(vertices.size());
        const auto indexCount = static_cast<uint32_t>(indices.size());
        CGxBuf* vertexBuf = GxBufStream(GxPoolTarget_Vertex, sizeof(CGxVertexPCT0), vertexCount);
        CGxBuf* indexBuf = GxBufStream(GxPoolTarget_Index, sizeof(uint16_t), indexCount);
        std::memcpy(GxBufLock(vertexBuf), vertices.data(), sizeof(CGxVertexPCT0) * vertexCount);
        std::memcpy(GxBufLock(indexBuf), indices.data(), sizeof(uint16_t) * indexCount);
        GxBufUnlock(vertexBuf, sizeof(CGxVertexPCT0) * vertexCount);
        GxBufUnlock(indexBuf, sizeof(uint16_t) * indexCount);
        GxPrimVertexPtr(vertexBuf, GxVBF_PCT);
        g_theGxDevicePtr->PrimIndexPtr(indexBuf);

        CGxBatch gxBatch;
        gxBatch.m_primType = GxPrim_Triangles;
        gxBatch.m_start = 0;
        gxBatch.m_count = indexCount;
        gxBatch.m_minIndex = 0;
        gxBatch.m_maxIndex = vertexCount - 1;
        GxDraw(&gxBatch, 1);

        vertices.clear();
        indices.clear();
    }

    /** False when nothing of it is on the screen yet. */
    bool DrawLooked(const LookedDraw& looked) {
        const CSimpleBatchedMesh& like = *looked.meshes.front();
        InterfaceDraw draw;
        draw.look = looked.look.look;
        draw.picture = TextureGetGxTex(like.m_texture, 1, nullptr);
        draw.masks = looked.look.masks;
        draw.blend = LookOf(like).blend == GxBlend_Add ? InterfaceBlend::Added : InterfaceBlend::Over;
        draw.vertices = looked.vertices;
        draw.indices = looked.indices;
        return g_theGxDevicePtr->Interface()->Draw(draw);
    }

    /** What draws masks and effects now. Null on another device, without the files of the player and until they are ready. */
    InterfaceRenderer* ReadyRenderer() {
        InterfaceRenderer* renderer = g_theGxDevicePtr->Interface();
        return renderer && renderer->HasPrograms() ? renderer : nullptr;
    }

    /**
     * Where the shapes of the interface show a rectangle, in parts of the window: its projection moves them by a fraction of a
     * pixel, so that an edge can fall one pixel beside where the rectangle alone says. The half pixel of the device is left out.
     */
    CRect OnScreen(const CRect& rect) {
        C44Matrix view;
        GxXformView(view);
        const C44Matrix toClip = view * g_theGxDevicePtr->m_projection;
        const auto& viewport = g_theGxDevicePtr->m_viewport;

        const auto x = [&](float place) {
            return viewport.x.l + ((place * toClip.a0 + toClip.d0) / toClip.d3 * 0.5f + 0.5f) * (viewport.x.h - viewport.x.l);
        };
        const auto y = [&](float place) {
            return viewport.y.l + ((place * toClip.b1 + toClip.d1) / toClip.d3 * 0.5f + 0.5f) * (viewport.y.h - viewport.y.l);
        };

        CRect screen;
        screen.minX = x(rect.minX);
        screen.maxX = x(rect.maxX);
        screen.minY = y(rect.minY);
        screen.maxY = y(rect.maxY);
        return screen;
    }

    /**
     * The pixels of the window under the places of the layout, as the shapes that are drawn now cover them: a side that lies on
     * the line between two pixels covers all of the one and nothing of the other.
     */
    class PixelGrid {
        public:
        PixelGrid() {
            CRect window;
            g_theGxDevicePtr->CapsWindowSize(window);
            const CRect one = OnScreen({ 0.0f, 0.0f, 1.0f, 1.0f });
            const float width = window.maxX - window.minX;
            const float height = window.maxY - window.minY;
            // As the scissor below counts them.
            const float line = g_theGxDevicePtr->Caps().m_pixelCenterOnEdge ? 0.0f : 0.5f;
            m_across = { one.minX * width + line, (one.maxX - one.minX) * width };
            // From the top.
            m_down = { (1.0f - one.minY) * height + line, (one.minY - one.maxY) * height };
        }

        bool IsUsable() const { return m_across.pixels != 0.0f && m_down.pixels != 0.0f; }

        /** Moves the sides of an upright rectangle to the next lines, with all that lies in it. */
        void Settle(const std::array<C3Vector, 3>& corners, std::span<C3Vector> places) const {
            std::array<C2Vector, 3> on;
            std::ranges::transform(corners, on.begin(), [this](const C3Vector& corner) { return C2Vector(m_across.Of(corner.x), m_down.Of(corner.y)); });
            const auto& [upperLeft, lowerLeft, upperRight] = on;
            const auto isSame = [](float one, float other) {
                constexpr float SAME_PLACE = 0.02f;
                return std::fabs(one - other) < SAME_PLACE;
            };
            const bool isUpright = isSame(upperLeft.x, lowerLeft.x) && isSame(upperLeft.y, upperRight.y);
            const bool isOnItsSide = isSame(upperLeft.y, lowerLeft.y) && isSame(upperLeft.x, upperRight.x);

            if (!isUpright && !isOnItsSide) {
                return;
            }

            const Side across = SideOf(lowerLeft.x, upperRight.x);
            const Side down = SideOf(lowerLeft.y, upperRight.y);

            for (C3Vector& place : places) {
                place.x = m_across.Back(across.Settled(m_across.Of(place.x)));
                place.y = m_down.Back(down.Settled(m_down.Of(place.y)));
            }
        }

        private:
        struct Axis {
            float first;
            float pixels;

            float Of(float place) const { return first + place * pixels; }
            float Back(float pixel) const { return (pixel - first) / pixels; }
        };

        /** From where it is to where it goes. */
        struct Side {
            float first;
            float last;
            float newFirst;
            float newLast;

            float Settled(float place) const { return last > first ? newFirst + (place - first) * (newLast - newFirst) / (last - first) : place; }
        };

        static Side SideOf(float one, float other) {
            // Two lines of one width in two places of the layout differ by a rounding.
            constexpr float NOISE = 0.01f;
            const auto nearest = [](float value) { return std::floor(value + 0.5f + NOISE); };
            Side side = { std::min(one, other), std::max(one, other), 0.0f, 0.0f };
            side.newFirst = nearest(side.first);
            side.newLast = nearest(side.last);
            const float size = side.last - side.first;

            // A thin line would be one pixel here and two there: it has the same number everywhere.
            constexpr float THIN = 3.0f;

            if (size < THIN) {
                const float pixels = std::max(nearest(size), 1.0f);

                if (std::fabs(side.newFirst - side.first) <= std::fabs(side.newLast - side.last) + NOISE) {
                    side.newLast = side.newFirst + pixels;
                } else {
                    side.newFirst = side.newLast - pixels;
                }
            }

            return side;
        }

        Axis m_across;
        Axis m_down;
    };

    /** Of the batch that is drawn now, once a shape has asked for it. */
    std::optional<PixelGrid> s_pixels;

    /**
     * Keeps what a callback draws within a rectangle, and within the one of the callback it is called from. The edges fall on
     * the same pixels as those of a shape cut to that rectangle.
     */
    class ScissorScope {
        public:
        ScissorScope(const CSimpleFrame* frame, const CRect& screenRect) : m_frame(frame), m_outer(s_current) {
            CRect window;
            g_theGxDevicePtr->CapsWindowSize(window);
            const float width = window.maxX - window.minX;
            const float height = window.maxY - window.minY;

            // The first pixel after an edge is the first one whose centre is: the device has moved the centres by half a pixel, or
            // they are in the middle.
            const float centre = g_theGxDevicePtr->Caps().m_pixelCenterOnEdge ? 0.5f : 0.0f;
            const auto after = [centre](float edge) {
                constexpr float NOISE = 0.001f;
                return std::ceil(edge - centre - NOISE);
            };

            m_pixels.minX = after(screenRect.minX * width);
            m_pixels.maxX = after(screenRect.maxX * width);
            m_pixels.minY = after((1.0f - screenRect.maxY) * height);
            m_pixels.maxY = after((1.0f - screenRect.minY) * height);

            if (m_outer) {
                m_pixels.minX = std::max(m_pixels.minX, m_outer->m_pixels.minX);
                m_pixels.maxX = std::min(m_pixels.maxX, m_outer->m_pixels.maxX);
                m_pixels.minY = std::max(m_pixels.minY, m_outer->m_pixels.minY);
                m_pixels.maxY = std::min(m_pixels.maxY, m_outer->m_pixels.maxY);
            }

            m_hasPixels = m_pixels.minX < m_pixels.maxX && m_pixels.minY < m_pixels.maxY && width > 0.0f && height > 0.0f;

            // The device rounds the far sides up to the next pixel: half a pixel less gives the one meant.
            m_parts.minX = m_pixels.minX / width;
            m_parts.maxX = (m_pixels.maxX - 0.5f) / width;
            m_parts.maxY = 1.0f - m_pixels.minY / height;
            m_parts.minY = 1.0f - (m_pixels.maxY - 0.5f) / height;

            if (m_hasPixels) {
                s_current = this;
                this->Apply();
            }
        }

        ScissorScope(const ScissorScope&) = delete;
        ScissorScope& operator=(const ScissorScope&) = delete;

        ~ScissorScope() {
            if (!m_hasPixels) {
                return;
            }

            s_current = m_outer;

            if (m_outer) {
                m_outer->Apply();
            } else {
                GxRsSet(GxRs_ScissorTest, 0);
            }
        }

        bool HasPixels() const { return m_hasPixels; }

        /** The rectangle of the frame already cuts all that is drawn now. */
        static bool IsWithin(const CSimpleFrame* frame) {
            const ScissorScope* scope = s_current;

            while (scope && scope->m_frame != frame) {
                scope = scope->m_outer;
            }

            return scope != nullptr;
        }

        private:
        void Apply() const {
            g_theGxDevicePtr->SetScissor(m_parts);
            GxRsSet(GxRs_ScissorTest, 1);
        }

        static inline const ScissorScope* s_current = nullptr;

        const CSimpleFrame* m_frame;
        const ScissorScope* m_outer;
        /** From the top left corner of the window. */
        CRect m_pixels;
        CRect m_parts;
        bool m_hasPixels;
    };
}

SpecialBatch::~SpecialBatch() {
    for (const Texts& texts : this->m_texts) {
        GxuFontDestroyBatch(texts.batch);
    }
}

uint32_t SpecialBatch::AddClip(CSimpleFrame* frame, CSimpleFrame* placer) {
    const auto found = std::ranges::find_if(this->m_clips, [frame, placer](const Clip& clip) { return clip.frame == frame && clip.placer == placer && !clip.isOnPixels; });

    if (found != this->m_clips.end()) {
        return static_cast<uint32_t>(found - this->m_clips.begin()) + 1;
    }

    Clip& clip = this->m_clips.emplace_back();
    clip.frame = frame;
    clip.placer = placer;
    return static_cast<uint32_t>(this->m_clips.size());
}

uint32_t SpecialBatch::OnWholePixels(uint32_t number) {
    const Clip like = this->m_clips[number - 1];
    const auto found = std::ranges::find_if(this->m_clips, [&like](const Clip& clip) { return clip.frame == like.frame && clip.placer == like.placer && clip.isOnPixels; });

    if (found != this->m_clips.end()) {
        return static_cast<uint32_t>(found - this->m_clips.begin()) + 1;
    }

    Clip& clip = this->m_clips.emplace_back();
    clip.frame = like.frame;
    clip.placer = like.placer;
    clip.isOnPixels = true;
    return static_cast<uint32_t>(this->m_clips.size());
}

CGxStringBatch* SpecialBatch::TextsOf(int32_t subLevel) {
    const auto place = std::ranges::lower_bound(this->m_texts, subLevel, {}, &Texts::subLevel);

    if (place != this->m_texts.end() && place->subLevel == subLevel) {
        return place->batch;
    }

    return this->m_texts.insert(place, { subLevel, GxuFontCreateBatch(false, false) })->batch;
}

void SpecialBatch::MeasurePlaced(Clip& clip) {
    bool isFirst = true;
    // The rectangles in a row that were turned together are one, before the turn.
    DrawnPlace turnedPlace;
    CRect turnedRect;

    const auto addTurned = [&]() {
        if (turnedPlace.IsAtRest()) {
            return;
        }

        const auto corner = [&](float x, float y) { return turnedPlace.Of(x, y); };
        clip.turned.push_back({ corner(turnedRect.minX, turnedRect.minY), corner(turnedRect.minX, turnedRect.maxY), corner(turnedRect.maxX, turnedRect.maxY), corner(turnedRect.maxX, turnedRect.minY) });
        clip.turnedEdges.push_back(ShapeCut::EdgesOf(clip.turned.back()));
    };

    constexpr float FAR_AWAY = 100.0f;
    clip.rect = { -FAR_AWAY, -FAR_AWAY, FAR_AWAY, FAR_AWAY };
    clip.isEmpty = false;

    for (const CSimpleFrame* frame = clip.frame; frame && !clip.isEmpty; frame = frame->m_parent, isFirst = false) {
        if (!isFirst && !(frame->m_drawingFlags & CSimpleFrame::CLIP_CHILDREN)) {
            continue;
        }

        const CRect& rect = frame->m_rect;
        const DrawnPlace place = frame->GetDrawnPlace();
        clip.isEmpty = !(frame->m_layoutFlags & CLayoutFrame::LayoutFlags::LAYOUT_RECT_VALID) || !(rect.minX < rect.maxX) || !(rect.minY < rect.maxY);

        if (place.IsUpright()) {
            clip.rect = clip.rect & place.OfUpright(rect);
        } else if (place == turnedPlace) {
            turnedRect = turnedRect & rect;
        } else {
            addTurned();
            turnedPlace = place;
            turnedRect = rect;
        }
    }

    if (!turnedPlace.IsAtRest() && (!(turnedRect.minX < turnedRect.maxX) || !(turnedRect.minY < turnedRect.maxY))) {
        clip.isEmpty = true;
    }

    addTurned();
    clip.isEmpty |= !(clip.rect.minX < clip.rect.maxX) || !(clip.rect.minY < clip.rect.maxY);

    // The texts are cut by the rectangles alone.
    if (clip.isEmpty) {
        clip.rect = { 0.0f, 0.0f, 0.0f, 0.0f };
        clip.turned.clear();
        clip.turnedEdges.clear();
    }
}

void SpecialBatch::MeasureClips() {
    this->m_textPlaces.resize(this->m_clips.size());

    for (std::size_t i = 0; i < this->m_clips.size(); i++) {
        Clip& clip = this->m_clips[i];
        GxuStringPlace& texts = this->m_textPlaces[i];
        clip.place = clip.placer ? clip.placer->GetDrawnPlace() : DrawnPlace();
        clip.isPlaced = !clip.place.IsAtRest();
        clip.turned.clear();
        clip.turnedEdges.clear();

        if (CSimpleFrame::s_placedFrames || !clip.frame) {
            MeasurePlaced(clip);
        } else {
            clip.isEmpty = !clip.frame->GetClipRect(clip.rect);
        }

        // In a ScrollFrame the projection moves the shapes less than outside: a second cut could take one more line of pixels.
        clip.isScissored = clip.frame && ScissorScope::IsWithin(clip.frame);

        if (clip.isScissored) {
            constexpr float FAR_AWAY = 100.0f;
            clip.screenRect = { -FAR_AWAY, -FAR_AWAY, FAR_AWAY, FAR_AWAY };
        } else {
            clip.screenRect = OnScreen(clip.rect);
        }

        texts.clip = clip.screenRect;
        texts.turnedClips.clear();

        if (!clip.isScissored) {
            for (std::size_t turned = 0; turned < clip.turned.size(); turned++) {
                std::array<C2Vector, 4>& corners = texts.turnedClips.emplace_back(clip.turned[turned]);
                CRect around = { corners[0].y, corners[0].x, corners[0].y, corners[0].x };

                for (C2Vector& corner : corners) {
                    around = { std::min(around.minY, corner.y), std::min(around.minX, corner.x), std::max(around.maxY, corner.y), std::max(around.maxX, corner.x) };
                    const CRect onScreen = OnScreen({ corner.y, corner.x, corner.y, corner.x });
                    corner = C2Vector(onScreen.minX, onScreen.minY);
                }

                clip.screenRect = clip.screenRect & OnScreen(around);
            }
        }

        // A turned cut can leave no upright letter whole, so it goes the way of the placed ones.
        texts.isPlaced = clip.isPlaced || !texts.turnedClips.empty();

        if (texts.isPlaced) {
            const float width = NDCToDDCWidth(1.0f);
            const float height = NDCToDDCHeight(1.0f);
            texts.right = C2Vector(clip.place.right.x, clip.place.right.y * width / height);
            texts.up = C2Vector(clip.place.up.x * height / width, clip.place.up.y);
            texts.origin = C2Vector(clip.place.origin.x / width, clip.place.origin.y / height);

            // At rest the letters are on whole pixels: moved by whole ones they stay there.
            if (clip.isOnPixels && clip.place == DrawnPlace({ 1.0f, 0.0f }, { 0.0f, 1.0f }, clip.place.origin)) {
                texts.origin.x = std::round(texts.origin.x * static_cast<float>(g_widthPixels)) / static_cast<float>(g_widthPixels);
                texts.origin.y = std::round(texts.origin.y * static_cast<float>(g_heightPixels)) / static_cast<float>(g_heightPixels);
            }
        }
    }
}

const DrawnPlace& SpecialBatch::PlaceOf(const CSimpleBatchedMesh& mesh) const {
    static const DrawnPlace s_atRest;
    return mesh.m_clip ? this->m_clips[mesh.m_clip - 1].place : s_atRest;
}

void SpecialBatch::AddShape(const CSimpleBatchedMesh& mesh) const {
    if (mesh.m_shaped && mesh.m_shaped->m_shape) {
        CSimpleBatchedMesh laid = mesh;
        mesh.m_shaped->m_shape->Lay(*mesh.m_shaped, laid);
        this->AddLaid(laid, s_plain);
    } else {
        this->AddLaid(mesh, s_plain);
    }
}

bool SpecialBatch::AddLook(const CSimpleBatchedMesh& mesh) const {
    const int32_t blend = LookOf(mesh).blend;

    if ((blend != GxBlend_Alpha && blend != GxBlend_Add) || !ReadyRenderer()) {
        return false;
    }

    CSimpleTexture& texture = *mesh.m_shaped;
    float pixels = 0.0f;

    if (texture.m_shape->Effect().sharp > 0.0f) {
        CRect window;
        g_theGxDevicePtr->CapsWindowSize(window);
        const CRect one = OnScreen({ 0.0f, 0.0f, 1.0f, 1.0f });
        pixels = (one.maxX - one.minX) * (window.maxX - window.minX);
    }

    if (!s_look.Read(texture, pixels, this->PlaceOf(mesh))) {
        return false;
    }

    CSimpleBatchedMesh laid = mesh;

    if (s_look.isWhole) {
        texture.m_shape->LayWhole(texture, laid);
    } else {
        texture.m_shape->Lay(texture, laid);
    }

    const std::span used(s_looked.data(), s_lookedCount);
    auto looked = std::ranges::find_if(used, [&laid](const LookedDraw& draw) { return draw.IsFor(s_look) && draw.HasRoom(laid); });
    const auto place = static_cast<std::size_t>(looked - used.begin());

    if (place == s_lookedCount) {
        if (s_lookedCount == s_looked.size()) {
            s_looked.emplace_back();
        }

        s_looked[place].look = s_look;
        s_lookedCount++;
    }

    s_looked[place].meshes.push_back(&mesh);
    this->AddLaid(laid, s_looked[place]);
    return true;
}

void SpecialBatch::AddStock(const CSimpleBatchedMesh& mesh) const {
    constexpr float NEARER_TO_GREY = 0.5f;
    const CGxShader* const grey = CSimpleTexture::GetImageModePixelShader(ImageMode_Desaturate);

    if (grey && grey != mesh.m_shader && mesh.m_shaped->m_shape->Effect().grey >= NEARER_TO_GREY) {
        // Its program is not the one of those beside it.
        s_greyed.push_back(&mesh);
    } else {
        this->AddShape(mesh);
    }
}

void SpecialBatch::DrawGreyed() const {
    if (s_greyed.empty()) {
        return;
    }

    CSimpleBatchedMesh inGrey;

    for (const CSimpleBatchedMesh* mesh : s_greyed) {
        inGrey = *mesh;
        inGrey.m_shader = CSimpleTexture::GetImageModePixelShader(ImageMode_Desaturate);
        this->AddShape(inGrey);
    }

    DrawShapes(inGrey);
    s_greyed.clear();
}

void SpecialBatch::DrawAdded(const CSimpleBatchedMesh& like) const {
    DrawShapes(like);
    this->DrawGreyed();

    if (!s_lookedCount) {
        return;
    }

    s_refused.clear();

    for (LookedDraw& looked : std::span(s_looked.data(), s_lookedCount)) {
        if (!looked.indices.empty() && !DrawLooked(looked)) {
            s_refused.insert(s_refused.end(), looked.meshes.begin(), looked.meshes.end());
        }

        looked.vertices.clear();
        looked.indices.clear();
        looked.meshes.clear();
    }

    s_lookedCount = 0;

    for (const CSimpleBatchedMesh* mesh : s_refused) {
        this->AddStock(*mesh);
    }

    DrawShapes(like);
    this->DrawGreyed();
}

template <typename Corners>
void SpecialBatch::AddLaid(const CSimpleBatchedMesh& mesh, Corners& corners) const {
    PlacedMesh placed = { mesh, { mesh.m_position, mesh.m_positionCount } };
    const bool isOnPixels = mesh.m_shaped && (mesh.m_shaped->m_look & CSimpleRegion::WHOLE_PIXELS);

    if (isOnPixels) {
        this->SettleOnPixels(mesh);
        placed.places = s_places;
    }

    if (!mesh.m_clip) {
        AddWhole(placed, corners);
        return;
    }

    const Clip& clip = this->m_clips[mesh.m_clip - 1];

    if (clip.isEmpty) {
        return;
    }

    if (clip.isPlaced && !isOnPixels) {
        s_places.resize(mesh.m_positionCount);
        std::ranges::transform(placed.places, s_places.begin(), [&clip](const C3Vector& place) { return clip.place.Of(place); });
        placed.places = s_places;
    }

    if (!clip.frame) {
        AddWhole(placed, corners);
        return;
    }

    const ShapeCut::Edges edges = ShapeCut::EdgesOf(clip.rect);
    s_cuts.clear();

    // False when nothing of it is left.
    const auto addCut = [&placed](const ShapeCut::Edges& cut) {
        const ShapeCut::Side side = ShapeCut::Compare(cut, placed.places);

        if (side == ShapeCut::Side::Across) {
            s_cuts.push_back(&cut);
        }

        return side != ShapeCut::Side::Outside;
    };

    // In a ScrollFrame that is cut itself nothing more is, as with the texts.
    if (!addCut(edges) || (!clip.isScissored && !std::ranges::all_of(clip.turnedEdges, addCut))) {
        return;
    }

    if (s_cuts.empty() || clip.isScissored) {
        AddWhole(placed, corners);
    } else {
        AddCut(placed, s_cuts, corners);
    }
}

void SpecialBatch::SettleOnPixels(const CSimpleBatchedMesh& mesh) const {
    const DrawnPlace& place = this->PlaceOf(mesh);
    const auto put = [&place](const C3Vector& corner) { return place.Of(corner); };
    std::array<C3Vector, 3> corners = TextureShape::CornersOf(*mesh.m_shaped);
    std::ranges::transform(corners, corners.begin(), put);
    s_places.resize(mesh.m_positionCount);
    std::ranges::transform(std::span(mesh.m_position, mesh.m_positionCount), s_places.begin(), put);

    if (!s_pixels) {
        s_pixels.emplace();
    }

    // Moved corners make no upright rectangle, and what settles a thin one would throw them far away.
    if (s_pixels->IsUsable() && !(mesh.m_shaped->m_shape && mesh.m_shaped->m_shape->HasMovedCorners(*mesh.m_shaped))) {
        s_pixels->Settle(corners, s_places);
    }
}

void SpecialBatch::DrawCallbacks(CRenderBatch& batch) const {
    for (RENDERCALLBACKNODE* node = batch.m_callbacks.Head(); !TSList<RENDERCALLBACKNODE, TSGetLink<RENDERCALLBACKNODE> >::IsEnd(node); node = node->RawNext()) {
        if (!node->m_clip) {
            node->m_callback(node->param);
            continue;
        }

        const Clip& clip = this->m_clips[node->m_clip - 1];

        if (!clip.frame) {
            node->m_callback(node->param);
            continue;
        }

        if (clip.isEmpty) {
            continue;
        }

        const ScissorScope scope(clip.frame, clip.screenRect);

        if (scope.HasPixels()) {
            node->m_callback(node->param);
        }
    }
}

void SpecialBatch::Draw(CRenderBatch& batch) {
    s_pixels.reset();
    this->MeasureClips();

    for (CSimpleFontString* string : this->m_faded) {
        string->FadeLetters();
    }

    // The texts of sub-level 0 are in the batch itself, as those of the stock interface.
    std::vector<Texts> texts = this->m_texts;

    if (batch.m_stringbatch) {
        texts.insert(std::ranges::lower_bound(texts, 0, {}, &Texts::subLevel), { 0, batch.m_stringbatch });
    }

    auto nextTexts = texts.cbegin();
    const CSimpleBatchedMesh* last = nullptr;
    bool isDrawingShapes = false;

    const auto endShapes = [&]() {
        if (isDrawingShapes) {
            this->DrawAdded(*last);
            g_theGxDevicePtr->RsPop();
            isDrawingShapes = false;
            last = nullptr;
        }
    };

    for (const CSimpleBatchedMesh& mesh : std::span(batch.m_texturelist.Ptr(), batch.m_texturelist.Count())) {
        STORM_ASSERT(mesh.m_indices);

        if (!mesh.m_indices) {
            continue;
        }

        for (; nextTexts != texts.cend() && nextTexts->subLevel < mesh.m_subLevel; ++nextTexts) {
            endShapes();
            GxuFontRenderBatch(nextTexts->batch, this->m_textPlaces);
        }

        if (!isDrawingShapes) {
            CSimpleRender::BeginShapes();
            isDrawingShapes = true;
        }

        // Those of another program are drawn after the plain ones added with them: they cannot wait for the next sub-level.
        const bool isWaiting = s_lookedCount || !s_greyed.empty();

        if (last && (!CSimpleRender::s_mergeEnable || LookOf(*last) != LookOf(mesh) || (isWaiting && last->m_subLevel != mesh.m_subLevel))) {
            this->DrawAdded(*last);
        }

        last = &mesh;

        if (mesh.m_shaped && mesh.m_shaped->m_shape && mesh.m_shaped->m_shape->HasLook(*mesh.m_shaped)) {
            if (!this->AddLook(mesh)) {
                this->AddStock(mesh);
            }
        } else {
            this->AddShape(mesh);
        }
    }

    endShapes();

    for (; nextTexts != texts.cend(); ++nextTexts) {
        GxuFontRenderBatch(nextTexts->batch, this->m_textPlaces);
    }

    this->DrawCallbacks(batch);
}
