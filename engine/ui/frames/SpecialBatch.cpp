#include "engine/ui/frames/SpecialBatch.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <span>
#include "engine/graphics/device/CGxDevice.h"
#include "engine/graphics/device/Gx.h"
#include "engine/graphics/device/gpu-resources/CGxVertexPCT.h"
#include "engine/graphics/fonts/GxuFont.h"
#include "engine/graphics/textures/Texture.h"
#include "engine/math/CImVector.h"
#include "engine/storm/storm.h"
#include "engine/ui/frames/CRenderBatch.h"
#include "engine/ui/frames/CSimpleBatchedMesh.h"
#include "engine/ui/frames/CSimpleFrame.h"
#include "engine/ui/frames/CSimpleRender.h"
#include "engine/ui/frames/ShapeCut.h"
#include "engine/ui/regions/CSimpleTexture.h"
#include "engine/ui/regions/TextureShape.h"

namespace {
    constexpr std::size_t MOST_INDICES = 0x20000;
    constexpr std::size_t MOST_VERTICES = 0x10000;

    // What the next draw holds. Kept between two draws for its memory only.
    std::vector<CGxVertexPCT0> s_vertices;
    std::vector<uint16_t> s_indices;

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

    CGxVertexPCT0 VertexOf(const CSimpleBatchedMesh& mesh, uint32_t index) {
        CGxVertexPCT0 vertex;
        vertex.p = mesh.m_position[index];
        vertex.tc = mesh.m_texCoord[index];
        vertex.c = CImVector(0xFF, 0xFF, 0xFF, 0xFF);

        if (mesh.m_color) {
            vertex.c = mesh.m_color[(index * mesh.m_colorCount) >> 2];
            GxFormatColor(vertex.c);
        }

        if (mesh.m_onAtlas) {
            vertex.tc.x = mesh.m_atlasScale * vertex.tc.x + mesh.m_atlasOffset.x;
            vertex.tc.y = mesh.m_atlasScale * vertex.tc.y + mesh.m_atlasOffset.y;
        }

        return vertex;
    }

    ShapeCut::Corner CornerOf(const CGxVertexPCT0& vertex) {
        return { vertex.p, vertex.c, { vertex.tc } };
    }

    void DrawShapes(const CSimpleBatchedMesh& like);

    /** What comes next has to fit in the numbers of the indices. */
    void MakeRoom(const CSimpleBatchedMesh& mesh, std::size_t vertices, std::size_t indices) {
        if (s_vertices.size() + vertices >= MOST_VERTICES || s_indices.size() + indices >= MOST_INDICES) {
            DrawShapes(mesh);
        }
    }

    void AddWhole(const CSimpleBatchedMesh& mesh) {
        MakeRoom(mesh, mesh.m_positionCount, mesh.m_indexCount);
        const std::size_t first = s_vertices.size();

        for (uint32_t i = 0; i < mesh.m_positionCount; i++) {
            s_vertices.push_back(VertexOf(mesh, i));
        }

        for (uint32_t i = 0; i < mesh.m_indexCount; i++) {
            s_indices.push_back(static_cast<uint16_t>(first + mesh.m_indices[i]));
        }
    }

    void AddCut(const CSimpleBatchedMesh& mesh, const ShapeCut::Edges& edges) {
        for (uint32_t i = 0; i + 2 < mesh.m_indexCount; i += 3) {
            const std::array<ShapeCut::Corner, 3> triangle = {
                CornerOf(VertexOf(mesh, mesh.m_indices[i])),
                CornerOf(VertexOf(mesh, mesh.m_indices[i + 1])),
                CornerOf(VertexOf(mesh, mesh.m_indices[i + 2])),
            };
            const ShapeCut::Polygon kept = ShapeCut::CutTriangle(edges, triangle);
            MakeRoom(mesh, ShapeCut::MOST_CORNERS, 3 * (ShapeCut::MOST_CORNERS - 2));
            const std::size_t first = s_vertices.size();

            for (uint32_t corner = 0; corner < kept.count; corner++) {
                CGxVertexPCT0 vertex;
                vertex.p = kept.corners[corner].place;
                vertex.c = kept.corners[corner].color;
                vertex.tc = kept.corners[corner].coordinates[0];
                s_vertices.push_back(vertex);
            }

            for (uint32_t corner = 2; corner < kept.count; corner++) {
                s_indices.push_back(static_cast<uint16_t>(first));
                s_indices.push_back(static_cast<uint16_t>(first + corner - 1));
                s_indices.push_back(static_cast<uint16_t>(first + corner));
            }
        }
    }

    void DrawShapes(const CSimpleBatchedMesh& like) {
        if (s_indices.empty()) {
            return;
        }

        GxRsSet(GxRs_Texture0, TextureGetGxTex(like.m_texture, 1, nullptr));
        GxRsSet(GxRs_BlendingMode, LookOf(like).blend);
        GxRsDefault(GxRs_AlphaRef);
        GxRsSet(GxRs_PixelShader, like.m_shader);

        const auto vertexCount = static_cast<uint32_t>(s_vertices.size());
        const auto indexCount = static_cast<uint32_t>(s_indices.size());
        CGxBuf* vertexBuf = GxBufStream(GxPoolTarget_Vertex, sizeof(CGxVertexPCT0), vertexCount);
        CGxBuf* indexBuf = GxBufStream(GxPoolTarget_Index, sizeof(uint16_t), indexCount);
        std::memcpy(GxBufLock(vertexBuf), s_vertices.data(), sizeof(CGxVertexPCT0) * vertexCount);
        std::memcpy(GxBufLock(indexBuf), s_indices.data(), sizeof(uint16_t) * indexCount);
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

        s_vertices.clear();
        s_indices.clear();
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

uint32_t SpecialBatch::AddClip(CSimpleFrame* frame) {
    const auto found = std::ranges::find(this->m_clips, frame, &Clip::frame);

    if (found != this->m_clips.end()) {
        return static_cast<uint32_t>(found - this->m_clips.begin()) + 1;
    }

    this->m_clips.push_back({ frame, {}, {}, true, false });
    return static_cast<uint32_t>(this->m_clips.size());
}

CGxStringBatch* SpecialBatch::TextsOf(int32_t subLevel) {
    const auto place = std::ranges::lower_bound(this->m_texts, subLevel, {}, &Texts::subLevel);

    if (place != this->m_texts.end() && place->subLevel == subLevel) {
        return place->batch;
    }

    return this->m_texts.insert(place, { subLevel, GxuFontCreateBatch(false, false) })->batch;
}

void SpecialBatch::MeasureClips() {
    this->m_screenRects.clear();

    for (Clip& clip : this->m_clips) {
        clip.isEmpty = !clip.frame->GetClipRect(clip.rect);

        // In a ScrollFrame the projection moves the shapes less than outside: a second cut could take one more line of pixels.
        clip.isScissored = ScissorScope::IsWithin(clip.frame);

        if (clip.isScissored) {
            constexpr float FAR_AWAY = 100.0f;
            clip.screenRect = { -FAR_AWAY, -FAR_AWAY, FAR_AWAY, FAR_AWAY };
        } else {
            clip.screenRect = OnScreen(clip.rect);
        }

        this->m_screenRects.push_back(clip.screenRect);
    }
}

void SpecialBatch::AddShape(const CSimpleBatchedMesh& mesh) const {
    if (mesh.m_shaped && mesh.m_shaped->m_shape) {
        CSimpleBatchedMesh laid = mesh;
        mesh.m_shaped->m_shape->Lay(*mesh.m_shaped, laid);
        this->AddLaid(laid);
    } else {
        this->AddLaid(mesh);
    }
}

void SpecialBatch::AddLaid(const CSimpleBatchedMesh& mesh) const {
    if (!mesh.m_clip) {
        AddWhole(mesh);
        return;
    }

    const Clip& clip = this->m_clips[mesh.m_clip - 1];

    if (clip.isEmpty) {
        return;
    }

    const ShapeCut::Edges edges = ShapeCut::EdgesOf(clip.rect);

    switch (ShapeCut::Compare(edges, { mesh.m_position, mesh.m_positionCount })) {
        case ShapeCut::Side::Inside:
            AddWhole(mesh);
            break;
        case ShapeCut::Side::Outside:
            break;
        case ShapeCut::Side::Across:
            if (clip.isScissored) {
                AddWhole(mesh);
            } else {
                AddCut(mesh, edges);
            }

            break;
    }
}

void SpecialBatch::DrawCallbacks(CRenderBatch& batch) const {
    for (RENDERCALLBACKNODE* node = batch.m_callbacks.Head(); !TSList<RENDERCALLBACKNODE, TSGetLink<RENDERCALLBACKNODE> >::IsEnd(node); node = node->RawNext()) {
        if (!node->m_clip) {
            node->m_callback(node->param);
            continue;
        }

        const Clip& clip = this->m_clips[node->m_clip - 1];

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
    this->MeasureClips();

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
            DrawShapes(*last);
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
            GxuFontRenderBatch(nextTexts->batch, this->m_screenRects);
        }

        if (!isDrawingShapes) {
            CSimpleRender::BeginShapes();
            isDrawingShapes = true;
        }

        if (last && (!CSimpleRender::s_mergeEnable || LookOf(*last) != LookOf(mesh))) {
            DrawShapes(*last);
        }

        last = &mesh;
        this->AddShape(mesh);
    }

    endShapes();

    for (; nextTexts != texts.cend(); ++nextTexts) {
        GxuFontRenderBatch(nextTexts->batch, this->m_screenRects);
    }

    this->DrawCallbacks(batch);
}
