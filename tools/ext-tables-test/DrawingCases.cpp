// The table "drawing": frames, textures and shapes of the client itself, on a graphics device that keeps what it is given
// to draw.
#include <windows.h>
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <random>
#include <span>
#include <string>
#include <thread>
#include <vector>
#include "engine/base/Coordinate.h"
#include "engine/blizzard-core/files/SFile2-Core.h"
#include "engine/graphics/device/InterfaceRenderer.h"
#include "engine/graphics/device/gpu-resources/CGxBuf.h"
#include "engine/graphics/device/gpu-resources/CGxPool.h"
#include "engine/graphics/device/gpu-resources/CGxShader.h"
#include "engine/graphics/device/gpu-resources/CGxTex.h"
#include "engine/graphics/device/gpu-resources/CGxVertexPCT.h"
#include "engine/ui/animations/AnimatedLook.h"
#include "engine/ui/frames/CFrameStrataNode.h"
#include "engine/ui/frames/CSimpleFrame.h"
#include "engine/ui/frames/CSimpleRender.h"
#include "engine/ui/frames/CSimpleTop.h"
#include "engine/ui/frames/PackLevels.h"
#include "engine/ui/frames/ShapeCut.h"
#include "engine/ui/frames/SimpleFrameScript.h"
#include "engine/ui/script/FrameScript.h"
#include "engine/ui/regions/CSimpleTexture.h"
#include "engine/ui/regions/TextureShape.h"
#include "engine/ui/widgets/CSimpleHTML.h"
#include "engine/ui/widgets/CSimpleMessageScrollFrame.h"
#include "engine/ui/widgets/CSimpleModel.h"
#include "engine/ui/xml/FrameXML.h"
#include "engine/graphics/textures/Texture.h"
#include "engine/graphics/fonts/GxuFont.h"
#include "engine/graphics/fonts/GxuFontFont.h"
#include "engine/graphics/fonts/GxuFontString.h"
#include "engine/graphics/fonts/TextBlock.h"
#include "engine/models/M2Model.h"
#include "engine/platform/TimeManager.h"
#include "game/ecs/Ecs.h"
#include "game/ui/action-bars/Cooldown.h"
#include "tools/ext-tables-test/Checks.h"
#include "tools/ext-tables-test/Scripts.h"
#include "tools/ext-tables-test/SilentDevice.h"

static const ext_drawing_api& s_drawing = ExtensionTables::g_drawing;

namespace {

struct Kept {
    std::vector<CGxVertexPCT0> corners;
    /// Three for each triangle.
    std::vector<uint16_t> triangles;
    uint32_t indices;
    bool isCut;
    CRect scissor;
    CGxShader* shader = nullptr;
    /// Of the newer program: what it was given, one corner for each of those above.
    std::vector<InterfaceVertex> vertices;
    InterfaceDraw looked;
};

/// The newer program: it draws what it is told to, and keeps it between the plain draws.
struct KeepingRenderer : InterfaceRenderer {
    explicit KeepingRenderer(std::vector<Kept>& draws) : m_draws(draws) {}

    bool HasPrograms() override {
        this->m_asked++;
        return this->m_hasPrograms;
    }

    bool CanDraw(const InterfaceDraw&) override { return this->m_hasPrograms; }

    bool Draw(const InterfaceDraw& draw) override {
        this->m_tries++;

        if (!this->m_hasPrograms || !this->m_left) {
            return false;
        }

        this->m_left--;
        // Nothing that is no number may reach the card.
        const auto areNumbers = [](const auto&... values) { return (std::isfinite(values) && ...); };
        const ModernPrograms::InterfaceLook& look = draw.look;
        CHECK(areNumbers(look.grey, look.sharp, look.from, look.to, look.softEnds, look.swept.left, look.swept.top, look.swept.right, look.swept.bottom, look.soft.left, look.soft.top, look.soft.right, look.soft.bottom));
        CHECK(std::ranges::all_of(draw.vertices, [&](const InterfaceVertex& vertex) {
            return areNumbers(vertex.place.x, vertex.place.y) && std::ranges::all_of(vertex.coordinates, [&](const C2Vector& on) { return areNumbers(on.x, on.y); });
        }));
        Kept kept;
        kept.vertices.assign(draw.vertices.begin(), draw.vertices.end());
        kept.triangles.assign(draw.indices.begin(), draw.indices.end());
        kept.indices = static_cast<uint32_t>(draw.indices.size());
        kept.isCut = false;
        kept.looked = draw;

        for (const InterfaceVertex& vertex : draw.vertices) {
            CGxVertexPCT0 corner;
            corner.p = vertex.place;
            corner.c = vertex.colour;
            corner.tc = vertex.coordinates[0];
            kept.corners.push_back(corner);
        }

        this->m_draws.push_back(std::move(kept));
        return true;
    }

    bool m_hasPrograms = false;
    /// How many more draws it has room for.
    int m_left = 1000;
    int m_asked = 0;
    int m_tries = 0;

    private:
    std::vector<Kept>& m_draws;
};

/// Keeps the corners of each draw, and the pixels it may write.
struct KeepingDevice : SilentDevice {
    using Kept = ::Kept;

    std::vector<char> m_locked[2];
    std::vector<Kept> m_draws;
    KeepingRenderer m_renderer{ m_draws };

    InterfaceRenderer* Interface() override { return &this->m_renderer; }

    KeepingDevice() {
        // Without it no render state is kept.
        this->m_context = 1;
        this->DeviceCreatePools();
        this->DeviceCreateStreamBufs();
    }

    /// The viewport at each time the depth is cleared: a model does it where it is going to be drawn.
    std::vector<CBoundingBox> m_cleared;

    void SceneClear(uint32_t mask, CImVector color) override {
        this->m_cleared.push_back(this->m_viewport);
        CGxDevice::SceneClear(mask, color);
    }

    char* BufLock(CGxBuf* buf) override {
        CGxDevice::BufLock(buf);
        std::vector<char>& bytes = this->m_locked[buf->m_pool->m_target];
        bytes.resize(std::max<size_t>(buf->m_size, 64));
        return bytes.data();
    }

    void Draw(CGxBatch* batch, int32_t) override {
        Kept kept;
        kept.corners.resize(batch->m_maxIndex + 1);
        kept.indices = batch->m_count;
        kept.isCut = this->m_appRenderStates[GxRs_ScissorTest].mValue.m_data.i[0] != 0;
        kept.scissor = this->m_scissorRect;
        kept.shader = static_cast<CGxShader*>(this->m_appRenderStates[GxRs_PixelShader].mValue.m_data.p);
        std::span<const char> bytes = this->m_locked[GxPoolTarget_Vertex];

        for (CGxVertexPCT0& corner : kept.corners) {
            if (bytes.size() < sizeof(CornerValues)) {
                break;
            }

            std::array<char, sizeof(CornerValues)> own;
            std::ranges::copy(bytes.first<sizeof(CornerValues)>(), own.begin());
            const auto values = std::bit_cast<CornerValues>(own);
            corner.p = C3Vector(values.place[0], values.place[1], values.place[2]);
            corner.c = CImVector(values.color[0], values.color[1], values.color[2], values.color[3]);
            corner.tc = C2Vector(values.coordinates[0], values.coordinates[1]);
            bytes = bytes.subspan(sizeof(CornerValues));
        }

        std::span<const char> numbers = this->m_locked[GxPoolTarget_Index];

        for (uint32_t i = 0; i < batch->m_count && numbers.size() >= 2; i++) {
            kept.triangles.push_back(std::bit_cast<uint16_t>(std::array{ numbers[0], numbers[1] }));
            numbers = numbers.subspan(2);
        }

        this->m_draws.push_back(std::move(kept));
    }

    private:
    /// A corner as it lies in the buffer.
    struct CornerValues {
        std::array<float, 3> place;
        std::array<uint8_t, 4> color;
        std::array<float, 2> coordinates;
    };

    static_assert(sizeof(CornerValues) == sizeof(CGxVertexPCT0));
};

/// The interface of the client on that device, from its first frame to its end.
class Interface {
    public:
    Interface() : m_found(g_theGxDevicePtr), m_device(new KeepingDevice()) {
        g_theGxDevicePtr = m_device;
        // As the client does by default: shapes with the same look go in one draw.
        CSimpleRender::s_mergeEnable = 1;
        m_top = new (__FILE__, __LINE__) CSimpleTop();
        RegisterSimpleFrameScriptMethods();
        FrameXML_RegisterDefault();
        FrameScript_RegisterFunction("ClientTaint", ClientTaint);
        Run(R"(ERRS, ERR = nil, nil
            DRoot = CreateFrame('Frame', 'DRoot')
            DRoot:SetPoint('BOTTOMLEFT', 0, 0)
            DRoot:SetWidth(500) DRoot:SetHeight(500)
            function DFrame(name, parent, x, y, w, h)
                local frame = CreateFrame('Frame', name, parent)
                frame:SetPoint('BOTTOMLEFT', DRoot, 'BOTTOMLEFT', x, y)
                frame:SetWidth(w) frame:SetHeight(h)
                return frame
            end
            function DTexture(name, frame, mark, layer)
                local texture = frame:CreateTexture(name, layer or 'ARTWORK')
                texture:SetTexture(1, 1, 1, 1)
                texture:SetAllPoints(frame)
                texture:SetVertexColor(1, mark / 255, 1)
                return texture
            end)");
    }

    Interface(const Interface&) = delete;
    Interface& operator=(const Interface&) = delete;

    ~Interface() {
        CHECK(Number("ERRS") == -12345);

        if (Number("ERRS") != -12345) {
            printf("    %s\n", String("ERR").c_str());
        }

        delete m_top;
        FrameXML_FreeHashNodes();
        FrameXML_ClearFactories();
        g_theGxDevicePtr = m_found;
    }

    /// One frame of the client: the update, then the draws.
    const std::vector<KeepingDevice::Kept>& Frame(float elapsed = 0.01f) {
        m_top->OnLayerUpdate(elapsed);
        m_device->m_draws.clear();
        m_device->m_cleared.clear();
        m_top->OnLayerRender();
        return m_device->m_draws;
    }

    /// The corners of the shapes with a mark, the green of their colour, over all the draws.
    std::vector<CGxVertexPCT0> Marked(int mark) {
        std::vector<CGxVertexPCT0> corners;

        for (const KeepingDevice::Kept& kept : m_device->m_draws) {
            std::ranges::copy_if(kept.corners, std::back_inserter(corners), [mark](const CGxVertexPCT0& corner) { return corner.c.g == mark; });
        }

        return corners;
    }

    /// What the shapes with a mark show at a point given in the units of the scripts.
    struct Seen {
        /// How many of them are there: a second one is an overlap, none is a gap.
        int count = 0;
        C2Vector coordinate;
        CImVector color;
        /// The place on the first mask.
        C2Vector onMask;
    };

    Seen At(int mark, float x, float y) {
        const CRect& root = Object("DRoot")->m_rect;
        const float unit = (root.maxX - root.minX) / 500.0f;
        const double pointX = root.minX + x * unit;
        const double pointY = root.minY + y * unit;
        Seen seen;

        for (const KeepingDevice::Kept& kept : m_device->m_draws) {
            for (size_t i = 0; i + 2 < kept.triangles.size(); i += 3) {
                const std::array corners = { &kept.corners[kept.triangles[i]], &kept.corners[kept.triangles[i + 1]], &kept.corners[kept.triangles[i + 2]] };

                if (corners[0]->c.g != mark) {
                    continue;
                }

                // Twice the areas the point makes with each side: all of one sign inside.
                std::array<double, 3> parts;
                double whole = 0.0;

                for (int side = 0; side < 3; side++) {
                    const C3Vector& from = corners[(side + 1) % 3]->p;
                    const C3Vector& to = corners[(side + 2) % 3]->p;
                    parts[side] = (from.x - pointX) * (to.y - pointY) - (to.x - pointX) * (from.y - pointY);
                    whole += parts[side];
                }

                if (whole == 0.0 || std::ranges::any_of(parts, [whole](double part) { return part / whole < 0.0; })) {
                    continue;
                }

                std::array<double, 4> values = {};
                std::array<double, 2> onMask = {};

                for (int corner = 0; corner < 3; corner++) {
                    const double part = parts[corner] / whole;

                    if (!kept.vertices.empty()) {
                        const C2Vector& place = kept.vertices[kept.triangles[i + corner]].coordinates[1];
                        onMask[0] += part * place.x;
                        onMask[1] += part * place.y;
                    }

                    values[0] += part * corners[corner]->tc.x;
                    values[1] += part * corners[corner]->tc.y;
                    values[2] += part * std::max(corners[corner]->c.r, corners[corner]->c.b);
                    values[3] += part * corners[corner]->c.a;
                }

                seen.count++;
                seen.coordinate = C2Vector(static_cast<float>(values[0]), static_cast<float>(values[1]));
                seen.color = CImVector(0, 0, static_cast<uint8_t>(std::lround(values[2])), static_cast<uint8_t>(std::lround(values[3])));
                seen.onMask = C2Vector(static_cast<float>(onMask[0]), static_cast<float>(onMask[1]));
            }
        }

        return seen;
    }

    /// The marks in the order they are drawn, once for each run.
    std::vector<int> Order() {
        std::vector<int> marks;

        for (const KeepingDevice::Kept& kept : m_device->m_draws) {
            for (const CGxVertexPCT0& corner : kept.corners) {
                if (marks.empty() || marks.back() != corner.c.g) {
                    marks.push_back(corner.c.g);
                }
            }
        }

        return marks;
    }

    /// The frame under a point given in the units of the scripts, once the client has looked again.
    std::string Under(float x, float y) {
        const CSimpleFrame* root = Object("DRoot");
        const float unit = (root->m_rect.maxX - root->m_rect.minX) / 500.0f;
        DDCToNDC(root->m_rect.minX + x * unit, root->m_rect.minY + y * unit, &m_top->m_mousePosition.x, &m_top->m_mousePosition.y);
        m_top->m_checkFocus = 1;
        m_top->OnLayerUpdate(0.01f);
        return m_top->m_mouseFocus ? m_top->m_mouseFocus->GetName() : "none";
    }

    static CSimpleFrame* Object(const char* name) {
        FrameScript_Object* object = ExtensionTables::WidgetObject(WidgetOfGlobal(name));
        return object && object->IsA(CSimpleFrame::GetObjectType()) ? static_cast<CSimpleFrame*>(static_cast<CScriptObject*>(object)) : nullptr;
    }

    KeepingRenderer& Renderer() { return m_device->m_renderer; }

    const KeepingDevice& Device() const { return *m_device; }

    CSimpleTop* m_top;

    private:
    CGxDevice* m_found;
    KeepingDevice* m_device;
};

int Clip(const char* name, uint32_t flags) {
    return s_drawing.set_clip(WidgetOfGlobal(name), flags);
}

int Level(const char* name, int32_t level, uint32_t flags = 0) {
    return s_drawing.set_level(WidgetOfGlobal(name), level, flags);
}

int SubLevel(const char* name, int32_t number) {
    return s_drawing.set_sub_level(WidgetOfGlobal(name), number);
}

int LevelOf(const char* name) {
    return Interface::Object(name)->m_level;
}

/// Two pixels of border on each side of a file of 8 by 8, five units for a pixel.
constexpr ext_drawing_picture WHOLE = { sizeof(ext_drawing_picture), 0, 0.0f, 0.0f, 1.0f, 1.0f, 2.0f, 2.0f, 2.0f, 2.0f, 5.0f, 0 };

CSimpleTexture* TextureOf(const char* name) {
    return ExtensionTables::WidgetTexture(WidgetOfGlobal(name));
}

int Picture(const char* name, const ext_drawing_picture& picture) {
    return s_drawing.set_picture(WidgetOfGlobal(name), &picture);
}

int Turn(const char* name, float turns, float x, float y) {
    return s_drawing.set_turn(WidgetOfGlobal(name), turns, x, y);
}

int Corners(const char* name, const std::array<float, 8>& offsets) {
    return s_drawing.set_corners(WidgetOfGlobal(name), offsets.data());
}

int Masks(const char* name, std::initializer_list<const char*> masks, uint32_t outsideX = EXT_MASK_NOTHING_SHOWS, uint32_t outsideY = EXT_MASK_NOTHING_SHOWS) {
    std::vector<ext_drawing_mask> list;

    for (const char* mask : masks) {
        list.push_back({ WidgetOfGlobal(mask), outsideX, outsideY });
    }

    return s_drawing.set_masks(WidgetOfGlobal(name), list.data(), static_cast<uint32_t>(list.size()));
}

/// The numbers of an effect, stock where nothing is said.
struct Asked {
    float grey = 0.0f;
    float sharp = 0.0f;
    float from = 0.0f;
    float to = 1.0f;
    float soft = 0.0f;
    float left = 0.0f;
    float top = 0.0f;
    float right = 0.0f;
    float bottom = 0.0f;
};

int Effect(const char* name, const Asked& asked) {
    const ext_drawing_effect effect = { sizeof(ext_drawing_effect), 0, asked.grey, asked.sharp, asked.from, asked.to, asked.soft, 0, asked.left, asked.top, asked.right, asked.bottom };
    return s_drawing.set_effect(WidgetOfGlobal(name), &effect);
}

bool IsNear(float a, float b) {
    return std::fabs(a - b) < 0.00002f;
}

CRect Bounds(const std::vector<CGxVertexPCT0>& corners) {
    CRect rect = { 1000.0f, 1000.0f, -1000.0f, -1000.0f };

    for (const CGxVertexPCT0& corner : corners) {
        rect.minX = std::min(rect.minX, corner.p.x);
        rect.maxX = std::max(rect.maxX, corner.p.x);
        rect.minY = std::min(rect.minY, corner.p.y);
        rect.maxY = std::max(rect.maxY, corner.p.y);
    }

    return rect;
}

/// The corners fill the rectangle of that part of the root frame, in the units of the scripts.
bool Fills(const std::vector<CGxVertexPCT0>& corners, float x, float y, float width, float height) {
    const CRect& root = Interface::Object("DRoot")->m_rect;
    const float unit = (root.maxX - root.minX) / 500.0f;
    const CRect rect = Bounds(corners);
    const bool good = !corners.empty() && IsNear(rect.minX, root.minX + x * unit) && IsNear(rect.minY, root.minY + y * unit) && IsNear(rect.maxX, root.minX + (x + width) * unit) && IsNear(rect.maxY, root.minY + (y + height) * unit);

    if (!good) {
        printf("    %zu corners, x %.2f to %.2f, y %.2f to %.2f\n", corners.size(), (rect.minX - root.minX) / unit, (rect.maxX - root.minX) / unit, (rect.minY - root.minY) / unit, (rect.maxY - root.minY) / unit);
    }

    return good;
}

void AnswerCases() {
    Case("drawing: the table, the newer program, and every answer");
    Interface ui;
    CHECK(s_drawing.struct_size == 136 && s_drawing.version == 1);
    // The renderer is what knows, at each call.
    CHECK(s_drawing.can() == 0);
    ui.Renderer().m_hasPrograms = true;
    CHECK(s_drawing.can() == EXT_DRAWING_CAN_PROGRAM && ui.Renderer().m_asked == 2);

    Run("DFrame('DOne', DRoot, 0, 0, 100, 100); DTexture('DOneT', DOne, 1); DOne:CreateFontString('DOneS'); DOne:CreateAnimationGroup('DOneG')");
    const uint64_t frame = WidgetOfGlobal("DOne");
    const uint64_t texture = WidgetOfGlobal("DOneT");
    const uint64_t text = WidgetOfGlobal("DOneS");
    const uint64_t group = WidgetOfGlobal("DOneG");
    CHECK(frame && texture && text && group);

    for (uint32_t flags = 0; flags <= 7; flags++) {
        CHECK(s_drawing.set_clip(frame, flags) == 1 && Interface::Object("DOne")->m_drawingFlags == flags && CSimpleFrame::s_clippingFrames == ((flags & 3) != 0));
    }

    CHECK(s_drawing.set_clip(frame, 8) == 0 && s_drawing.set_clip(frame, 0x80000001) == 0 && Interface::Object("DOne")->m_drawingFlags == 7);
    CHECK(s_drawing.set_clip(frame, 0) == 1 && s_drawing.set_clip(frame, 0) == 1 && !CSimpleFrame::s_clippingFrames);
    CHECK(s_drawing.set_level(frame, 0, 0) == 1 && s_drawing.set_level(frame, 10000, 3) == 1 && LevelOf("DOne") == 10000);
    CHECK(s_drawing.set_level(frame, -1, 0) == 0 && s_drawing.set_level(frame, 10001, 0) == 0 && s_drawing.set_level(frame, 5, 8) == 0 && LevelOf("DOne") == 10000 && s_drawing.set_level(frame, 5, 0) == 1);
    CHECK(s_drawing.set_level(frame, 5, EXT_LEVEL_KEEP) == 0 && s_drawing.set_level(frame, -1, EXT_LEVEL_KEEP) == 0 && s_drawing.set_level(frame, 0, EXT_LEVEL_KEEP | 8) == 0 && s_drawing.set_level(frame, 0, EXT_LEVEL_KEEP) == 1 && LevelOf("DOne") == 5);

    for (const uint64_t region : { texture, text }) {
        CHECK(s_drawing.set_sub_level(region, -128) == 1 && s_drawing.set_sub_level(region, 127) == 1 && s_drawing.set_sub_level(region, 0) == 1);
        CHECK(s_drawing.set_sub_level(region, -129) == 0 && s_drawing.set_sub_level(region, 128) == 0);
    }

    // Another kind, a number that never was one, and one that is over.
    for (const uint64_t other : { texture, text, group, uint64_t(0), uint64_t(1), uint64_t(0xFFFFFFFFFFFFFFFF) }) {
        CHECK(s_drawing.set_clip(other, 1) == 0 && s_drawing.set_clip(other, 0) == 0 && s_drawing.set_level(other, 1, 0) == 0);
    }

    CHECK(s_drawing.set_sub_level(frame, 1) == 0 && s_drawing.set_sub_level(group, 1) == 0 && s_drawing.set_sub_level(0, 1) == 0);

    // The whole of a file of 8 by 8 pixels, then one wrong value after the other.
    const ext_drawing_picture good = WHOLE;
    const auto answer = [&](const auto& change) {
        ext_drawing_picture picture = good;
        change(picture);
        return s_drawing.set_picture(texture, &picture);
    };
    CHECK(answer([](auto&) {}) == 1);
    CHECK(answer([](auto& p) { p.struct_size = 47; }) == 0 && answer([](auto& p) { p.struct_size = 200; }) == 1 && answer([](auto& p) { p.flags = 4; }) == 0 && answer([](auto& p) { p.flags = 3; }) == 1 && answer([](auto& p) { p.zero = 1; }) == 0);

    for (float ext_drawing_picture::* member : { &ext_drawing_picture::left, &ext_drawing_picture::top, &ext_drawing_picture::right, &ext_drawing_picture::bottom, &ext_drawing_picture::margin_left, &ext_drawing_picture::margin_top, &ext_drawing_picture::margin_right, &ext_drawing_picture::margin_bottom, &ext_drawing_picture::scale }) {
        for (const float value : { NAN, INFINITY, -INFINITY, -0.001f, 9.0f }) {
            CHECK(answer([&](auto& p) { p.*member = value; }) == (member == &ext_drawing_picture::scale && value == 9.0f));
        }
    }

    CHECK(answer([](auto& p) { p.scale = 0.0f; }) == 0 && answer([](auto& p) { p.right = p.left; }) == 0 && answer([](auto& p) { p.bottom = p.top; }) == 0);
    CHECK(answer([](auto& p) { std::swap(p.left, p.right); std::swap(p.top, p.bottom); }) == 1);
    CHECK(answer([](auto& p) { p.margin_left = p.margin_right = 4.0f; }) == 1 && answer([](auto& p) { p.margin_left = 4.0f; p.margin_right = 4.1f; }) == 0 && answer([](auto& p) { p.right = 0.5f; p.margin_left = 4.1f; }) == 0);
    CHECK(s_drawing.set_turn(texture, 0.3f, 0.5f, 0.5f) == 1 && s_drawing.set_turn(texture, -70.25f, -3.0f, 9.0f) == 1);
    CHECK(s_drawing.set_turn(texture, NAN, 0.0f, 0.0f) == 0 && s_drawing.set_turn(texture, 0.0f, INFINITY, 0.0f) == 0 && s_drawing.set_turn(texture, 0.0f, 0.0f, NAN) == 0);
    CHECK(s_drawing.set_picture(texture, nullptr) == 1 && s_drawing.set_picture(texture, nullptr) == 1 && s_drawing.set_turn(texture, 0.0f, 0.0f, 0.0f) == 1 && s_drawing.set_turn(texture, 5.0f, 0.0f, 0.0f) == 1);
    CHECK(!TextureOf("DOneT")->m_shape);

    // One wrong corner number after the other leaves the texture as it is; the farthest ones are taken, and none is the stock shape.
    std::array<float, 8> offsets = {};

    for (float& offset : offsets) {
        for (const float value : { NAN, INFINITY, -INFINITY, 10001.0f, -10001.0f }) {
            offset = value;
            CHECK(s_drawing.set_corners(texture, offsets.data()) == 0 && !TextureOf("DOneT")->m_shape);
        }

        offset = -10000.0f;
        CHECK(s_drawing.set_corners(texture, offsets.data()) == 1 && TextureOf("DOneT")->m_shape && s_drawing.set_corners(texture, nullptr) == 1 && !TextureOf("DOneT")->m_shape);
        offset = 0.0f;
    }

    CHECK(s_drawing.set_corners(texture, offsets.data()) == 1 && !TextureOf("DOneT")->m_shape);

    for (const uint64_t other : { frame, text, group, uint64_t(0), uint64_t(1), uint64_t(0xFFFFFFFFFFFFFFFF) }) {
        CHECK(s_drawing.set_corners(other, offsets.data()) == 0 && s_drawing.set_corners(other, nullptr) == 0);
        CHECK(s_drawing.set_picture(other, &good) == 0 && s_drawing.set_picture(other, nullptr) == 0 && s_drawing.set_turn(other, 0.5f, 0.0f, 0.0f) == 0 && s_drawing.set_turn(other, 0.0f, 0.0f, 0.0f) == 0);
    }

    CHECK(s_drawing.set_picture(texture, &good) == 1);
    CHECK(s_drawing.set_clip(frame, 7) == 1);
    delete Interface::Object("DOne");
    CHECK(s_drawing.set_clip(frame, 1) == 0 && s_drawing.set_level(frame, 1, 0) == 0 && s_drawing.set_sub_level(texture, 1) == 0 && !CSimpleFrame::s_clippingFrames);
    CHECK(s_drawing.set_picture(texture, &good) == 0 && s_drawing.set_picture(texture, nullptr) == 0 && s_drawing.set_turn(texture, 0.5f, 0.0f, 0.0f) == 0);

    Run("DFrame('DTwo', DRoot, 0, 0, 100, 100); DTexture('DTwoT', DTwo, 1)");
    const uint64_t alive = WidgetOfGlobal("DTwo");
    const uint64_t aliveTexture = WidgetOfGlobal("DTwoT");
    int answers = 0;
    std::thread([&]() {
        answers += s_drawing.can() != 0 || s_drawing.set_clip(alive, 1) || s_drawing.set_clip(alive, 0) || s_drawing.set_level(alive, 9, 0) || s_drawing.set_sub_level(aliveTexture, 9) || s_drawing.set_picture(aliveTexture, &good) || s_drawing.set_picture(aliveTexture, nullptr) || s_drawing.set_turn(aliveTexture, 0.5f, 0.0f, 0.0f) || s_drawing.set_corners(aliveTexture, nullptr);
    }).join();
    CHECK(!answers && !CSimpleFrame::s_clippingFrames && LevelOf("DTwo") != 9 && !TextureOf("DTwoT")->m_shape);
}

int s_blocked;

void NoteBlocked(CScriptRegion*) {
    s_blocked++;
}

void ProtectionCases() {
    Case("drawing: a protected frame in combat, with a taint and without one");
    Interface ui;
    ui.Renderer().m_hasPrograms = true;
    ui.m_top->m_actionBlockedCallback = NoteBlocked;
    Run("DFrame('DHolder', DRoot, 0, 0, 100, 100); DFrame('DSafe', DHolder, 0, 0, 50, 50); DTexture('DSafeT', DSafe, 1); DFrame('DPlain', DRoot, 0, 0, 100, 100); DTexture('DPlainT', DPlain, 2); CreateFrame('StatusBar', 'DSafeB', DSafe) DSafe:CreateFontString('DSafeS')");
    Interface::Object("DSafe")->SetProtected();
    Interface::Object("DSafeB")->SetProtected();
    s_blocked = 0;

    const auto as = [](const char* taint, const auto& call) {
        const ExtensionTables::Taint found = ExtensionTables::TaintNow();
        ExtensionTables::TaintSet({ taint, 0, 0 });
        const int answer = call();
        ExtensionTables::TaintSet(found);
        return answer;
    };

    for (const bool isCombat : { false, true }) {
        ui.m_top->m_allowProtectedActions = !isCombat;
        CHECK((s_drawing.can() & EXT_DRAWING_HELD) == (isCombat ? EXT_DRAWING_HELD : 0) && (s_drawing.can() & EXT_DRAWING_CAN_PROGRAM));
        // The spells that replace others are switched by the same rule, without a character too.
        CHECK(ExtensionTables::g_spells.set_replacements(1) == !isCombat && ExtensionTables::g_readReplacements == !isCombat && ExtensionTables::g_spells.set_replacements(0) == 1);

        // The frame that holds a protected one is asked as well: it moves with it, and is cut by it.
        for (const char* name : { "DSafe", "DHolder" }) {
            const uint64_t frame = WidgetOfGlobal(name);
            const int level = LevelOf(name);
            s_blocked = 0;
            const int refused = isCombat ? EXT_DRAWING_BLOCKED : 1;
            CHECK(as("Addon", [&]() { return s_drawing.set_clip(frame, 7); }) == refused && as("Addon", [&]() { return s_drawing.set_level(frame, level + 1, 0); }) == refused);
            // The stock state is no exception, and a wrong value is wrong first.
            CHECK(as("Addon", [&]() { return s_drawing.set_clip(frame, 0); }) == refused && as("Addon", [&]() { return s_drawing.set_clip(frame, 64); }) == 0 && as("Addon", [&]() { return s_drawing.set_level(frame, -1, 0); }) == 0);
            CHECK(as("Addon", [&]() { return s_drawing.set_level(frame, 0, EXT_LEVEL_KEEP | EXT_LEVEL_FIXED); }) == refused && as("Addon", [&]() { return s_drawing.set_level(frame, 0, EXT_LEVEL_KEEP); }) == refused && as("Addon", [&]() { return s_drawing.set_level(frame, 1, EXT_LEVEL_KEEP); }) == 0);
            CHECK(s_blocked == (isCombat ? 5 : 0) && LevelOf(name) == (isCombat ? level : level + 1) && !CSimpleFrame::s_clippingFrames && !Interface::Object(name)->m_drawingFlags);
            s_blocked = 0;
            CHECK(as(nullptr, [&]() { return s_drawing.set_clip(frame, 7); }) == 1 && as(nullptr, [&]() { return s_drawing.set_level(frame, level, 0); }) == 1 && as(nullptr, [&]() { return s_drawing.set_clip(frame, 0); }) == 1 && !s_blocked && LevelOf(name) == level);
        }

        const uint64_t plain = WidgetOfGlobal("DPlain");
        const uint64_t texture = WidgetOfGlobal("DSafeT");
        CHECK(as("Addon", [&]() { return s_drawing.set_clip(plain, 1); }) == 1 && as("Addon", [&]() { return s_drawing.set_level(plain, 3, 0); }) == 1 && as("Addon", [&]() { return s_drawing.set_clip(plain, 0); }) == 1);
        // The order of a texture moves nothing the mouse can reach.
        CHECK(as("Addon", [&]() { return s_drawing.set_sub_level(texture, 5); }) == 1 && as("Addon", [&]() { return s_drawing.set_sub_level(texture, 0); }) == 1 && !s_blocked);
        CHECK(as("Addon", [&]() { return s_drawing.set_picture(texture, &WHOLE); }) == 1 && as("Addon", [&]() { return s_drawing.set_turn(texture, 0.2f, 0.0f, 0.0f); }) == 1 && as("Addon", [&]() { return s_drawing.set_picture(texture, nullptr); }) == 1 && as("Addon", [&]() { return s_drawing.set_turn(texture, 0.0f, 0.0f, 0.0f); }) == 1 && !s_blocked);
        CHECK(as("Addon", [&]() { return Corners("DSafeT", { 1.0f }); }) == 1 && as("Addon", [&]() { return s_drawing.set_corners(texture, nullptr); }) == 1 && !s_blocked);
        const uint64_t bar = WidgetOfGlobal("DSafeB");
        CHECK(as("Addon", [&]() { return Masks("DSafeT", { "DPlainT" }); }) == 1 && as("Addon", [&]() { return Masks("DSafeT", {}); }) == 1 && as("Addon", [&]() { return Effect("DSafeT", { .grey = 0.5f }); }) == 1 && as("Addon", [&]() { return Effect("DSafeT", {}); }) == 1);
        CHECK(as("Addon", [&]() { return s_drawing.set_own_drawing(bar, 0); }) == 1 && as("Addon", [&]() { return s_drawing.set_own_drawing(bar, 1); }) == 1 && !s_blocked);

        // An alpha, whole pixels and the lines of a text move nothing; a flat frame is drawn above or below others, and a scale moves.
        const uint64_t text = WidgetOfGlobal("DSafeS");

        for (const char* name : { "DSafe", "DHolder" }) {
            const uint64_t frame = WidgetOfGlobal(name);
            const int refused = isCombat ? EXT_DRAWING_BLOCKED : 1;
            s_blocked = 0;
            CHECK(as("Addon", [&]() { return s_drawing.set_look(frame, EXT_LOOK_OWN_ALPHA); }) == 1 && as("Addon", [&]() { return s_drawing.set_look(frame, 0); }) == 1 && !s_blocked);
            CHECK(as("Addon", [&]() { return s_drawing.set_look(frame, EXT_LOOK_FLAT | EXT_LOOK_OWN_ALPHA); }) == refused && as("Addon", [&]() { return s_drawing.set_look(frame, 8); }) == 0);
            CHECK(s_blocked == (isCombat ? 1 : 0) && Interface::Object(name)->m_drawingFlags == (isCombat ? 0 : CSimpleFrame::FLAT | CSimpleFrame::OWN_ALPHA) && CSimpleFrame::s_flatFrames == !isCombat);
            // What the client itself has set flat stays so, whatever else the addon asks for.
            CHECK(as(nullptr, [&]() { return s_drawing.set_look(frame, EXT_LOOK_FLAT); }) == 1 && as("Addon", [&]() { return s_drawing.set_look(frame, EXT_LOOK_FLAT | EXT_LOOK_OWN_ALPHA); }) == 1 && as("Addon", [&]() { return s_drawing.set_look(frame, 0); }) == refused);
            CHECK(as(nullptr, [&]() { return s_drawing.set_look(frame, 0); }) == 1 && !CSimpleFrame::s_flatFrames && !Interface::Object(name)->m_drawingFlags);
        }

        for (const uint64_t region : { texture, text }) {
            s_blocked = 0;
            const int refused = isCombat ? EXT_DRAWING_BLOCKED : 1;
            CHECK(as("Addon", [&]() { return s_drawing.set_scale(region, 2.0f); }) == refused && as("Addon", [&]() { return s_drawing.set_scale(region, 1.0f); }) == refused && as("Addon", [&]() { return s_drawing.set_scale(region, 0.0f); }) == 0);
            CHECK(s_blocked == (isCombat ? 2 : 0) && ExtensionTables::WidgetDrawn(region)->m_ownScale == 1.0f);
            s_blocked = 0;
            CHECK(as("Addon", [&]() { return s_drawing.set_look(region, EXT_LOOK_OWN_ALPHA | EXT_LOOK_WHOLE_PIXELS); }) == 1 && as("Addon", [&]() { return s_drawing.set_look(region, 0); }) == 1);
        }

        const ext_drawing_text cut = { sizeof(ext_drawing_text), 1, 2.0f, 0, 1, 0 };
        CHECK(as("Addon", [&]() { return s_drawing.set_text(text, &cut); }) == 1 && as("Addon", [&]() { return s_drawing.set_text(text, nullptr); }) == 1 && as("Addon", [&]() { return s_drawing.set_scale(WidgetOfGlobal("DPlainT"), 2.0f); }) == 1 && as("Addon", [&]() { return s_drawing.set_scale(WidgetOfGlobal("DPlainT"), 1.0f); }) == 1 && !s_blocked);
    }

    // The methods of the scripts refuse as before.
    s_blocked = 0;
    const int level = LevelOf("DSafe");
    Run("DSafe:SetFrameLevel(50); DHolder:SetFrameLevel(50); DSafe:SetFrameStrata('HIGH')", "Addon");
    CHECK(s_blocked == 3 && LevelOf("DSafe") == level);
    ui.m_top->m_allowProtectedActions = 1;
}

/// The gaps closed as the 3.3.5 client does, over a plain list of levels.
uint32_t PackedAsStock(std::vector<uint32_t>& levels, uint32_t topLevel) {
    int64_t empty = -1;
    uint32_t level = 0;

    while (level < topLevel) {
        const bool isUsed = std::ranges::find(levels, level) != levels.end();

        if (!isUsed || empty == -1) {
            empty = isUsed || empty != -1 ? empty : level;
            level++;
            continue;
        }

        const uint32_t gap = level - static_cast<uint32_t>(empty);

        for (uint32_t& moved : levels) {
            moved -= moved >= level ? gap : 0;
        }

        topLevel -= gap;
        empty = -1;
    }

    return empty != -1 ? static_cast<uint32_t>(empty) : topLevel;
}

void LevelCases() {
    Case("drawing: the gaps between the levels close as in the 3.3.5 client");
    {
        std::mt19937 random(7);
        int different = 0;

        for (int round = 0; round < 3000; round++) {
            std::vector<PackedLevel> levels;
            std::vector<uint32_t> stock;
            const uint32_t limit = 1 + random() % 60;
            const uint32_t rarity = 1 + random() % 6;

            for (uint32_t level = 0; level < limit; level++) {
                if (random() % rarity == 0) {
                    levels.push_back({ level, level, false });
                    stock.push_back(level);
                }
            }

            const uint32_t top = limit + random() % 4;
            const uint32_t expected = PackedAsStock(stock, top);
            different += PackLevels(levels, top) != expected || !std::ranges::equal(levels, stock, {}, &PackedLevel::to);
        }

        CHECK(!different);

        // A fixed one stays, and the order of all of them.
        std::vector<PackedLevel> levels = { { 3, 3, false }, { 9, 9, false }, { 500, 500, true }, { 501, 501, false }, { 700, 700, false }, { 10000, 10000, true } };
        CHECK(PackLevels(levels, 10001) == 10001);
        CHECK(levels[0].to == 0 && levels[1].to == 1 && levels[2].to == 500 && levels[3].to == 501 && levels[4].to == 502 && levels[5].to == 10000);
    }

    Case("drawing: levels to 10000, what follows a parent and what does not");
    {
        Interface ui;
        Run("DFrame('DUp', DRoot, 0, 0, 100, 100); DFrame('DChild', DUp, 0, 0, 100, 100); DFrame('DDeep', DChild, 0, 0, 100, 100); DFrame('DFixed', DUp, 0, 0, 100, 100); DFrame('DUnder', DFixed, 0, 0, 100, 100)");
        const int base = LevelOf("DUp");
        // The scripts are still cut at 128.
        Run("DUp:SetFrameLevel(5000)");
        CHECK(LevelOf("DUp") == base + 128 && LevelOf("DChild") == base + 129 && LevelOf("DDeep") == base + 130);
        CHECK(Level("DUp", base) == 1 && Level("DFixed", 40, EXT_LEVEL_FIXED | EXT_STRATA_FIXED) == 1 && LevelOf("DUnder") == 41);
        CHECK(Level("DUp", 9000) == 1 && LevelOf("DUp") == 9000 && LevelOf("DChild") == 9001 && LevelOf("DDeep") == 9002 && LevelOf("DFixed") == 40 && LevelOf("DUnder") == 41);
        // Only the levels in use are there.
        CFrameStrata* strata = ui.m_top->m_strata[Interface::Object("DUp")->m_strata];
        CHECK(strata->FindLevel(9001) && !strata->FindLevel(8999) && !strata->FindLevel(5000) && strata->topLevel == 9003);
        Run("T_LEVEL = DUp:GetFrameLevel(); DUp:SetFrameStrata('HIGH'); T_STRATA = DChild:GetFrameStrata() .. DDeep:GetFrameStrata() .. DFixed:GetFrameStrata() .. DUnder:GetFrameStrata()");
        CHECK(Number("T_LEVEL") == 9000 && String("T_STRATA") == "HIGHHIGHMEDIUMMEDIUM");
        // Another parent, and none.
        Run("DFrame('DOther', DRoot, 0, 0, 100, 100); DOther:SetFrameStrata('LOW'); DFixed:SetParent(DOther); T_STRATA = DFixed:GetFrameStrata()");
        CHECK(LevelOf("DFixed") == 40 && LevelOf("DUnder") == 41 && String("T_STRATA") == "MEDIUM");
        Run("DFixed:SetParent(nil)");
        CHECK(LevelOf("DFixed") == 40);
        // The flags last until the next call.
        CHECK(Level("DFixed", 40, 0) == 1);
        Run("DFixed:SetParent(DOther); T_STRATA = DFixed:GetFrameStrata()");
        CHECK(LevelOf("DFixed") == LevelOf("DOther") + 1 && LevelOf("DUnder") == LevelOf("DOther") + 2 && String("T_STRATA") == "LOW");
        // The ties alone: set, and given back, with the frame where it is.
        const int kept = LevelOf("DFixed");
        CHECK(Level("DFixed", 0, EXT_LEVEL_KEEP | EXT_LEVEL_FIXED | EXT_STRATA_FIXED) == 1 && LevelOf("DFixed") == kept);
        CHECK(Level("DOther", kept + 20) == 1 && LevelOf("DFixed") == kept && LevelOf("DUnder") == kept + 1);
        Run("DOther:SetFrameStrata('HIGH'); T_STRATA = DFixed:GetFrameStrata()");
        CHECK(String("T_STRATA") == "LOW" && Level("DFixed", 0, EXT_LEVEL_KEEP) == 1 && LevelOf("DFixed") == kept);
        Run("DOther:SetFrameStrata('DIALOG'); T_STRATA = DFixed:GetFrameStrata()");
        CHECK(String("T_STRATA") == "DIALOG" && Level("DOther", kept + 25) == 1 && LevelOf("DFixed") == kept + 5 && LevelOf("DUnder") == kept + 6);
        ui.Frame();
    }

    Case("drawing: a window raised above another one, without and with fixed levels");
    {
        Interface ui;
        Run(R"(for _, name in ipairs({ 'DA', 'DB' }) do
            local frame = DFrame(name, DRoot, 0, 0, 100, 100); frame:SetToplevel(true)
            DFrame(name .. 'In', frame, 0, 0, 100, 100)
        end)");
        CHECK(Level("DA", 30) == 1 && Level("DB", 60) == 1);
        ui.Frame();
        Run("DA:Raise()");
        CHECK(LevelOf("DA") > LevelOf("DBIn") && LevelOf("DAIn") == LevelOf("DA") + 1 && LevelOf("DA") < 60);
        Run("DB:Raise()");
        CHECK(LevelOf("DB") > LevelOf("DAIn") && LevelOf("DBIn") == LevelOf("DB") + 1);

        // What a window holds at a fixed level stays there, and above the window.
        CHECK(Level("DAIn", 500, EXT_LEVEL_FIXED) == 1);
        ui.Frame();
        Run("DA:Raise()");
        CHECK(LevelOf("DA") > LevelOf("DBIn") && LevelOf("DA") < 20 && LevelOf("DAIn") == 500);
        // The other one goes above all of it, in one step, and the numbers stay small around it.
        ui.Frame();

        for (int round = 0; round < 20; round++) {
            Run("DB:Raise()");
            ui.Frame();
            CHECK(LevelOf("DB") > LevelOf("DAIn") && LevelOf("DBIn") == LevelOf("DB") + 1 && LevelOf("DAIn") == 500 && LevelOf("DBIn") < 510);
            Run("DA:Raise()");
            ui.Frame();
            CHECK(LevelOf("DA") > LevelOf("DBIn") && LevelOf("DA") < 520 && LevelOf("DAIn") == 500);
        }
    }

    Case("drawing: a frame made in, moved into or raised within a window far above 128");
    {
        Interface ui;
        // Under 128 all is as before: a rise is cut, under a parent or not.
        Run("DFrame('DLow', DRoot, 0, 0, 100, 100); DLow:SetFrameLevel(127); DFrame('DLowIn', DLow, 0, 0, 10, 10); DFrame('DAlone', nil, 0, 0, 10, 10); DAlone:SetFrameLevel(5000)");
        CHECK(LevelOf("DLow") == 127 && LevelOf("DLowIn") == 128 && LevelOf("DAlone") == 128);
        Run("DLowIn:SetFrameLevel(5000)");
        CHECK(LevelOf("DLowIn") == 256);

        Run("DFrame('DHigh', DRoot, 0, 0, 100, 100); DFrame('DRow', DRoot, 0, 0, 10, 10); DFrame('DRowIn', DRow, 0, 0, 10, 10)");
        CHECK(Level("DHigh", 9000) == 1);
        Run("DFrame('DNew', DHigh, 0, 0, 10, 10); DRow:SetParent(DHigh)");
        CHECK(LevelOf("DNew") == 9001 && LevelOf("DRow") == 9001 && LevelOf("DRowIn") == 9002);
        CHECK(Level("DNew", 3) == 1);
        Run("DNew:SetFrameLevel(DHigh:GetFrameLevel() + 1)");
        CHECK(LevelOf("DNew") == 9001);
        CHECK(Level("DNew", 3) == 1);
        const std::string_view text = "<Frame frameLevel=\"9005\"/>";
        XMLTree* tree = XMLTree_Load(text.data(), static_cast<uint32_t>(text.size()));
        CStatus status;
        Interface::Object("DNew")->LoadXML(XMLTree_GetRoot(tree), &status);
        XMLTree_Free(tree);
        CHECK(LevelOf("DNew") == 9005);

        // A window of the stock interface, raised above another one that holds a frame fixed at 500.
        Run("DFrame('DA', DRoot, 0, 0, 100, 100); DA:SetToplevel(true); DFrame('DB', DRoot, 0, 0, 100, 100); DB:SetToplevel(true); DFrame('DBIn', DB, 0, 0, 100, 100); DA:SetFrameStrata('HIGH'); DB:SetFrameStrata('HIGH')");
        CHECK(Level("DBIn", 500, EXT_LEVEL_FIXED) == 1);
        ui.Frame();
        Run("DA:Raise()");
        CHECK(LevelOf("DA") == 501);
        Run("DFrame('DAIn', DA, 0, 0, 10, 10); DFrame('DAUnder', DAIn, 0, 0, 10, 10)");
        CHECK(LevelOf("DAIn") == 502 && LevelOf("DAUnder") == 503);
        ui.Frame();
    }

    Case("frames: the strata of the world by its name");
    {
        Interface ui;
        Run("DFrame('DLow', DRoot, 0, 0, 10, 10); DFrame('DWorld', DRoot, 0, 0, 10, 10); DFrame('DIn', DWorld, 0, 0, 10, 10); DFrame('DRead', DRoot, 0, 0, 10, 10)");
        Run("DTexture('DLowT', DLow, 1); DTexture('DInT', DIn, 2); DTexture('DReadT', DRead, 3); DLow:SetFrameStrata('BACKGROUND')");
        Run("DWorld:SetFrameStrata('WORLD'); T_STRATA = DWorld:GetFrameStrata() .. ' ' .. DLow:GetFrameStrata() .. ' ' .. tostring(pcall(DLow.SetFrameStrata, DLow, 'WORLDS'))");
        CHECK(String("T_STRATA").starts_with("UNKNOWN BACKGROUND false") && Interface::Object("DLow")->m_strata == FRAME_STRATA_BACKGROUND);
        CHECK(Interface::Object("DWorld")->m_strata == FRAME_STRATA_WORLD && Interface::Object("DIn")->m_strata == FRAME_STRATA_WORLD);
        const std::string_view text = "<Frame frameStrata=\"world\"/>";
        XMLTree* tree = XMLTree_Load(text.data(), static_cast<uint32_t>(text.size()));
        CStatus status;
        Interface::Object("DRead")->LoadXML(XMLTree_GetRoot(tree), &status);
        XMLTree_Free(tree);
        CHECK(Interface::Object("DRead")->m_strata == FRAME_STRATA_WORLD);
        ui.Frame();
        const std::vector<int> order = ui.Order();
        CHECK(order.size() == 3 && order.back() == 1);
    }

    Case("drawing: levels nobody uses any more do not stay");
    {
        Interface ui;
        Run("DFrame('DMany', DRoot, 0, 0, 10, 10); DTexture('DManyT', DMany, 9)");
        CFrameStrata* strata = ui.m_top->m_strata[Interface::Object("DMany")->m_strata];

        for (int32_t level = 100; level < 3100; level += 10) {
            CHECK(Level("DMany", level) == 1);
            ui.Frame();
        }

        int left = 0;

        for (uint32_t level = 0; level <= 10000; level++) {
            left += strata->FindLevel(level) != nullptr;
        }

        printf("    300 levels used one after the other: %d are kept\n", left);
        CHECK(left < 80 && ui.Marked(9).size() == 4);
    }
}

void ClipCases() {
    Case("drawing: shapes cut to a frame, and to a frame in another");
    {
        Interface ui;
        // Three textures of the same kind go in one draw: cut or not, there is one.
        Run(R"(DFrame('DList', DRoot, 100, 100, 100, 100); DTexture('DListT', DList, 10)
            DListT:ClearAllPoints() DListT:SetPoint('BOTTOMLEFT', DRoot, 'BOTTOMLEFT', 50, 50) DListT:SetWidth(200) DListT:SetHeight(200)
            DFrame('DRow', DList, 150, 120, 100, 20); DTexture('DRowT', DRow, 20)
            DFrame('DCell', DRow, 180, 110, 100, 100); DTexture('DCellT', DCell, 30)
            DFrame('DAway', DList, 300, 300, 50, 50); DTexture('DAwayT', DAway, 40))");
        const size_t uncut = ui.Frame().size();
        CHECK(Fills(ui.Marked(10), 50, 50, 200, 200) && Fills(ui.Marked(20), 150, 120, 100, 20) && Fills(ui.Marked(30), 180, 110, 100, 100) && Fills(ui.Marked(40), 300, 300, 50, 50));

        CHECK(Clip("DList", EXT_CLIP_CHILDREN) == 1);
        const size_t cut = ui.Frame().size();
        printf("    draws: %zu not clipped, %zu clipped\n", uncut, cut);
        CHECK(Fills(ui.Marked(10), 50, 50, 200, 200) && Fills(ui.Marked(20), 150, 120, 50, 20) && Fills(ui.Marked(30), 180, 110, 20, 90) && ui.Marked(40).empty());
        CHECK(cut <= uncut);

        CHECK(Clip("DList", EXT_CLIP_CHILDREN | EXT_CLIP_OWN) == 1);
        ui.Frame();
        CHECK(Fills(ui.Marked(10), 100, 100, 100, 100) && Fills(ui.Marked(20), 150, 120, 50, 20));

        // One in the other: what both show.
        CHECK(Clip("DRow", EXT_CLIP_CHILDREN) == 1);
        ui.Frame();
        CHECK(Fills(ui.Marked(30), 180, 120, 20, 20) && Fills(ui.Marked(20), 150, 120, 50, 20));
        CHECK(Clip("DList", EXT_CLIP_OWN) == 1);
        ui.Frame();
        CHECK(Fills(ui.Marked(30), 180, 120, 70, 20) && Fills(ui.Marked(20), 150, 120, 100, 20) && Fills(ui.Marked(40), 300, 300, 50, 50) && Fills(ui.Marked(10), 100, 100, 100, 100));

        // The rectangle is the one of the moment: a scroll moves the clip or what it cuts, and a size of nothing hides all.
        CHECK(Clip("DList", EXT_CLIP_CHILDREN | EXT_CLIP_OWN) == 1 && Clip("DRow", 0) == 1);
        Run("DList:SetWidth(70)");
        ui.Frame();
        CHECK(Fills(ui.Marked(20), 150, 120, 20, 20) && ui.Marked(30).empty());
        Run("DRow:ClearAllPoints() DRow:SetPoint('BOTTOMLEFT', DRoot, 'BOTTOMLEFT', 90, 90)");
        ui.Frame();
        CHECK(Fills(ui.Marked(20), 100, 100, 70, 10));
        Run("DList:SetWidth(0)");
        ui.Frame();
        CHECK(ui.Marked(10).empty() && ui.Marked(20).empty() && ui.Marked(30).empty());
        Run("DList:SetWidth(100)");
        ui.Frame();
        CHECK(!ui.Marked(20).empty());

        // Another parent, hidden, shown, dead.
        Run("DRow:SetParent(DRoot)");
        ui.Frame();
        CHECK(Fills(ui.Marked(20), 90, 90, 100, 20) && Fills(ui.Marked(30), 180, 110, 100, 100));
        Run("DRow:SetParent(DList); DList:Hide()");
        ui.Frame();
        CHECK(ui.Marked(20).empty() && ui.Marked(10).empty());
        Run("DList:Show()");
        ui.Frame();
        CHECK(Fills(ui.Marked(20), 100, 100, 90, 10));
        Run("DRow:SetParent(DRoot)");
        delete Interface::Object("DList");
        CHECK(!CSimpleFrame::s_clippingFrames);
        ui.Frame();
        CHECK(Fills(ui.Marked(20), 90, 90, 100, 20) && ui.Marked(10).empty());
    }

    Case("drawing: a turned shape, its colours and its coordinates; inside, it is as it was");
    {
        Interface ui;
        Run(R"(DFrame('DBox', DRoot, 100, 100, 100, 100); DFrame('DHeld', DBox, 50, 100, 100, 100)
            DTexture('DHeldT', DHeld, 50); DHeldT:SetGradient('HORIZONTAL', 0, 50 / 255, 0, 1, 50 / 255, 0))");
        ui.Frame();
        const std::vector<CGxVertexPCT0> whole = ui.Marked(50);
        CHECK(whole.size() == 4 && Clip("DBox", EXT_CLIP_CHILDREN) == 1);
        ui.Frame();
        const std::vector<CGxVertexPCT0> half = ui.Marked(50);
        CHECK(Fills(half, 100, 100, 50, 100));
        const CRect& root = Interface::Object("DRoot")->m_rect;
        const float unit = (root.maxX - root.minX) / 500.0f;
        bool isRight = !half.empty();

        for (const CGxVertexPCT0& corner : half) {
            const float part = ((corner.p.x - root.minX) / unit - 50.0f) / 100.0f;
            const float up = ((corner.p.y - root.minY) / unit - 100.0f) / 100.0f;
            const int red = std::max(corner.c.r, corner.c.b);
            isRight &= std::fabs(corner.tc.x - part) < 0.001f && std::fabs(corner.tc.y - (1.0f - up)) < 0.001f && std::abs(red - static_cast<int>(part * 255.0f)) <= 1;
        }

        CHECK(isRight);

        Run("DHeld:ClearAllPoints() DHeld:SetPoint('BOTTOMLEFT', DRoot, 'BOTTOMLEFT', 100, 100)");
        CHECK(Clip("DBox", 0) == 1);
        ui.Frame();
        const std::vector<CGxVertexPCT0> before = ui.Marked(50);
        CHECK(Clip("DBox", EXT_CLIP_CHILDREN) == 1);
        ui.Frame();
        const std::vector<CGxVertexPCT0> after = ui.Marked(50);
        // The very bytes, at the size of the clip too and with a scale that does not fall on pixels.
        CHECK(before.size() == 4 && after.size() == 4 && !std::memcmp(before.data(), after.data(), sizeof(CGxVertexPCT0) * 4));
        Run("DBox:SetScale(0.7133)");
        ui.Frame();
        CHECK(ui.Marked(50).size() == 4);

        // A square turned by an eighth, cut on its four sides: eight corners.
        const ShapeCut::Edges edges = ShapeCut::EdgesOf({ -0.8f, -0.8f, 0.8f, 0.8f });
        std::array<ShapeCut::Corner<ShapeCut::PLAIN_SETS>, 4> square;
        const C2Vector places[4] = { { -1.1f, 0.0f }, { 0.0f, -1.1f }, { 0.0f, 1.1f }, { 1.1f, 0.0f } };

        for (int i = 0; i < 4; i++) {
            square[i] = { C3Vector(places[i].x, places[i].y, 0.0f), CImVector(0, static_cast<uint8_t>(i & 1 ? 255 : 0), 0, 255), { C2Vector(places[i].x, places[i].y) } };
        }

        const auto first = ShapeCut::CutTriangle<ShapeCut::PLAIN_SETS>(edges, { square[0], square[1], square[2] });
        const auto second = ShapeCut::CutTriangle<ShapeCut::PLAIN_SETS>(edges, { square[2], square[1], square[3] });
        float area = 0.0f;
        bool isInside = true;

        for (const ShapeCut::Polygon<ShapeCut::PLAIN_SETS>* polygon : { &first, &second }) {
            for (uint32_t i = 0; i < polygon->count; i++) {
                const C3Vector& from = polygon->corners[i].place;
                const C3Vector& to = polygon->corners[(i + 1) % polygon->count].place;
                area += (from.x * to.y - to.x * from.y) * 0.5f;
                isInside &= std::fabs(from.x) < 0.80001f && std::fabs(from.y) < 0.80001f && IsNear(polygon->corners[i].coordinates[0].x, from.x) && IsNear(polygon->corners[i].coordinates[0].y, from.y);
            }
        }

        // The whole is 2 x 1.1 x 1.1, less four small triangles of height 0.3.
        CHECK(isInside && std::fabs(std::fabs(area) - (2.42f - 4 * 0.09f)) < 0.0001f && first.count == 6 && second.count == 6);
    }

    Case("drawing: twenty lists of rows");
    {
        Interface ui;
        // Textures of one file in one layer: the levels alone make draws.
        Run(R"(for list = 1, 20 do
            local frame = DFrame('DL' .. list, DRoot, 20 * list, 100, 18, 100)
            for row = 1, 15 do
                local line = DFrame('DL' .. list .. 'R' .. row, frame, 20 * list, 60 + row * 10, 30, 9)
                DTexture(nil, line, 60)
            end
        end)");
        const size_t uncut = ui.Frame().size();
        const size_t corners = ui.Marked(60).size();

        for (int list = 1; list <= 20; list++) {
            CHECK(Clip(("DL" + std::to_string(list)).c_str(), EXT_CLIP_CHILDREN | EXT_CLIP_MOUSE) == 1);
        }

        const size_t cut = ui.Frame().size();
        printf("    300 rows in 20 lists: %zu draws and %zu corners not clipped, %zu draws and %zu corners clipped\n", uncut, corners, cut, ui.Marked(60).size());
        CHECK(uncut == cut && corners == 1200 && CSimpleFrame::s_clippingFrames == 20);
        // Back to the stock state, the same bytes as before.
        for (int list = 1; list <= 20; list++) {
            CHECK(Clip(("DL" + std::to_string(list)).c_str(), 0) == 1);
        }

        CHECK(ui.Frame().size() == uncut && ui.Marked(60).size() == corners);
    }

    Case("drawing: what draws itself gets the scissor");
    {
        Interface ui;
        Run(R"(DFrame('DHold', DRoot, 100, 100, 100, 100)
            DScroll = CreateFrame('ScrollFrame', 'DScroll', DHold); DScroll:SetPoint('BOTTOMLEFT', DRoot, 'BOTTOMLEFT', 150, 100) DScroll:SetWidth(200) DScroll:SetHeight(200)
            DIn = CreateFrame('Frame', 'DIn', DScroll); DIn:SetWidth(200) DIn:SetHeight(200); DScroll:SetScrollChild(DIn); DTexture('DInT', DIn, 70))");
        ui.Frame();
        const auto drawOf = [&](int mark) -> const KeepingDevice::Kept* {
            static std::vector<KeepingDevice::Kept> draws;
            draws = static_cast<KeepingDevice*>(g_theGxDevicePtr)->m_draws;
            const auto found = std::ranges::find_if(draws, [mark](const auto& kept) { return !kept.corners.empty() && kept.corners[0].c.g == mark; });
            return found != draws.end() ? &*found : nullptr;
        };
        const KeepingDevice::Kept* draw = drawOf(70);
        CHECK(draw && !draw->isCut && Clip("DHold", EXT_CLIP_CHILDREN) == 1);
        ui.Frame();
        draw = drawOf(70);
        CHECK(draw && draw->isCut);
        CRect rect;
        const CRect& hold = Interface::Object("DHold")->m_rect;
        DDCToNDC(hold.minX, hold.minY, &rect.minX, &rect.minY);
        DDCToNDC(hold.maxX, hold.maxY, &rect.maxX, &rect.maxY);
        // Within a pixel of the 1024 by 768 of the device.
        CHECK(draw && std::fabs(draw->scissor.minX - rect.minX) < 1.0f / 1024 && std::fabs(draw->scissor.maxX - rect.maxX) < 1.0f / 1024 && std::fabs(draw->scissor.minY - rect.minY) < 1.0f / 768 && std::fabs(draw->scissor.maxY - rect.maxY) < 1.0f / 768);
        // What a ScrollFrame holds is cut by it alone.
        CHECK(Fills(ui.Marked(70), 150, 100, 200, 200));
        CHECK(!g_theGxDevicePtr->m_appRenderStates[GxRs_ScissorTest].mValue.m_data.i[0]);
        // A ScrollFrame moved to another parent: what it holds is no longer cut.
        Run("DScroll:SetParent(DRoot)");
        ui.Frame();
        draw = drawOf(70);
        CHECK(draw && !draw->isCut && Fills(ui.Marked(70), 150, 100, 200, 200));
        Run("DScroll:SetParent(DHold); DHold:SetWidth(20)");
        ui.Frame();
        CHECK(!drawOf(70));
    }
}

void MouseCases() {
    Case("drawing: the mouse on what is cut away");
    Interface ui;
    Run(R"(DFrame('DList', DRoot, 100, 100, 100, 100); DList:EnableMouse(true)
        DFrame('DRow', DList, 150, 120, 100, 20); DRow:EnableMouse(true); DRow:EnableMouseWheel(true)
        T_IN, T_OUT = 0, 0
        DRow:SetScript('OnEnter', function() T_IN = T_IN + 1 end); DRow:SetScript('OnLeave', function() T_OUT = T_OUT + 1 end))");
    ui.Frame();
    const CSimpleFrame* row = Interface::Object("DRow");
    CHECK(ui.Under(160, 130) == "DRow" && ui.Under(230, 130) == "DRow" && ui.Under(110, 180) == "DList" && ui.Under(400, 400) == "none");
    // The look alone, then the mouse as well.
    CHECK(Clip("DList", EXT_CLIP_CHILDREN) == 1 && ui.Under(230, 130) == "DRow");
    CHECK(Clip("DList", EXT_CLIP_CHILDREN | EXT_CLIP_MOUSE) == 1 && ui.Under(230, 130) == "none" && ui.Under(160, 130) == "DRow" && ui.Under(110, 180) == "DList");
    CHECK(ui.Under(160, 130) == "DRow");
    const int entered = static_cast<int>(Number("T_IN"));
    const int left = static_cast<int>(Number("T_OUT"));
    // The mouse does not move: the row leaves it, then the clip does.
    Run("DRow:ClearAllPoints() DRow:SetPoint('BOTTOMLEFT', DRoot, 'BOTTOMLEFT', 150, 60)");
    CHECK(ui.Under(160, 65) == "none" && Number("T_OUT") == left + 1);
    Run("DList:SetHeight(180) DList:ClearAllPoints() DList:SetPoint('BOTTOMLEFT', DRoot, 'BOTTOMLEFT', 100, 50)");
    ui.Frame();
    ui.Frame();
    CHECK(ui.m_top->m_mouseFocus == row && Number("T_IN") == entered + 1);
    // The answer changes as soon as it is asked for, without a move.
    CHECK(ui.Under(230, 65) == "none" && Clip("DList", 0) == 1);
    ui.Frame();
    CHECK(ui.m_top->m_mouseFocus == row);
    // The edge itself belongs to both sides, as everywhere in the client; a frame in another one, and its own hits.
    Run("DFrame('DCell', DRow, 210, 60, 100, 20); DCell:EnableMouse(true); DCell:SetHitRectInsets(-20, -20, -20, -20)");
    ui.Frame();
    CHECK(ui.Under(195, 65) == "DCell" && Clip("DCell", EXT_CLIP_OWN | EXT_CLIP_MOUSE) == 1 && ui.Under(195, 65) == "DRow" && ui.Under(215, 65) == "DCell" && ui.Under(300, 65) == "DCell");
    CHECK(Clip("DRow", EXT_CLIP_CHILDREN | EXT_CLIP_MOUSE) == 1 && ui.Under(300, 65) == "none" && ui.Under(230, 65) == "DCell");
    // Two frames cut it: both count. Without a size there is no hit at all.
    CHECK(Clip("DList", EXT_CLIP_CHILDREN | EXT_CLIP_MOUSE) == 1 && ui.Under(230, 65) == "none" && ui.Under(160, 65) == "DRow");
    Run("DList:SetWidth(0)");
    CHECK(ui.Under(160, 65) == "none");
    Run("DList:SetWidth(200)");
    CHECK(ui.Under(160, 65) == "DRow");
}

void OrderCases() {
    Case("drawing: the order of the textures of a layer");
    Interface ui;
    // Two files whose order the client picks, on one frame.
    Run(R"(DFrame('DArt', DRoot, 100, 100, 100, 100)
        for i = 1, 6 do local t = DTexture('DArt' .. i, DArt, 100 + i); if i % 2 == 0 then t:SetTexture(0.5, 0.5, 0.5, 1); t:SetVertexColor(1, (100 + i) / 255, 1) end end)");
    const size_t stock = ui.Frame().size();

    for (int i = 1; i <= 6; i++) {
        CHECK(SubLevel(("DArt" + std::to_string(i)).c_str(), 4 - i) == 1);
    }

    const size_t ordered = ui.Frame().size();
    CHECK(ui.Order() == std::vector<int>({ 106, 105, 104, 103, 102, 101 }));
    printf("    draws: %zu without an order, %zu with six sub-levels over two files\n", stock, ordered);

    for (int i = 1; i <= 6; i++) {
        CHECK(SubLevel(("DArt" + std::to_string(i)).c_str(), i * 20) == 1);
    }

    ui.Frame();
    CHECK(ui.Order() == std::vector<int>({ 101, 102, 103, 104, 105, 106 }));
    // A script that sets the layer puts the sub-level back, the same layer too.
    Run("for i = 1, 6 do _G['DArt' .. i]:SetDrawLayer('ARTWORK') end");
    CHECK(ui.Frame().size() == stock);
    // The layer comes first, then the sub-level.
    CHECK(SubLevel("DArt1", 127) == 1 && SubLevel("DArt3", -128) == 1);
    Run("DArt3:Show(); DArt5:SetDrawLayer('OVERLAY')");
    ui.Frame();
    const std::vector<int> order = ui.Order();
    CHECK(order.front() == 103 && order.back() == 105 && order.size() >= 2 && order[order.size() - 2] == 101);

    Case("drawing: 153 levels and 153 sub-levels");
    Run(R"(DFrame('DWide', DRoot, 0, 0, 100, 100)
        for i = 1, 153 do DTexture('DSub' .. i, DWide, i); DFrame('DLev' .. i, DWide, 0, 0, 10, 10); DTexture('DLevT' .. i, _G['DLev' .. i], i) end
        DArt:Hide())");
    int done = 0;

    for (int i = 1; i <= 153; i++) {
        done += SubLevel(("DSub" + std::to_string(i)).c_str(), 77 - i) == 1;
        done += Level(("DLev" + std::to_string(i)).c_str(), 10000 - i * 60) == 1;
    }

    const size_t draws = ui.Frame().size();
    const std::vector<int> all = ui.Order();
    std::vector<int> expected;

    // The sub-levels of the one frame, then the levels above it.
    for (int half = 0; half < 2; half++) {
        for (int i = 153; i >= 1; i--) {
            expected.push_back(i);
        }
    }

    printf("    %zu draws\n", draws);
    CHECK(done == 306 && all == expected);
}

/// The coordinate along one side, by the rule alone: `at` and `size` in units, borders already shrunk with the scale.
float Expected(float at, float size, float first, float last, float marginFirst, float marginLast, float scale, bool isRepeated) {
    constexpr float FILE = 8.0f;
    const float part = std::fabs(last - first) * FILE;
    const float pixel = at / scale;
    const float drawn = size / scale;
    const float middle = part - marginFirst - marginLast;
    const auto inside = [](float value, float from, float to) { return std::clamp(value, std::min(from + 0.5f, (from + to) * 0.5f), std::max(to - 0.5f, (from + to) * 0.5f)); };
    float shown;

    if (pixel < marginFirst) {
        shown = inside(pixel, 0.0f, marginFirst);
    } else if (pixel > drawn - marginLast) {
        shown = inside(part - (drawn - pixel), part - marginLast, part);
    } else if (isRepeated && middle > 0.0f) {
        shown = inside(marginFirst + std::fmod(pixel - marginFirst, middle), marginFirst, part - marginLast);
    } else {
        shown = inside(marginFirst + (pixel - marginFirst) / (drawn - marginFirst - marginLast) * middle, marginFirst, part - marginLast);
    }

    return first + (last < first ? -shown : shown) / FILE;
}

struct Rect {
    float x, y, width, height;
};

/// The shape with a mark shows the picture in that rectangle, turned around a point of it: once at each place, nothing beside.
bool Shows(Interface& ui, int mark, const Rect& rect, const ext_drawing_picture& picture, float turns = 0.0f, C2Vector origin = {}, const Rect& cut = { 0.0f, 0.0f, 500.0f, 500.0f }) {
    std::mt19937 random(11);
    std::uniform_real_distribution<float> part(-0.2f, 1.2f);
    const float marginsX = picture.margin_left + picture.margin_right;
    const float marginsY = picture.margin_top + picture.margin_bottom;
    const float scale = std::min({ picture.scale, marginsX > 0.0f ? rect.width / marginsX : picture.scale, marginsY > 0.0f ? rect.height / marginsY : picture.scale });
    const float angle = turns * 2.0f * 3.14159265f;
    int wrong = 0;

    for (int i = 0; i < 600; i++) {
        // From the upper left corner, down.
        const float x = part(random) * rect.width;
        const float y = part(random) * rect.height;
        const float fromX = x - origin.x * rect.width;
        const float fromY = y - origin.y * rect.height;
        const float onX = rect.x + origin.x * rect.width + fromX * std::cos(angle) - fromY * std::sin(angle);
        const float onY = rect.y + rect.height - (origin.y * rect.height + fromX * std::sin(angle) + fromY * std::cos(angle));

        // Too near an edge to say.
        if (std::min({ std::fabs(x), std::fabs(y), std::fabs(x - rect.width), std::fabs(y - rect.height), std::fabs(onX - cut.x), std::fabs(onX - cut.x - cut.width), std::fabs(onY - cut.y), std::fabs(onY - cut.y - cut.height) }) < 0.05f) {
            continue;
        }

        const bool isInside = x > 0.0f && x < rect.width && y > 0.0f && y < rect.height && onX > cut.x && onX < cut.x + cut.width && onY > cut.y && onY < cut.y + cut.height;
        const Interface::Seen seen = ui.At(mark, onX, onY);
        const auto across = [&](float at) { return Expected(at, rect.width, picture.left, picture.right, picture.margin_left, picture.margin_right, scale, picture.flags & EXT_PICTURE_REPEAT_X); };
        const auto down = [&](float at) { return Expected(at, rect.height, picture.top, picture.bottom, picture.margin_top, picture.margin_bottom, scale, picture.flags & EXT_PICTURE_REPEAT_Y); };
        // Where two pieces meet the coordinate jumps: a rounding decides which of them is there.
        const auto isOff = [](float value, float at, const auto& expected) {
            constexpr float ROUNDING = 0.02f;
            return std::ranges::none_of(std::array{ at - ROUNDING, at, at + ROUNDING }, [&](float place) { return std::fabs(value - expected(place)) < 0.002f; });
        };

        if (seen.count != isInside || (isInside && (isOff(seen.coordinate.x, x, across) || isOff(seen.coordinate.y, y, down)))) {
            if (!wrong++) {
                printf("    at %.3f, %.3f of %g x %g: %d shapes, coordinate %.4f, %.4f in place of %.4f, %.4f\n", x, y, rect.width, rect.height, seen.count, seen.coordinate.x, seen.coordinate.y, across(x), down(y));
            }
        }
    }

    return !wrong;
}

void PictureCases() {
    Case("drawing: slices, a repeated part, a mirrored one, at every size");
    Interface ui;
    Run(R"(DFrame('DHold', DRoot, 0, 0, 500, 500)
        function DPiece(name, mark, x, y, w, h, layer)
            local texture = DTexture(name, DHold, mark, layer)
            texture:ClearAllPoints() texture:SetPoint('BOTTOMLEFT', DRoot, 'BOTTOMLEFT', x, y) texture:SetWidth(w) texture:SetHeight(h)
            return texture
        end
        DPiece('DSlice', 80, 100, 100, 100, 60) DSlice:SetTexCoord(0.1, 0.9, 0.2, 0.7))");
    ui.Frame();
    const std::vector<CGxVertexPCT0> stock = ui.Marked(80);
    CHECK(stock.size() == 4 && Picture("DSlice", WHOLE) == 1);
    CHECK(ui.Frame().size() == 1 && Fills(ui.Marked(80), 100, 100, 100, 60) && Shows(ui, 80, { 100, 100, 100, 60 }, WHOLE));

    // Where pieces meet they share the very same corners: as many places as there are lines across and down.
    std::vector<std::array<float, 2>> places;

    for (const CGxVertexPCT0& corner : ui.Marked(80)) {
        places.push_back({ corner.p.x, corner.p.y });
    }

    CHECK(places.size() == 144);
    std::ranges::sort(places);
    places.erase(std::ranges::unique(places).begin(), places.end());
    CHECK(places.size() == 100);

    const std::vector<Rect> sizes = { { 100, 100, 100, 60 }, { 100, 100, 317.3f, 21 }, { 100, 100, 20, 20 }, { 100, 100, 13, 200 }, { 100, 100, 7, 5 }, { 100, 100, 150, 9.7f } };
    std::vector<ext_drawing_picture> pictures;
    pictures.push_back(WHOLE);
    pictures.push_back({ 48, EXT_PICTURE_REPEAT_X | EXT_PICTURE_REPEAT_Y, 0.0f, 0.0f, 1.0f, 1.0f, 2.0f, 1.0f, 3.0f, 2.0f, 3.7f, 0 });
    pictures.push_back({ 48, EXT_PICTURE_REPEAT_X, 0.25f, 0.5f, 0.75f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 4.3f, 0 });
    pictures.push_back({ 48, EXT_PICTURE_REPEAT_X | EXT_PICTURE_REPEAT_Y, 0.75f, 1.0f, 0.25f, 0.5f, 0.0f, 0.0f, 0.0f, 0.0f, 6.1f, 0 });
    pictures.push_back({ 48, EXT_PICTURE_REPEAT_Y, 1.0f, 0.0f, 0.0f, 1.0f, 3.0f, 0.0f, 1.0f, 2.0f, 2.9f, 0 });
    // Borders that fill the part, one side without any, and a part of one pixel.
    pictures.push_back({ 48, EXT_PICTURE_REPEAT_X, 0.0f, 0.0f, 0.5f, 1.0f, 2.0f, 4.0f, 2.0f, 3.0f, 2.5f, 0 });
    pictures.push_back({ 48, 0, 0.5f, 0.5f, 0.625f, 0.625f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0 });

    for (const ext_drawing_picture& picture : pictures) {
        CHECK(Picture("DSlice", picture) == 1);

        // The same picture through all the sizes: only the size is set in between.
        for (const Rect& rect : sizes) {
            Run(("DSlice:SetWidth(" + std::to_string(rect.width) + ") DSlice:SetHeight(" + std::to_string(rect.height) + ")").c_str());
            ui.Frame();
            CHECK(Shows(ui, 80, rect, picture));
        }
    }

    // A scale of the frame scales the borders with the rest; the middle of a file whose borders fill it is still there.
    Run("DHold:SetScale(0.5) DSlice:SetPoint('BOTTOMLEFT', DRoot, 'BOTTOMLEFT', 200, 200) DSlice:SetWidth(200) DSlice:SetHeight(120)");
    CHECK(Picture("DSlice", WHOLE) == 1);
    ui.Frame();
    ext_drawing_picture half = WHOLE;
    half.scale = 2.5f;
    CHECK(Shows(ui, 80, { 100, 100, 100, 60 }, half));
    Run("DHold:SetScale(1) DSlice:SetPoint('BOTTOMLEFT', DRoot, 'BOTTOMLEFT', 100, 100) DSlice:SetWidth(0.00001) DSlice:SetHeight(60)");
    ui.Frame();
    Run("DSlice:SetWidth(100)");

    // The coordinates of the scripts are read and set as if nothing held in their place, and come back.
    Run("T_LEFT, T_TOP = DSlice:GetTexCoord()");
    CHECK(IsNear(static_cast<float>(Number("T_LEFT")), 0.1f) && IsNear(static_cast<float>(Number("T_TOP")), 0.2f));
    CHECK(s_drawing.set_picture(WidgetOfGlobal("DSlice"), nullptr) == 1);
    ui.Frame();
    const std::vector<CGxVertexPCT0> back = ui.Marked(80);
    CHECK(back.size() == 4 && !std::memcmp(back.data(), stock.data(), sizeof(CGxVertexPCT0) * 4));

    // Without a file there is nothing to compare the borders with: they are fitted once there is one.
    Run("DSlice:SetTexture(nil)");
    ext_drawing_picture wide = WHOLE;
    wide.margin_left = 12.0f;
    wide.margin_right = 4.0f;
    CHECK(Picture("DSlice", wide) == 1);
    ui.Frame();
    CHECK(ui.Marked(80).empty());
    Run("DSlice:SetTexture(1, 1, 1, 1)");
    ui.Frame();
    wide.margin_left = 6.0f;
    wide.margin_right = 2.0f;
    CHECK(Shows(ui, 80, { 100, 100, 100, 60 }, wide));

    Case("drawing: more pieces than a texture may have, and as many as it may");
    ClearLog();
    ext_drawing_picture small = { 48, EXT_PICTURE_REPEAT_X | EXT_PICTURE_REPEAT_Y, 0.0f, 0.0f, 0.5f, 0.5f, 0.0f, 0.0f, 0.0f, 0.0f, 0.5f, 0 };
    Run("DSlice:SetWidth(64) DSlice:SetHeight(64)");
    CHECK(Picture("DSlice", small) == 1);
    CHECK(ui.Frame().size() == 1 && ui.Marked(80).size() == 1024 * 16 && Shows(ui, 80, { 100, 100, 64, 64 }, small) && !Logged("DSlice"));
    Run("DSlice:SetWidth(66)");
    ui.Frame();
    ui.Frame();
    small.flags = 0;
    CHECK(Logged("DSlice") == 1 && Shows(ui, 80, { 100, 100, 66, 64 }, small));
    PrintLog("DSlice");
    // Numbers at the end of what they can be. Nothing is asked of the picture but that it is drawn.
    for (const float scale : { 1e-38f, 1e-6f, 1e6f, 3e38f }) {
        ext_drawing_picture odd = WHOLE;
        odd.scale = scale;

        for (const uint32_t flags : { 0u, 3u }) {
            odd.flags = flags;
            CHECK(Picture("DSlice", odd) == 1);
            ui.Frame();
            CHECK(Fills(ui.Marked(80), 100, 100, 66, 64));
        }

        odd = { 48, 3, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, scale, 0 };
        CHECK(Picture("DSlice", odd) == 1);
        ui.Frame();
        CHECK(Fills(ui.Marked(80), 100, 100, 66, 64));
    }

    // Three textures of a thousand pieces, all of them cut on both sides: more corners than one draw can number.
    small.flags = EXT_PICTURE_REPEAT_Y;
    small.bottom = 0.25f;
    small.scale = 0.2f;
    Run("DHold:Hide() DFrame('DThin', DRoot, 101, 100, 38, 400) for name, mark in pairs({ DLong1 = 81, DLong2 = 82, DLong3 = 83 }) do DPiece(name, mark, 100, 100, 40, 400):SetParent(DThin) end");
    CHECK(Picture("DLong1", small) == 1 && Picture("DLong2", small) == 1 && Picture("DLong3", small) == 1 && Clip("DThin", EXT_CLIP_OWN) == 1);
    const size_t draws = ui.Frame().size();
    printf("    3000 cut pieces: %zu draws, %zu corners\n", draws, ui.Marked(81).size() + ui.Marked(82).size() + ui.Marked(83).size());
    CHECK(draws == 3);

    for (const int mark : { 81, 82, 83 }) {
        CHECK(Shows(ui, mark, { 100, 100, 40, 400 }, small, 0.0f, {}, { 101, 100, 38, 400 }));
    }

    Case("drawing: slices of one file go in one draw, with the stock ones");
    {
        Run("DHold:Hide() DThin:Hide() DFrame('DMany', DRoot, 0, 0, 500, 500) for i = 1, 180 do local t = DTexture('DMany' .. i, DMany, 90) t:ClearAllPoints() t:SetPoint('BOTTOMLEFT', DRoot, 'BOTTOMLEFT', i, i) t:SetWidth(50) t:SetHeight(50) end");
        const size_t before = ui.Frame().size();
        const std::vector<CGxVertexPCT0> plain = ui.Marked(90);

        for (int i = 1; i <= 112; i++) {
            CHECK(Picture(("DMany" + std::to_string(i)).c_str(), WHOLE) == 1);
        }

        const size_t sliced = ui.Frame().size();
        printf("    180 textures: %zu draws, %zu with 112 in nine slices, %zu corners\n", before, sliced, ui.Marked(90).size());
        CHECK(before == 1 && sliced == 1 && ui.Marked(90).size() == 112 * 144 + 68 * 4);

        for (int i = 1; i <= 112; i++) {
            CHECK(s_drawing.set_picture(WidgetOfGlobal(("DMany" + std::to_string(i)).c_str()), nullptr) == 1);
        }

        CHECK(ui.Frame().size() == before && ui.Marked(90).size() == plain.size() && !std::memcmp(ui.Marked(90).data(), plain.data(), sizeof(CGxVertexPCT0) * plain.size()));
    }
}

void TurnCases() {
    Case("drawing: turned textures: slices, a gradient, a cut, a new size, the animations and SetRotation");
    Interface ui;
    Run(R"(DFrame('DHold', DRoot, 100, 100, 200, 200)
        function DPiece(name, mark, x, y, w, h)
            local texture = DTexture(name, DHold, mark)
            texture:ClearAllPoints() texture:SetPoint('BOTTOMLEFT', DRoot, 'BOTTOMLEFT', x, y) texture:SetWidth(w) texture:SetHeight(h)
            return texture
        end
        DPiece('DArrow', 80, 150, 150, 80, 40))");
    ui.Frame();
    const std::vector<CGxVertexPCT0> stock = ui.Marked(80);
    // An origin so far away that the corners would no longer be numbers is refused; the farthest one leaves them so.
    CHECK(Turn("DArrow", 0.1f, 10001.0f, 0.0f) == 0 && Turn("DArrow", 0.1f, 0.0f, -10001.0f) == 0 && Turn("DArrow", 0.1f, 3e38f, -3e38f) == 0 && !TextureOf("DArrow")->m_shape);
    CHECK(Turn("DArrow", 0.1f, -10000.0f, 10000.0f) == 1);
    ui.Frame();
    CHECK(ui.Marked(80).size() == 4 && std::ranges::all_of(ui.Marked(80), [](const CGxVertexPCT0& corner) { return std::isfinite(corner.p.x) && std::isfinite(corner.p.y); }));
    CHECK(Turn("DArrow", 0.25f, 0.5f, 0.5f) == 1);
    CHECK(ui.Frame().size() == 1 && ui.Marked(80).size() == 4 && Fills(ui.Marked(80), 170, 130, 40, 80));
    // Clockwise: the upper left corner of the file is now at the upper right.
    Interface::Seen seen = ui.At(80, 209, 209);
    CHECK(seen.count == 1 && seen.coordinate.x < 0.05f && seen.coordinate.y < 0.05f);
    seen = ui.At(80, 209, 131);
    CHECK(seen.count == 1 && seen.coordinate.x > 0.95f && seen.coordinate.y < 0.05f);

    // An animation of the scripts adds to it: a quarter back.
    const CSimpleTexture* arrow = TextureOf("DArrow");
    Run(R"(function DPlay(kind, method, ...)
            local group = DArrow:CreateAnimationGroup()
            local animation = group:CreateAnimation(kind)
            animation[method](animation, ...) animation:SetDuration(0.01) animation:SetEndDelay(3600)
            group:Play()
            return group
        end
        T_GROUP = DPlay('Rotation', 'SetDegrees', 90))");
    ui.Frame();
    ui.Frame();
    ui.Frame();
    CHECK(Fills(ui.Marked(80), 150, 150, 80, 40) && ui.At(80, 151, 189).coordinate.x < 0.05f && ui.At(80, 151, 189).coordinate.y < 0.05f);
    // A new size while it plays.
    Run("DArrow:SetWidth(100)");
    ui.Frame();
    CHECK(Fills(ui.Marked(80), 150, 150, 100, 40));
    Run("DArrow:SetWidth(80) T_GROUP:Stop() T_GROUP = DPlay('Scale', 'SetScale', 0.5, 0.5)");
    ui.Frame();
    ui.Frame();
    ui.Frame();
    CHECK(Fills(ui.Marked(80), 180, 150, 20, 40));
    Run("T_GROUP:Stop()");

    // The coordinates a script turns stay in the shape.
    Run("DArrow:SetRotation(0.7) T_X, T_Y = DArrow:GetTexCoord()");
    ui.Frame();
    CHECK(IsNear(ui.Marked(80)[0].tc.x, static_cast<float>(Number("T_X"))) && IsNear(ui.Marked(80)[0].tc.y, static_cast<float>(Number("T_Y"))) && Fills(ui.Marked(80), 170, 130, 40, 80));
    Run("DArrow:SetTexCoord(0, 1, 0, 1)");
    CHECK(Turn("DArrow", 1.0f, 0.5f, 0.5f) == 1);
    ui.Frame();
    CHECK(!arrow->m_shape && !std::memcmp(ui.Marked(80).data(), stock.data(), sizeof(CGxVertexPCT0) * 4));

    // Every angle and point, with and without slices, whole and cut on all sides; the gradient goes across the whole.
    Run("DArrow:SetGradientAlpha('HORIZONTAL', 0, 80 / 255, 0, 0, 1, 80 / 255, 0, 1) DFrame('DWindow', DRoot, 160, 145, 45, 50)");
    const Rect rect = { 150, 150, 80, 40 };
    const Rect window = { 160, 145, 45, 50 };

    for (const uint32_t flags : { 0u, 3u }) {
        ext_drawing_picture picture = WHOLE;
        picture.flags = flags;
        picture.scale = 1.7f;
        CHECK(Picture("DArrow", picture) == 1);

        for (const auto& [turns, origin] : { std::pair(0.0f, C2Vector(0.0f, 0.0f)), std::pair(0.131f, C2Vector(0.3f, 0.8f)), std::pair(-0.4f, C2Vector(0.5f, 0.5f)), std::pair(7.62f, C2Vector(1.2f, -0.3f)) }) {
            CHECK(Turn("DArrow", turns, origin.x, origin.y) == 1);
            Run("DArrow:SetParent(DHold)");
            ui.Frame();
            CHECK(Shows(ui, 80, rect, picture, turns, origin));
            Run("DArrow:SetParent(DWindow)");
            CHECK(Clip("DWindow", EXT_CLIP_OWN) == 1);
            ui.Frame();
            CHECK(Shows(ui, 80, rect, picture, turns, origin, window));
            const float angle = turns * 2.0f * 3.14159265f;

            // Along the middle, from the left to the right of the texture.
            for (float part = 0.013f; part < 1.0f; part += 0.0371f) {
                const float x = (part - origin.x) * rect.width;
                const float y = (0.503f - origin.y) * rect.height;
                const Interface::Seen at = ui.At(80, rect.x + origin.x * rect.width + x * std::cos(angle) - y * std::sin(angle), rect.y + rect.height - (origin.y * rect.height + x * std::sin(angle) + y * std::cos(angle)));
                CHECK(!at.count || (std::abs(at.color.r - static_cast<int>(part * 255.0f)) <= 2 && std::abs(at.color.a - static_cast<int>(part * 255.0f)) <= 2));
            }
        }
    }

    // One turned and sliced before it gets its size, and one after: the very same bytes. Two places of the layout.
    Run("DWindow:Hide() DPiece('DFirst', 81, 180, 200, 30, 30) DPiece('DSecond', 82, 180, 200, 95, 51)");
    CHECK(Picture("DFirst", WHOLE) == 1 && Turn("DFirst", 0.21f, 0.25f, 0.5f) == 1);
    ui.Frame();
    Run("DFirst:SetWidth(95) DFirst:SetHeight(51)");
    ui.Frame();
    CHECK(Picture("DSecond", WHOLE) == 1 && Turn("DSecond", 0.21f, 0.25f, 0.5f) == 1);
    ui.Frame();
    std::vector<CGxVertexPCT0> first = ui.Marked(81);
    const std::vector<CGxVertexPCT0> second = ui.Marked(82);

    for (CGxVertexPCT0& corner : first) {
        corner.c.g = 82;
    }

    CHECK(first.size() == 144 && first.size() == second.size() && !std::memcmp(first.data(), second.data(), sizeof(CGxVertexPCT0) * 144));
    CHECK(Shows(ui, 81, { 180, 200, 95, 51 }, WHOLE, 0.21f, { 0.25f, 0.5f }));
    // The rectangle itself does not turn.
    Run("T_WIDTH, T_LEFT = DFirst:GetWidth(), DFirst:GetLeft() - DRoot:GetLeft()");
    CHECK(std::fabs(Number("T_WIDTH") - 95) < 0.01 && std::fabs(Number("T_LEFT") - 180) < 0.01);
}

/// The draws of the newer program in the last frame.
std::vector<const Kept*> Looked(const std::vector<Kept>& draws) {
    std::vector<const Kept*> looked;

    for (const Kept& kept : draws) {
        if (!kept.vertices.empty()) {
            looked.push_back(&kept);
        }
    }

    return looked;
}

void MaskAnswerCases() {
    Case("drawing: the answers of masks, effects and of what a class draws");
    Interface ui;
    Run("DFrame('DOne', DRoot, 0, 0, 100, 100) for i = 1, 5 do DTexture('DT' .. i, DOne, i) end DOne:CreateFontString('DOneS'); DOne:CreateAnimationGroup('DOneG')");
    const uint64_t texture = WidgetOfGlobal("DT1");
    const auto list = [&]() { return TextureOf("DT1")->m_shape ? TextureOf("DT1")->m_shape->Masks().size() : 0; };
    CHECK(Masks("DT1", { "DT2" }) == 1 && list() == 1 && Masks("DT1", { "DT2", "DT3", "DT4" }) == 1 && list() == 3);
    // What is refused leaves the old list.
    CHECK(Masks("DT1", { "DT2", "DT3", "DT4", "DT5" }) == 0 && Masks("DT1", { "DT1" }) == 0 && Masks("DT1", { "DT2", "DT1" }) == 0 && Masks("DT1", { "DOne" }) == 0 && Masks("DT1", { "DOneS" }) == 0 && Masks("DT1", { "DT5", "DOneG" }) == 0);
    CHECK(Masks("DT1", { "DT5" }, 4, 0) == 0 && Masks("DT1", { "DT5" }, 0, 5) == 0 && s_drawing.set_masks(texture, nullptr, 1) == 0 && list() == 3 && !TextureOf("DT5")->m_shape);
    const ext_drawing_mask dead = { 0xFFFFFFFFFFFFFFFF, 0, 0 };
    CHECK(s_drawing.set_masks(texture, &dead, 1) == 0 && s_drawing.set_masks(texture, &dead, 0xFFFFFFFF) == 0 && list() == 3 && s_drawing.set_masks(texture, &dead, 0) == 1 && !TextureOf("DT1")->m_shape && !TextureOf("DT2")->m_shape);
    CHECK(Masks("DT1", { "DT2" }) == 1 && s_drawing.set_masks(texture, nullptr, 0) == 1 && s_drawing.set_masks(texture, nullptr, 0) == 1 && !TextureOf("DT1")->m_shape);

    const auto answer = [&](const auto& change) {
        ext_drawing_effect effect = { sizeof(ext_drawing_effect), 0, 0.2f, 0.3f, 0.4f, 0.5f, 0.1f, 0, 1.0f, 2.0f, 3.0f, 4.0f };
        change(effect);
        return s_drawing.set_effect(texture, &effect);
    };
    CHECK(answer([](auto&) {}) == 1);
    const TextureEffect kept = TextureOf("DT1")->m_shape->Effect();
    CHECK(answer([](auto& e) { e.struct_size = 47; }) == 0 && answer([](auto& e) { e.flags = 1; }) == 0 && answer([](auto& e) { e.zero = 1; }) == 0);

    for (float ext_drawing_effect::* member : { &ext_drawing_effect::grey, &ext_drawing_effect::sharp, &ext_drawing_effect::angle_from, &ext_drawing_effect::angle_to, &ext_drawing_effect::angle_soft, &ext_drawing_effect::soft_left, &ext_drawing_effect::soft_top, &ext_drawing_effect::soft_right, &ext_drawing_effect::soft_bottom }) {
        for (const float value : { NAN, INFINITY, -INFINITY, -0.001f }) {
            CHECK(answer([&](auto& e) { e.*member = value; }) == 0);
        }
    }

    CHECK(answer([](auto& e) { e.soft_top = 10001.0f; }) == 0 && answer([](auto& e) { e.grey = 1.001f; }) == 0 && answer([](auto& e) { e.angle_to = 1.25f; }) == 0 && kept == TextureOf("DT1")->m_shape->Effect());
    CHECK(answer([](auto& e) { e.struct_size = 200; e.soft_left = 900.0f; }) == 1 && Effect("DT1", {}) == 1 && !TextureOf("DT1")->m_shape && s_drawing.set_effect(texture, nullptr) == 1);

    // A sweep and slices, in both orders. A mere part of a file is not slices.
    ext_drawing_picture part = { 48, 0, 0.25f, 0.25f, 0.75f, 0.75f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0 };
    ext_drawing_picture repeated = part;
    repeated.flags = EXT_PICTURE_REPEAT_Y;
    CHECK(Picture("DT1", WHOLE) == 1 && Effect("DT1", { .from = 0.5f }) == 0 && Effect("DT1", { .grey = 0.5f }) == 1 && Picture("DT1", repeated) == 1 && Effect("DT1", { .to = 0.5f }) == 0);
    CHECK(Picture("DT1", part) == 1 && Effect("DT1", { .to = 0.5f }) == 1 && Picture("DT1", WHOLE) == 0 && Picture("DT1", repeated) == 0 && Picture("DT1", part) == 1 && TextureOf("DT1")->m_shape->Effect().to == 0.5f);
    CHECK(Effect("DT1", {}) == 1 && Picture("DT1", WHOLE) == 1 && s_drawing.set_picture(texture, nullptr) == 1 && !TextureOf("DT1")->m_shape);

    for (const uint64_t other : { WidgetOfGlobal("DOne"), WidgetOfGlobal("DOneS"), WidgetOfGlobal("DOneG"), uint64_t(0), uint64_t(0xFFFFFFFFFFFFFFFF) }) {
        CHECK(s_drawing.set_masks(other, nullptr, 0) == 0 && s_drawing.set_effect(other, nullptr) == 0 && s_drawing.set_own_drawing(other, 0) == 0 && s_drawing.set_own_drawing(other, 1) == 0);
    }

    CHECK(s_drawing.set_own_drawing(texture, 0) == 0);
    int answers = 0;
    std::thread([&]() { answers += Masks("DT1", {}) || s_drawing.set_effect(texture, nullptr) || s_drawing.set_own_drawing(WidgetOfGlobal("DOne"), 1); }).join();
    CHECK(!answers);
}

/// Where a place falls on a mask that lies in a rectangle, turned around its middle: 0 and 1 are its sides, y down.
C2Vector OnMask(const C3Vector& place, const Rect& mask, float turns = 0.0f) {
    const CRect& root = Interface::Object("DRoot")->m_rect;
    const float unit = (root.maxX - root.minX) / 500.0f;
    const float x = (place.x - root.minX) / unit - mask.x - mask.width * 0.5f;
    const float y = mask.y + mask.height * 0.5f - (place.y - root.minY) / unit;
    const float angle = turns * 2.0f * 3.14159265f;
    return C2Vector((x * std::cos(angle) + y * std::sin(angle)) / mask.width + 0.5f, (y * std::cos(angle) - x * std::sin(angle)) / mask.height + 0.5f);
}

/// All corners of a draw have the places of a mask, laid over a part of its file.
bool HasPlaces(const Kept& kept, size_t set, const Rect& mask, float turns = 0.0f, const CRect& part = { 0.0f, 0.0f, 1.0f, 1.0f }) {
    return std::ranges::all_of(kept.vertices, [&](const InterfaceVertex& vertex) {
        const C2Vector on = OnMask(vertex.place, mask, turns);
        const C2Vector wanted(std::lerp(part.minX, part.maxX, on.x), std::lerp(part.minY, part.maxY, on.y));
        const C2Vector& is = vertex.coordinates[set];
        const bool good = std::fabs(is.x - wanted.x) < 0.0005f && std::fabs(is.y - wanted.y) < 0.0005f;

        if (!good) {
            printf("    %.4f, %.4f in place of %.4f, %.4f\n", is.x, is.y, wanted.x, wanted.y);
        }

        return good;
    });
}

/// Textures of one frame, each with a place of its own.
constexpr const char* PIECES = R"(DFrame('DHold', DRoot, 0, 0, 500, 500) DFrame('DMasks', DRoot, 0, 0, 500, 500)
    function DPiece(name, mark, x, y, w, h, frame)
        local texture = DTexture(name, frame or DHold, mark)
        texture:ClearAllPoints() texture:SetPoint('BOTTOMLEFT', DRoot, 'BOTTOMLEFT', x, y) texture:SetWidth(w) texture:SetHeight(h)
        return texture
    end)";

/// The sides of a mask fall on those of its rectangle: a rule for what is beside it holds nowhere inside.
void MaskSideCases(Interface& ui) {
    CSimpleTexture* const round = TextureOf("DRound");
    // A colour of its own, for a file that nothing else has: 8 by 8 pixels.
    Run("DRound:SetTexture(0.2, 0.4, 0.6, 1)");
    CTexture* const file = std::bit_cast<CTexture*>(round->m_texture);
    CHECK(file->gxWidth == 8 && file->gxHeight == 8);
    CTextureAtlas atlas;
    constexpr int32_t BLOCK = 2 * 8 + 3;
    constexpr float HALF_PIXEL = 0.5f / 8.0f;

    for (const bool isOnAtlas : { false, true }) {
        file->atlas = isOnAtlas ? &atlas : nullptr;
        file->atlasBlockIndex = BLOCK;
        const auto onCard = [&](float left, float top, float right, float bottom) {
            const float scale = isOnAtlas ? 0.125f : 1.0f;
            const C2Vector offset(isOnAtlas ? 0.375f : 0.0f, isOnAtlas ? 0.25f : 0.0f);
            return CRect(scale * top + offset.y, scale * left + offset.x, scale * bottom + offset.y, scale * right + offset.x);
        };
        const float end = isOnAtlas ? HALF_PIXEL : 0.0f;

        for (const uint32_t rule : { EXT_MASK_NOTHING_SHOWS, EXT_MASK_ALL_SHOWS }) {
            CHECK(Masks("DIcon", { "DRound" }, rule, rule) == 1);
            const auto isAtSides = [&](const char* coordinates, const CRect& corners, const CRect& rectangle) {
                Run((std::string("DRound:SetTexCoord(") + coordinates + ")").c_str());
                const Kept& kept = *Looked(ui.Frame()).at(0);
                const ModernPrograms::InterfaceSides& is = kept.looked.look.mask[0].rectangle;
                return IsNear(is.left, rectangle.minX) && IsNear(is.top, rectangle.minY) && IsNear(is.right, rectangle.maxX) && IsNear(is.bottom, rectangle.maxY) && HasPlaces(kept, 1, { 110, 90, 90, 30 }, 0.0f, corners);
            };
            // `corners` runs from the upper left of the mask to its lower right.
            const CRect whole = onCard(end, end, 1.0f - end, 1.0f - end);
            CHECK(isAtSides("0, 1, 0, 1", whole, whole));
            const CRect part = onCard(0.25f + HALF_PIXEL, 0.5f + HALF_PIXEL, 0.75f - HALF_PIXEL, 1.0f - end);
            CHECK(isAtSides("0.25, 0.75, 0.5, 1", part, part));
            CHECK(isAtSides("0.75, 0.25, 0.5, 1", CRect(part.minY, part.maxX, part.maxY, part.minX), part));
            CHECK(isAtSides("0.75, 0.25, 1, 0.5", CRect(part.maxY, part.maxX, part.minY, part.minX), part));

            // Turned by a quarter: to the right on the screen is up in the file.
            Run("DRound:SetTexCoord(0.25, 1, 0.75, 1, 0.25, 0.5, 0.75, 0.5)");
            const Kept& kept = *Looked(ui.Frame()).at(0);
            CHECK(std::ranges::all_of(kept.vertices, [&](const InterfaceVertex& vertex) {
                const C2Vector on = OnMask(vertex.place, { 110, 90, 90, 30 });
                const C2Vector& is = vertex.coordinates[1];
                return std::fabs(is.x - std::lerp(part.minX, part.maxX, on.y)) < 0.0005f && std::fabs(is.y - std::lerp(part.maxY, part.minY, on.x)) < 0.0005f;
            }));
        }

        // Past its file the coordinates go through as they are.
        Run("DRound:SetTexCoord(-1, 2, -1, 2)");
        CHECK(HasPlaces(*Looked(ui.Frame()).at(0), 1, { 110, 90, 90, 30 }, 0.0f, onCard(-1.0f, -1.0f, 2.0f, 2.0f)));
    }

    file->atlas = nullptr;
    Run("DRound:SetTexture(1, 1, 1, 1) DRound:SetTexCoord(0, 1, 0, 1)");
    CHECK(Masks("DIcon", { "DRound" }, EXT_MASK_ALL_SHOWS, EXT_MASK_LAST_PIXEL) == 1);
}

void MaskCases() {
    Case("drawing: masks: their places, slices, turns and cuts, hidden ones, and equal looks in one draw");
    Interface ui;
    KeepingRenderer& renderer = ui.Renderer();
    Run(PIECES);
    Run("DPiece('DIcon', 80, 100, 100, 80, 40) DPiece('DRound', 90, 110, 90, 60, 60, DMasks) DPiece('DOther', 91, 100, 100, 80, 40, DMasks)");
    const std::vector<Kept> stock = ui.Frame();
    const std::vector<CGxVertexPCT0> plain = ui.Marked(80);
    CHECK(plain.size() == 4 && ui.Marked(90).size() == 4 && Looked(stock).empty());

    // Without the program the texture is drawn the stock way, and its mask is not.
    CHECK(Masks("DIcon", { "DRound" }) == 1);
    ui.Frame();
    CHECK(ui.Marked(80).size() == 4 && !std::memcmp(ui.Marked(80).data(), plain.data(), sizeof(CGxVertexPCT0) * 4) && ui.Marked(90).empty() && ui.Marked(91).size() == 4 && !renderer.m_tries);
    renderer.m_hasPrograms = true;
    std::vector<const Kept*> looked = Looked(ui.Frame());
    CHECK(looked.size() == 1 && ui.Marked(80).size() == 4 && ui.Marked(90).empty() && Fills(ui.Marked(80), 100, 100, 80, 40));
    CHECK(looked[0]->looked.look.masks == 1 && looked[0]->looked.masks[0] && looked[0]->looked.picture && looked[0]->looked.blend == InterfaceBlend::Over && looked[0]->looked.look.mask[0].across == ModernPrograms::InterfaceOutside::NothingShows && HasPlaces(*looked[0], 1, { 110, 90, 60, 60 }));
    // It has no more room for looks, or does not draw this one: never lost.
    renderer.m_left = 0;
    CHECK(Looked(ui.Frame()).empty() && ui.Marked(80).size() == 4 && ui.Marked(90).empty());
    renderer.m_left = 1000;

    // The mask moves, turns and has slices: read at each draw, though nobody touches the texture.
    Run("DRound:SetWidth(90) DRound:SetHeight(30)");
    CHECK(Turn("DRound", 0.13f, 0.5f, 0.5f) == 1 && HasPlaces(*Looked(ui.Frame())[0], 1, { 110, 90, 90, 30 }, 0.13f));
    ext_drawing_picture picture = { 48, EXT_PICTURE_REPEAT_X, 0.75f, 0.0f, 0.25f, 1.0f, 1.0f, 2.0f, 2.0f, 3.0f, 5.0f, 0 };
    CHECK(Picture("DRound", picture) == 1);
    looked = Looked(ui.Frame());
    const ModernPrograms::InterfaceSlices slices = looked[0]->looked.look.mask[0].slices;
    printf("    drawn %g, %g, times %g, %g, borders %g, %g, %g, %g\n", slices.drawnAcross, slices.drawnDown, slices.timesAcross, slices.timesDown, slices.borders.left, slices.borders.top, slices.borders.right, slices.borders.bottom);
    // Mirrored: the part is upright, its borders change sides, and the coordinates go the other way.
    CHECK(slices.on && slices.repeats && IsNear(slices.drawnAcross, 18) && IsNear(slices.drawnDown, 6) && IsNear(slices.timesAcross, 15) && slices.timesDown == 1 && slices.borders.left == 2 && slices.borders.right == 1 && slices.borders.top == 2 && slices.borders.bottom == 3);
    CHECK(slices.part.left == 0.25f && slices.part.right == 0.75f && HasPlaces(*looked[0], 1, { 110, 90, 90, 30 }, 0.13f, { 0.0f, 0.75f, 1.0f, 0.25f }));
    CHECK(s_drawing.set_picture(WidgetOfGlobal("DRound"), nullptr) == 1 && Turn("DRound", 0.0f, 0.0f, 0.0f) == 1);

    // A part of a sheet keeps half a pixel from its neighbours; coordinates on their side change the axes.
    Run("DRound:SetTexCoord(0, 0.5, 0.5, 1)");
    CHECK(Masks("DIcon", { "DRound" }, EXT_MASK_ALL_SHOWS, EXT_MASK_LAST_PIXEL) == 1);
    looked = Looked(ui.Frame());
    ModernPrograms::InterfaceMask mask = looked[0]->looked.look.mask[0];
    CHECK(mask.rectangle.left == 0.0f && mask.rectangle.right == 0.4375f && mask.rectangle.top == 0.5625f && mask.rectangle.bottom == 1.0f && mask.across == ModernPrograms::InterfaceOutside::AllShows && mask.down == ModernPrograms::InterfaceOutside::LastPixel);
    // Across, the rule begins at the sides of the mask. Down, the last pixel goes on, and the picture stays where it is drawn.
    CHECK(HasPlaces(*looked[0], 1, { 110, 90, 90, 30 }, 0.0f, { 0.5f, 0.0f, 1.0f, 0.4375f }));
    Run("DRound:SetTexCoord(0, 1, 1, 1, 0, 0, 1, 0)");
    mask = Looked(ui.Frame())[0]->looked.look.mask[0];
    CHECK(mask.rectangle.left == 0.0f && mask.rectangle.bottom == 1.0f && mask.across == ModernPrograms::InterfaceOutside::LastPixel && mask.down == ModernPrograms::InterfaceOutside::AllShows);
    Run("DRound:SetTexCoord(0, 1, 0, 1)");
    MaskSideCases(ui);

    // An animation of the scripts moves the mask alone.
    Run("T_GROUP = DRound:CreateAnimationGroup() local a = T_GROUP:CreateAnimation('Translation') a:SetOffset(20, -10) a:SetDuration(0.01) a:SetEndDelay(3600) T_GROUP:Play()");
    ui.Frame();
    ui.Frame();
    CHECK(HasPlaces(*Looked(ui.Frame())[0], 1, { 130, 80, 90, 30 }) && Fills(ui.Marked(80), 100, 100, 80, 40));
    Run("T_GROUP:Stop()");

    // Cut by a frame, turned, in slices, with a colour across: each corner still knows its place on every mask.
    Run("DFrame('DWindow', DRoot, 105, 105, 41, 23) DIcon:SetParent(DWindow) DIcon:SetGradientAlpha('HORIZONTAL', 0, 80 / 255, 0, 0, 1, 80 / 255, 0, 1)");
    ext_drawing_picture tiles = WHOLE;
    tiles.flags = 3;
    CHECK(Clip("DWindow", EXT_CLIP_OWN) == 1 && Masks("DIcon", { "DRound", "DOther" }) == 1 && Picture("DIcon", tiles) == 1 && Turn("DIcon", 0.04f, 0.3f, 0.6f) == 1);
    looked = Looked(ui.Frame());
    CHECK(looked.size() == 1 && Shows(ui, 80, { 100, 100, 80, 40 }, tiles, 0.04f, { 0.3f, 0.6f }, { 105, 105, 41, 23 }) && HasPlaces(*looked[0], 1, { 110, 90, 90, 30 }) && HasPlaces(*looked[0], 2, { 100, 100, 80, 40 }) && ui.Marked(91).empty());
    CHECK(Clip("DWindow", 0) == 1 && s_drawing.set_picture(WidgetOfGlobal("DIcon"), nullptr) == 1 && Turn("DIcon", 0.0f, 0.0f, 0.0f) == 1);

    // A hidden mask hides nothing, by itself or with its frame; out of all lists it is drawn.
    Run("DRound:Hide()");
    CHECK(Looked(ui.Frame())[0]->looked.look.masks == 1);
    Run("DRound:Show() DMasks:Hide()");
    CHECK(Looked(ui.Frame()).empty() && ui.Marked(80).size() == 4);
    Run("DMasks:Show() DIcon:SetVertexColor(1, 80 / 255, 1)");
    CHECK(Looked(ui.Frame())[0]->looked.look.masks == 2 && Masks("DIcon", { "DOther" }) == 1);
    ui.Frame();
    CHECK(ui.Marked(90).size() == 4 && ui.Marked(91).empty() && Masks("DIcon", {}) == 1);
    const std::vector<Kept>& back = ui.Frame();
    CHECK(back.size() == stock.size() && Looked(back).empty() && !TextureOf("DIcon")->m_shape && !TextureOf("DRound")->m_shape && ui.Marked(91).size() == 4);

    // The largest numbers there are, and a mask of next to no size: what is drawn stays a number, which the program checks.
    CHECK(Masks("DIcon", { "DRound" }) == 1 && Effect("DIcon", { .sharp = 1, .soft = 1, .left = 10000, .top = 10000, .right = 10000, .bottom = 10000 }) == 1);

    for (const char* size : { "DRound:SetWidth(1e-20)", "DRound:SetWidth(1e-30) DRound:SetHeight(1e-30)", "DRound:SetWidth(1e30)", "DRound:SetWidth(1e38) DRound:SetHeight(1e38)", "DIcon:SetTexCoord(0, 1e-30, 0, 1e-30)" }) {
        Run(size);
        CHECK(Looked(ui.Frame()).size() == 1);
    }

    Run("DRound:SetWidth(90) DRound:SetHeight(30) DIcon:SetTexCoord(0, 1, 0, 1)");
    CHECK(Masks("DIcon", {}) == 1 && Effect("DIcon", {}) == 1);

    // Added is a blend of the program, multiplied is not.
    CHECK(Masks("DIcon", { "DRound" }) == 1);
    Run("DIcon:SetBlendMode('ADD')");
    CHECK(Looked(ui.Frame())[0]->looked.blend == InterfaceBlend::Added);
    Run("DIcon:SetBlendMode('MOD')");
    CHECK(Looked(ui.Frame()).empty() && ui.Marked(80).size() == 4 && ui.Marked(90).empty());
    Run("DHold:Hide() DWindow:Hide() DMasks:Hide()");

    // Twelve round icons, a mask each: one draw. With a mask of its own size each: the same. Two effects: two.
    Run("DFrame('DBar', DRoot, 0, 0, 500, 500) for i = 1, 12 do DPiece('DB' .. i, 60, i * 37.3, 200.7, 36, 36, DBar) DPiece('DM' .. i, 61, i * 37.3, 200.7, 36, 36, DBar) DPiece('DP' .. i, 62, i * 37.3, 100, 36, 36, DBar) end");
    ui.Frame();
    const size_t before = ui.Frame().size();
    ext_drawing_picture rim = WHOLE;
    rim.scale = 1.3f;

    for (int i = 1; i <= 12; i++) {
        const std::string number = std::to_string(i);
        CHECK(Masks(("DB" + number).c_str(), { ("DM" + number).c_str() }) == 1 && Picture(("DM" + number).c_str(), rim) == 1);
    }

    const std::vector<Kept>& bar = ui.Frame();
    printf("    12 round icons: %zu draws, %zu of them of the newer program, %zu without masks\n", bar.size(), Looked(bar).size(), before);
    CHECK(before == 1 && bar.size() == 2 && Looked(bar).size() == 1 && Looked(bar)[0]->vertices.size() == 48 && ui.Marked(61).empty() && ui.Marked(62).size() == 48);
    CHECK(Effect("DB3", { .grey = 0.5f }) == 1 && Effect("DB9", { .grey = 0.5f }) == 1 && Looked(ui.Frame()).size() == 2);
    // The order of the sub-levels holds between the two programs.
    CHECK(SubLevel("DB3", 5) == 1 && SubLevel("DP1", 6) == 1 && SubLevel("DB9", 7) == 1);
    ui.Frame();
    CHECK(ui.Order() == std::vector<int>({ 62, 60, 62, 60 }) && Looked(ui.Frame()).size() == 3);
    // Refused in the middle, each is still where it was.
    renderer.m_left = 1;
    ui.Frame();
    CHECK(ui.Order() == std::vector<int>({ 62, 60, 62, 60 }) && ui.Marked(60).size() == 48 && ui.Marked(61).empty());
    renderer.m_left = 1000;

    Case("drawing: a picture of too many pieces is one shape of the newer program");
    Run("DBar:Hide() DHold:Show() DPiece('DTiles', 70, 100, 100, 66, 64)");
    ClearLog();
    ext_drawing_picture small = { 48, EXT_PICTURE_REPEAT_X | EXT_PICTURE_REPEAT_Y, 0.0f, 0.0f, 0.5f, 0.5f, 0.0f, 0.0f, 0.0f, 0.0f, 0.5f, 0 };
    CHECK(Picture("DTiles", small) == 1);
    looked = Looked(ui.Frame());
    CHECK(looked.size() == 1 && looked[0]->vertices.size() == 4 && !Logged("DTiles"));
    CHECK(IsNear(looked[0]->looked.look.slices.timesAcross, 33) && IsNear(looked[0]->looked.look.slices.timesDown, 32) && looked[0]->looked.look.slices.part.right == 0.5f && looked[0]->vertices[3].coordinates[0].x == 0.5f);
    small.scale = 1.0f;
    CHECK(Picture("DTiles", small) == 1 && Looked(ui.Frame()).empty() && ui.Marked(70).size() > 4);
}

void EffectCases() {
    Case("drawing: a sweep on a cut, a mirrored, a turned texture; grey, sharp pixels and soft edges");
    Interface ui;
    KeepingRenderer& renderer = ui.Renderer();
    renderer.m_hasPrograms = true;
    Run(PIECES);
    Run("DFrame('DWindow', DRoot, 100, 100, 30, 80) DPiece('DIcon', 80, 100, 100, 80, 40, DWindow)");
    const auto look = [&]() { return Looked(ui.Frame()).at(0)->looked.look; };
    const auto isSwept = [](const ModernPrograms::InterfaceSides& swept, float left, float top, float right, float bottom) { return IsNear(swept.left, left) && IsNear(swept.top, top) && IsNear(swept.right, right) && IsNear(swept.bottom, bottom); };

    // The numbers go through as they are, and the middle is that of the whole texture when half of it is cut away.
    CHECK(Effect("DIcon", { .from = 0.9f, .to = 0.1f, .soft = 0.02f }) == 1 && Clip("DWindow", EXT_CLIP_OWN) == 1);
    ModernPrograms::InterfaceLook now = look();
    CHECK(IsNear(now.from, 0.9f) && IsNear(now.to, 1.1f) && IsNear(now.softEnds, 0.02f) && isSwept(now.swept, 0, 0, 1, 1) && Fills(ui.Marked(80), 100, 100, 30, 40));

    // What a script does to the coordinates does not move the hand of the clock: a part, a mirror, a quarter, any angle.
    struct {
        const char* script;
        float turns;
        std::array<float, 4> swept;
    } const COORDINATES[] = {
        { "DIcon:SetTexCoord(0.25, 0.75, 0.5, 1)", 0.0f, { 0.25f, 0.5f, 0.75f, 1.0f } },
        { "DIcon:SetTexCoord(1, 0, 0, 1)", 0.0f, { 1, 0, 0, 1 } },
        { "DIcon:SetTexCoord(0, 1, 1, 1, 0, 0, 1, 0)", 0.75f, { 0, 0, 1, 1 } },
        { "DIcon:SetRotation(0.7)", 0.7f / 6.2831853f, { -0.2071068f, -0.2071068f, 1.2071068f, 1.2071068f } },
    };

    for (const auto& [script, turns, swept] : COORDINATES) {
        Run(script);
        CHECK(Effect("DIcon", { .from = 0.1f, .to = 0.35f }) == 1);
        now = look();
        const float from = 0.1f + turns;
        printf("    %s: %.4f to %.4f\n", script, now.from, now.to);
        CHECK(IsNear(now.from, from - std::floor(from)) && IsNear(now.to - now.from, 0.25f) && isSwept(now.swept, swept[0], swept[1], swept[2], swept[3]));
        // On the screen: every corner is as far after the start as where it stands around the middle of the texture says.
        const auto around = [](float x, float y) { return std::atan2(x - 0.5f, 0.5f - y) / 6.2831853f; };

        for (const InterfaceVertex& vertex : Looked(ui.Frame())[0]->vertices) {
            const C2Vector place = OnMask(vertex.place, { 100, 100, 80, 40 });
            const C2Vector& is = vertex.coordinates[0];
            const float inPicture = around((is.x - now.swept.left) / (now.swept.right - now.swept.left), (is.y - now.swept.top) / (now.swept.bottom - now.swept.top));
            const float off = inPicture - now.from - (around(place.x, place.y) - 0.1f);
            CHECK(std::fabs(off - std::round(off)) < 0.0005f);
        }
    }

    // Upside down is mirrored and turned by a half, for the same picture.
    Run("DIcon:SetTexCoord(0, 1, 1, 0)");
    now = look();
    CHECK(IsNear(now.from, 0.6f) && isSwept(now.swept, 1, 0, 0, 1));
    Run("DIcon:SetTexCoord(0, 1, 0, 1)");
    ext_drawing_picture part = { 48, 0, 0.5f, 0.0f, 1.0f, 0.5f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0 };
    CHECK(Picture("DIcon", part) == 1 && isSwept(look().swept, 0.5f, 0, 1, 0.5f) && s_drawing.set_picture(WidgetOfGlobal("DIcon"), nullptr) == 1);
    CHECK(Effect("DIcon", { .from = 0.3f, .to = 0.3f }) == 1 && look().to == look().from);

    // Soft edges have the sides of the whole texture, in the lengths of the layout. A turned one has none.
    const CRect& root = Interface::Object("DRoot")->m_rect;
    const float unit = (root.maxX - root.minX) / 500.0f;
    CHECK(Effect("DIcon", { .left = 5, .bottom = 7 }) == 1);
    now = look();
    CHECK(IsNear(now.soft.left, 5 * unit) && now.soft.top == 0 && IsNear(now.soft.bottom, 7 * unit) && IsNear(now.sides.left, root.minX + 100 * unit) && IsNear(now.sides.bottom, root.minY + 100 * unit));
    Run("DWindow:SetScale(2)");
    CHECK(IsNear(look().soft.left, 10 * unit));
    Run("DWindow:SetScale(1)");
    CHECK(Turn("DIcon", 0.1f, 0.5f, 0.5f) == 1 && Looked(ui.Frame()).empty() && ui.Marked(80).size() >= 3 && Turn("DIcon", 0.0f, 0.0f, 0.0f) == 1);

    // Sharp goes by the pixels one of the file covers, along the side where they are fewer.
    CHECK(Effect("DIcon", { .sharp = 1 }) == 1);
    const float whole = look().sharp;
    CHECK(Effect("DIcon", { .sharp = 0.5f }) == 1);
    const float half = look().sharp;
    const float covered = (1.0f - whole) / 2.0f;
    printf("    sharp: %g pixels for one, %g at a half\n", covered, half);
    CHECK(whole < -1.0f && half > whole && IsNear(half, 1.0f - 2.0f / ((1.0f + 1.0f / covered) / 2.0f)));

    // Grey: the numbers with the program, that of the scripts without it, beside a plain one of the same file.
    CGxShader stockGrey;
    stockGrey.loaded = 1;
    stockGrey.valid = 1;
    CGxShader* const found = CSimpleTexture::s_imageModePixelShaders[1];
    CSimpleTexture::s_imageModePixelShaders[1] = &stockGrey;
    CHECK(Clip("DWindow", 0) == 1 && Effect("DIcon", { .grey = 0.25f }) == 1 && look().grey == 0.25f);
    Run("DIcon:SetDesaturated(1)");
    CHECK(look().grey == 1.0f);
    Run("DIcon:SetDesaturated(nil) DPiece('DPlain', 81, 300, 300, 20, 20, DWindow)");
    renderer.m_hasPrograms = false;
    CHECK(ui.Frame().size() == 1 && ui.Frame()[0].shader != &stockGrey && Effect("DIcon", { .grey = 0.5f }) == 1);
    const std::vector<Kept>& drawn = ui.Frame();
    CHECK(drawn.size() == 2 && drawn[1].shader == &stockGrey && drawn[1].corners.size() == 4 && drawn[1].corners[0].c.g == 80 && drawn[0].shader != &stockGrey);
    CSimpleTexture::s_imageModePixelShaders[1] = found;
}

void MaskEndCases() {
    Case("drawing: masks and textures that die in every order");
    Interface ui;
    ui.Renderer().m_hasPrograms = true;
    Run(PIECES);
    const auto users = [](const char* name) { return TextureOf(name)->m_shape ? TextureOf(name)->m_shape->Masked().size() : 0; };
    Run("for i = 1, 4 do DPiece('DI' .. i, 40 + i, i * 50, 100, 40, 40) DPiece('DK' .. i, 50 + i, i * 50, 100, 40, 40, DMasks) end");
    CHECK(Masks("DI1", { "DK1", "DK2", "DK1" }) == 1 && Masks("DI2", { "DK1" }) == 1 && Masks("DI3", { "DK3", "DI4" }) == 1 && users("DK1") == 3);
    // One that has masks can be a mask, and two can be masks of each other.
    CHECK(Masks("DI4", { "DI3" }) == 1);
    ui.Frame();
    CHECK(Looked(ui.Frame()).size() == 2 && ui.Marked(43).empty() && ui.Marked(44).empty() && ui.Marked(54).size() == 4);
    delete TextureOf("DK1");
    CHECK(Looked(ui.Frame()).size() == 1 && TextureOf("DI1")->m_shape->Masks().size() == 1 && !TextureOf("DI2")->m_shape && ui.Marked(42).size() == 4);
    delete TextureOf("DI3");
    ui.Frame();
    CHECK(!TextureOf("DK3")->m_shape && !TextureOf("DI4")->m_shape && ui.Marked(53).size() == 4 && ui.Marked(44).size() == 4);
    // With the frame of the masks, then with that of the textures.
    delete Interface::Object("DMasks");
    CHECK(Looked(ui.Frame()).empty() && !TextureOf("DI1")->m_shape && ui.Marked(41).size() == 4);
    Run("DFrame('DMasks2', DRoot, 0, 0, 500, 500) DPiece('DN1', 60, 0, 0, 40, 40, DMasks2) DPiece('DN2', 61, 0, 0, 40, 40, DMasks2)");
    CHECK(Masks("DI1", { "DN1", "DN2" }) == 1 && Masks("DI2", { "DN1", "DI4" }) == 1 && Looked(ui.Frame()).size() == 1 && Looked(ui.Frame())[0]->vertices.size() == 8);
    delete Interface::Object("DHold");
    ui.Frame();
    CHECK(!TextureOf("DN1")->m_shape && !TextureOf("DN2")->m_shape && ui.Marked(60).size() == 4);
    // The rest goes with the interface, a list still in place.
    CHECK(Masks("DN1", { "DN2" }) == 1);
    ui.Frame();
}

/// A piece in a frame that is updated before that of the groups, one in a frame after it, and a group with an animation of the class
/// that does nothing by itself.
constexpr const char* ANIMATIONS = R"(DFrame('DEarly', DRoot, 0, 0, 500, 500) DEarly:SetFrameLevel(2)
    DFrame('DGroups', DRoot, 0, 0, 500, 500) DGroups:SetFrameLevel(5)
    DFrame('DLate', DRoot, 0, 0, 500, 500) DLate:SetFrameLevel(9)
    DPiece('DFirst', 80, 100, 100, 80, 40, DEarly) DPiece('DLast', 81, 200, 200, 80, 40, DLate) DPiece('DOwn', 82, 300, 300, 80, 40, DGroups)
    DText = DLate:CreateFontString('DText')
    function DAnim(name, group, duration, order, delay, last, kind)
        local animation = group:CreateAnimation(kind or 'Animation')
        animation:SetDuration(duration) animation:SetOrder(order or 1) animation:SetStartDelay(delay or 0) animation:SetEndDelay(last or 0)
        _G[name] = animation
        return animation
    end
    DGroup = DOwn:CreateAnimationGroup() DAnim('DA', DGroup, 1))";

using Four = std::array<float, 4>;

ext_drawing_animation Change(uint32_t property, const char* target, const Four& from, const Four& to, uint32_t flags = 0, float x = 0.5f, float y = 0.5f) {
    ext_drawing_animation change = { sizeof(ext_drawing_animation), property, target ? WidgetOfGlobal(target) : 0, {}, {}, x, y, flags, 0, 0, 0 };
    std::ranges::copy(from, change.from);
    std::ranges::copy(to, change.to);
    return change;
}

ext_drawing_animation Sheet(const char* target, uint32_t columns, uint32_t rows, uint32_t frames) {
    ext_drawing_animation change = Change(EXT_ANIMATE_FRAMES, target, {}, {});
    change.columns = columns;
    change.rows = rows;
    change.frames = frames;
    return change;
}

int Animate(const char* animation, const ext_drawing_animation& change) {
    return s_drawing.set_animation(WidgetOfGlobal(animation), &change);
}

int GiveBack(const char* animation) {
    return s_drawing.set_animation(WidgetOfGlobal(animation), nullptr);
}

int AlphaAt(Interface& ui, int mark, float x, float y) {
    // Beside the line where the two triangles of a middle meet.
    const Interface::Seen seen = ui.At(mark, x, y + 0.7f);
    return seen.count == 1 ? seen.color.a : -1;
}

void AnimationAnswerCases() {
    Case("drawing: the answers of animations and of the end of a group");
    Interface ui;
    Run(PIECES);
    Run(ANIMATIONS);
    Run("DOwnGroup = DGroups:CreateAnimationGroup() DAnim('DOnFrame', DOwnGroup, 1) DAnim('DAlpha', DGroup, 1, 1, 0, 0, 'Alpha')");
    const std::array<uint32_t, 8> all = { 1, 2, 3, 4, 5, 6, 7, 8 };
    const auto takes = [&](const char* target, uint32_t property) {
        ext_drawing_animation change = Sheet(target, 2, 2, 4);
        change.property = property;
        return Animate("DA", change) == 1;
    };

    for (const uint32_t property : all) {
        CHECK(takes("DFirst", property) && takes(nullptr, property));
        CHECK(takes("DText", property) == (property == EXT_ANIMATE_ALPHA || property == EXT_ANIMATE_MOVE || property == EXT_ANIMATE_COLOUR));
        const bool isOfFrames = property == EXT_ANIMATE_ALPHA || property == EXT_ANIMATE_SCALE || property == EXT_ANIMATE_MOVE || property == EXT_ANIMATE_TURN;
        CHECK(takes("DLate", property) == isOfFrames);
        // What the group is on is a frame here.
        ext_drawing_animation change = Sheet(nullptr, 2, 2, 4);
        change.property = property;
        CHECK((Animate("DOnFrame", change) == 1) == isOfFrames);
    }

    CHECK(!takes("DFirst", 0) && !takes("DFirst", 9) && !takes("DGroup", 1) && !takes("DA", 1));
    const auto answer = [&](uint32_t property, const auto& change) {
        ext_drawing_animation asked = Change(property, "DFirst", { 0.0f, 0.1f, 0.2f, 0.3f }, { 1.0f, 0.9f, 0.8f, 0.7f });
        asked.columns = 4;
        asked.rows = 2;
        asked.frames = 8;
        change(asked);
        return Animate("DA", asked);
    };
    CHECK(answer(1, [](auto&) {}) == 1 && answer(1, [](auto& a) { a.struct_size = 71; }) == 0 && answer(1, [](auto& a) { a.struct_size = 200; }) == 1);
    CHECK(answer(1, [](auto& a) { a.target = 0xFFFFFFFFFFFFFFFF; }) == 0 && answer(1, [](auto& a) { a.flags = 4; }) == 0 && answer(1, [](auto& a) { a.flags = 1; }) == 1);

    // The start is held for an alpha only.
    for (const uint32_t property : all) {
        const bool isAlpha = property == EXT_ANIMATE_ALPHA;
        CHECK(answer(property, [](auto& a) { a.flags = EXT_ANIMATION_HOLD_START; }) == isAlpha && answer(property, [](auto& a) { a.flags = EXT_ANIMATION_HOLD_START | EXT_ANIMATION_ADD; }) == isAlpha);
    }

    for (const uint32_t property : all) {
        const size_t used = property == EXT_ANIMATE_FRAMES ? 0 : (property == EXT_ANIMATE_COLOUR ? 4 : (property == EXT_ANIMATE_ALPHA || property == EXT_ANIMATE_TURN ? 1 : 2));

        for (size_t place = 0; place < 4; place++) {
            for (const float value : { NAN, INFINITY, -INFINITY, 10001.0f, -10001.0f }) {
                CHECK(answer(property, [&](auto& a) { a.from[place] = value; }) == (place >= used) && answer(property, [&](auto& a) { a.to[place] = value; }) == (place >= used));
            }

            const bool isColour = property == EXT_ANIMATE_ALPHA || property == EXT_ANIMATE_COLOUR;
            CHECK(answer(property, [&](auto& a) { a.from[place] = -0.5f; }) == (place >= used || !isColour) && answer(property, [&](auto& a) { a.from[place] = -0.5f; a.flags = EXT_ANIMATION_ADD; }) == 1);
        }

        const bool hasOrigin = property == EXT_ANIMATE_SCALE || property == EXT_ANIMATE_TURN;
        CHECK(answer(property, [](auto& a) { a.origin_x = NAN; }) != hasOrigin && answer(property, [](auto& a) { a.origin_y = 10001.0f; }) != hasOrigin);
    }

    CHECK(answer(6, [](auto& a) { a.columns = 0; }) == 0 && answer(6, [](auto& a) { a.rows = 0; }) == 0 && answer(6, [](auto& a) { a.frames = 0; }) == 0 && answer(6, [](auto& a) { a.frames = 9; }) == 0);
    CHECK(answer(6, [](auto& a) { a.columns = a.rows = 0x10000; a.frames = 0xFFFFFFFF; }) == 1);
    // A picture that is cut has no sweep.
    CHECK(Picture("DFirst", WHOLE) == 1 && answer(7, [](auto&) {}) == 0 && answer(5, [](auto&) {}) == 1 && s_drawing.set_picture(WidgetOfGlobal("DFirst"), nullptr) == 1);

    // What is refused leaves what was asked before.
    CHECK(answer(3, [](auto& a) { a.to[0] = 30.0f; a.to[1] = 0.0f; a.from[1] = 0.0f; }) == 1 && answer(3, [](auto& a) { a.to[0] = NAN; }) == 0);
    Run("DGroup:Play()");
    ui.Frame(0.5f);
    CHECK(Fills(ui.Marked(80), 115, 100, 80, 40));
    CHECK(GiveBack("DA") == 1 && GiveBack("DA") == 1);
    ui.Frame(0.0f);
    CHECK(Fills(ui.Marked(80), 100, 100, 80, 40) && !TextureOf("DFirst")->m_shape && !TextureOf("DFirst")->m_animated);
    Run("DGroup:Stop()");

    const uint64_t group = WidgetOfGlobal("DGroup");
    const uint64_t animation = WidgetOfGlobal("DA");
    CHECK(s_drawing.set_group_end(group, 1) == 1 && s_drawing.set_group_end(group, 2) == 0 && s_drawing.set_group_end(group, 3) == 0 && s_drawing.set_group_end(group, 0) == 1);

    for (const char* other : { "DGroups", "DFirst", "DText", "DGroup" }) {
        CHECK(s_drawing.set_animation(WidgetOfGlobal(other), nullptr) == 0);
    }

    for (const uint64_t other : { animation, WidgetOfGlobal("DGroups"), WidgetOfGlobal("DFirst"), uint64_t(0), uint64_t(0xFFFFFFFFFFFFFFFF) }) {
        CHECK(s_drawing.set_group_end(other, 0) == 0 && s_drawing.set_group_end(other, 1) == 0);
    }

    CHECK(s_drawing.set_animation(0, nullptr) == 0 && s_drawing.set_animation(0xFFFFFFFFFFFFFFFF, nullptr) == 0);
    int answers = 0;
    const ext_drawing_animation change = Change(EXT_ANIMATE_ALPHA, "DFirst", {}, {});
    std::thread([&]() { answers += s_drawing.set_animation(animation, &change) || s_drawing.set_animation(animation, nullptr) || s_drawing.set_group_end(group, 1) || s_drawing.set_group_end(group, 0); }).join();
    CHECK(!answers && !TextureOf("DFirst")->m_animated);
}

void AnimationValueCases() {
    Case("drawing: each property at 0, half and the end, on a target updated before the group and after it");
    Interface ui;
    ui.Renderer().m_hasPrograms = true;
    Run(PIECES);
    Run(ANIMATIONS);
    ui.Frame();

    struct Piece {
        const char* name;
        int mark;
        float x, y;
    };

    for (const Piece& piece : { Piece{ "DFirst", 80, 100, 100 }, Piece{ "DLast", 81, 200, 200 }, Piece{ "DOwn", 82, 300, 300 } }) {
        const std::vector<CGxVertexPCT0> stock = ui.Marked(piece.mark);
        CHECK(stock.size() == 4);
        // Plays the group, looks at the start, at half and at the end, and is back at the stock state in the frame that ends it.
        const auto plays = [&](const ext_drawing_animation& change, const auto& check) {
            CHECK(Animate("DA", change) == 1);
            Run("DGroup:Play()");
            ui.Frame(0.0f);
            check(0.0f);
            ui.Frame(0.5f);
            check(0.5f);
            Run("DA:SetEndDelay(1)");
            ui.Frame(0.75f);
            check(1.0f);
            Run("DA:SetEndDelay(0)");
            ui.Frame(1.0f);
            CHECK(Number("DGroup:IsPlaying() and 1 or 0") != 1);
            CHECK(ui.Marked(piece.mark).size() == 4 && !std::memcmp(ui.Marked(piece.mark).data(), stock.data(), sizeof(CGxVertexPCT0) * 4) && !TextureOf(piece.name)->m_shape && Looked(ui.Frame()).empty());
        };
        const float middleX = piece.x + 40.0f;
        const float middleY = piece.y + 20.0f;

        plays(Change(EXT_ANIMATE_ALPHA, piece.name, { 1.0f }, { 0.2f }), [&](float part) {
            const int wanted = static_cast<int>(std::lround(std::lerp(1.0f, 0.2f, part) * 255.0f));
            CHECK(std::abs(AlphaAt(ui, piece.mark, middleX, middleY) - wanted) <= 1);
            Run("T_ALPHA = " + std::string(piece.name) + ":GetAlpha()");
            CHECK(Number("T_ALPHA") == 1);
        });
        plays(Change(EXT_ANIMATE_SCALE, piece.name, { 1.0f, 1.0f }, { 2.0f, 3.0f }), [&](float part) {
            const float width = 80.0f * (1.0f + part);
            const float height = 40.0f * (1.0f + 2.0f * part);
            CHECK(Fills(ui.Marked(piece.mark), middleX - width * 0.5f, middleY - height * 0.5f, width, height));
        });
        plays(Change(EXT_ANIMATE_MOVE, piece.name, { -10.0f, 0.0f }, { 30.0f, 20.0f }), [&](float part) {
            CHECK(Fills(ui.Marked(piece.mark), piece.x + std::lerp(-10.0f, 30.0f, part), piece.y + 20.0f * part, 80, 40));
            Run("T_LEFT = " + std::string(piece.name) + ":GetLeft()");
            CHECK(std::fabs(Number("T_LEFT") - piece.x) < 0.01);
        });
        plays(Change(EXT_ANIMATE_TURN, piece.name, { 0.0f }, { 0.25f }, 0, 0.0f, 1.0f), [&](float part) {
            const float angle = part * 0.5f * 3.14159265f;
            // Around the lower left corner, clockwise: the lower right one goes down.
            const float left = 0.0f;
            const float right = 80.0f * std::cos(angle) + 40.0f * std::sin(angle);
            const float bottom = -80.0f * std::sin(angle);
            const float top = 40.0f * std::cos(angle);
            CHECK(Fills(ui.Marked(piece.mark), piece.x + left, piece.y + bottom, right, top - bottom));
        });
        plays(Change(EXT_ANIMATE_COORDINATES, piece.name, { 0.0f, 0.5f }, { 0.5f, -0.5f }), [&](float part) {
            for (const float at : { 0.1f, 0.3f, 0.45f, 0.7f, 0.9f }) {
                const Interface::Seen seen = ui.At(piece.mark, piece.x + 80.0f * at, piece.y + 40.0f * (1.0f - at));
                const float x = std::clamp(at + 0.5f * part, 0.0625f, 0.9375f);
                const float y = std::clamp(at + 0.5f - part, 0.0625f, 0.9375f);
                CHECK(seen.count == 1 && std::fabs(seen.coordinate.x - x) < 0.001f && std::fabs(seen.coordinate.y - y) < 0.001f);
            }

            CHECK(Fills(ui.Marked(piece.mark), piece.x, piece.y, 80, 40));
        });
        plays(Sheet(piece.name, 4, 2, 7), [&](float part) {
            const int cell = std::min(static_cast<int>(part * 7.0f), 6);
            const Interface::Seen first = ui.At(piece.mark, piece.x + 0.1f, piece.y + 39.9f);
            const Interface::Seen middle = ui.At(piece.mark, middleX, middleY);
            const float left = static_cast<float>(cell % 4) * 0.25f;
            const float top = static_cast<float>(cell / 4) * 0.5f;
            CHECK(std::fabs(middle.coordinate.x - left - 0.125f) < 0.001f && std::fabs(middle.coordinate.y - top - 0.25f) < 0.001f);
            CHECK(std::fabs(first.coordinate.x - left - 0.0625f) < 0.001f && std::fabs(first.coordinate.y - top - 0.0625f) < 0.001f);
        });
        plays(Change(EXT_ANIMATE_ANGLES, piece.name, { 0.0f, 0.0f }, { 0.25f, 1.0f }), [&](float part) {
            const std::vector<const Kept*> looked = Looked(ui.Frame(0.0f));
            CHECK(looked.size() == 1 && IsNear(looked[0]->looked.look.from, 0.25f * part) && IsNear(looked[0]->looked.look.to, part) && Fills(ui.Marked(piece.mark), piece.x, piece.y, 80, 40));
        });
        const float green = static_cast<float>(piece.mark) / 255.0f;
        plays(Change(EXT_ANIMATE_COLOUR, piece.name, { 1.0f, green, 1.0f, 1.0f }, { 0.0f, green, 0.2f, 0.4f }), [&](float part) {
            const Interface::Seen seen = ui.At(piece.mark, middleX, middleY + 1.0f);
            CHECK(seen.count == 1 && std::abs(seen.color.r - static_cast<int>(std::lround(255.0f * (1.0f - 0.8f * part)))) <= 1 && std::abs(seen.color.a - static_cast<int>(std::lround(255.0f * (1.0f - 0.6f * part)))) <= 1);
        });
    }

    // Added to what the target has.
    Run("DFirst:SetVertexColor(1, 80 / 255, 1, 0.5)");
    CHECK(Turn("DFirst", 0.25f, 0.5f, 0.5f) == 1);
    const auto halfway = [&](const ext_drawing_animation& change) {
        CHECK(Animate("DA", change) == 1);
        Run("DGroup:Stop() DGroup:Play()");
        ui.Frame(0.5f);
    };
    halfway(Change(EXT_ANIMATE_ALPHA, "DFirst", { 0.0f }, { 0.4f }, EXT_ANIMATION_ADD));
    CHECK(AlphaAt(ui, 80, 140, 120) == 179 && Fills(ui.Marked(80), 120, 80, 40, 80));
    halfway(Change(EXT_ANIMATE_ALPHA, "DFirst", { 0.0f }, { -1.0f }, EXT_ANIMATION_ADD));
    CHECK(AlphaAt(ui, 80, 140, 120) <= 1);
    halfway(Change(EXT_ANIMATE_TURN, "DFirst", { 0.0f }, { 0.5f }, EXT_ANIMATION_ADD));
    CHECK(Fills(ui.Marked(80), 100, 100, 80, 40) && ui.At(80, 179, 101).coordinate.x < 0.05f && ui.At(80, 179, 101).coordinate.y < 0.05f);
    // One that replaces stands in place of set_turn.
    halfway(Change(EXT_ANIMATE_TURN, "DFirst", { 0.0f }, { 0.0f }));
    CHECK(Fills(ui.Marked(80), 100, 100, 80, 40) && ui.At(80, 101, 139).coordinate.x < 0.05f && ui.At(80, 101, 139).coordinate.y < 0.05f);
    // The texture is made wider before it is turned.
    halfway(Change(EXT_ANIMATE_SCALE, "DFirst", { 2.0f, 1.0f }, { 2.0f, 1.0f }));
    CHECK(Fills(ui.Marked(80), 120, 40, 40, 160));
    Run("DGroup:Stop()");
    ui.Frame();
    CHECK(TextureOf("DFirst")->m_shape && AlphaAt(ui, 80, 140, 120) == 128 && Fills(ui.Marked(80), 120, 80, 40, 80) && Turn("DFirst", 0.0f, 0.0f, 0.0f) == 1 && !TextureOf("DFirst")->m_shape);
}

/// The four corners of a shape, upper left, lower left, upper right and lower right, in the units of the scripts.
bool HasCorners(Interface& ui, int mark, const std::array<C2Vector, 4>& wanted) {
    const CRect& root = Interface::Object("DRoot")->m_rect;
    const float unit = (root.maxX - root.minX) / 500.0f;
    const std::vector<CGxVertexPCT0> corners = ui.Marked(mark);
    const bool good = corners.size() == 4 && std::ranges::equal(corners, wanted, [&](const CGxVertexPCT0& corner, const C2Vector& place) { return std::fabs((corner.p.x - root.minX) / unit - place.x) < 0.02f && std::fabs((corner.p.y - root.minY) / unit - place.y) < 0.02f; });

    if (!good) {
        printf("    %zu corners:", corners.size());

        for (const CGxVertexPCT0& corner : corners) {
            printf(" %.2f, %.2f;", (corner.p.x - root.minX) / unit, (corner.p.y - root.minY) / unit);
        }

        printf("\n");
    }

    return good;
}

void CornerCases() {
    Case("drawing: moved corners: a turn, a gradient, a cut, a new size, the animations, and what holds them at rest");
    Interface ui;
    Run(PIECES);
    Run(ANIMATIONS);
    Run("DFrame('DWindow', DRoot, 180, 100, 200, 200) DPiece('DTile', 90, 150, 150, 80, 40, DEarly)");
    ui.Frame();
    const std::vector<CGxVertexPCT0> stock = ui.Marked(90);
    // A diamond: each corner goes to the middle of the side after it.
    constexpr std::array<float, 8> DIAMOND = { 40, 0, 0, 20, 0, -20, -40, 0 };
    const std::array<C2Vector, 4> diamond = { C2Vector(190, 190), C2Vector(150, 170), C2Vector(230, 170), C2Vector(190, 150) };
    CHECK(stock.size() == 4 && Corners("DTile", DIAMOND) == 1);
    ui.Frame();
    CHECK(HasCorners(ui, 90, diamond) && ui.At(90, 152, 188).count == 0 && ui.At(90, 190.5f, 171).count == 1);
    Run("T_WIDTH, T_LEFT = DTile:GetWidth(), DTile:GetLeft()");
    CHECK(std::fabs(Number("T_WIDTH") - 80) < 0.01 && std::fabs(Number("T_LEFT") - 150) < 0.01);

    // Each number is that of its own corner and way.
    for (int moved = 0; moved < 8; moved++) {
        std::array<float, 8> one = {};
        std::array<C2Vector, 4> wanted = { C2Vector(150, 190), C2Vector(150, 150), C2Vector(230, 190), C2Vector(230, 150) };
        one[moved] = 7.0f;
        (moved % 2 ? wanted[moved / 2].y : wanted[moved / 2].x) += 7.0f;
        CHECK(Corners("DTile", one) == 1);
        ui.Frame();
        CHECK(HasCorners(ui, 90, wanted));
    }

    // The turn takes the diamond around the middle of the rectangle, clockwise.
    CHECK(Corners("DTile", DIAMOND) == 1 && Turn("DTile", 0.25f, 0.5f, 0.5f) == 1);
    ui.Frame();
    CHECK(HasCorners(ui, 90, { C2Vector(210, 170), C2Vector(190, 210), C2Vector(190, 130), C2Vector(170, 170) }));
    CHECK(Turn("DTile", 0.0f, 0.0f, 0.0f) == 1);

    // The gradient goes from corner to corner, and a frame cuts the shape as it is drawn.
    Run("DTile:SetGradientAlpha('HORIZONTAL', 0, 90 / 255, 0, 0, 1, 90 / 255, 0, 1) DTile:SetParent(DWindow)");
    CHECK(Clip("DWindow", EXT_CLIP_OWN) == 1);
    ui.Frame();
    CHECK(ui.At(90, 175, 171).count == 0 && ui.At(90, 185, 171).count == 1 && std::abs(ui.At(90, 190, 170.3f).color.a - 128) <= 4 && ui.At(90, 229, 170.2f).color.a > 240 && ui.At(90, 182, 188).count == 0);
    CHECK(Clip("DWindow", 0) == 1);
    Run("DTile:SetGradientAlpha('HORIZONTAL', 1, 90 / 255, 1, 1, 1, 90 / 255, 1, 1) DTile:SetParent(DEarly)");

    // In units of the texture: a new size leaves them, its scale and that of its frame do not.
    Run("DTile:SetWidth(100)");
    ui.Frame();
    CHECK(HasCorners(ui, 90, { C2Vector(190, 190), C2Vector(150, 170), C2Vector(250, 170), C2Vector(210, 150) }));
    Run("DTile:SetWidth(80) DEarly:SetScale(2)");
    ui.Frame();
    std::vector<CGxVertexPCT0> grown = ui.Marked(90);
    CHECK(grown.size() == 4 && std::fabs(Bounds(grown).maxX - Bounds(grown).minX - 2.0f * (Bounds(stock).maxX - Bounds(stock).minX)) < 0.0001f);
    Run("DEarly:SetScale(1)");
    CHECK(s_drawing.set_scale(WidgetOfGlobal("DTile"), 0.5f) == 1);
    ui.Frame();
    grown = ui.Marked(90);
    CHECK(grown.size() == 4 && std::fabs(Bounds(grown).maxX - Bounds(grown).minX - 0.5f * (Bounds(stock).maxX - Bounds(stock).minX)) < 0.0001f && s_drawing.set_scale(WidgetOfGlobal("DTile"), 1.0f) == 1);

    // An animation of an extension, then one of the client: around the points they had.
    CHECK(Animate("DA", Change(EXT_ANIMATE_TURN, "DTile", { 0.25f }, { 0.25f }, 0, 0.5f, 0.5f)) == 1);
    Run("DGroup:Play()");
    ui.Frame(0.5f);
    CHECK(HasCorners(ui, 90, { C2Vector(210, 170), C2Vector(190, 210), C2Vector(190, 130), C2Vector(170, 170) }));
    Run(R"(DGroup:Stop() T_GROUP = DTile:CreateAnimationGroup() T_SCALE = T_GROUP:CreateAnimation('Scale')
        T_SCALE:SetScale(0.5, 0.5) T_SCALE:SetDuration(0.01) T_SCALE:SetEndDelay(3600) T_GROUP:Play())");
    ui.Frame();
    ui.Frame();
    ui.Frame();
    CHECK(HasCorners(ui, 90, { C2Vector(190, 180), C2Vector(170, 170), C2Vector(210, 170), C2Vector(190, 160) }));
    Run("T_GROUP:Stop()");

    // Whole pixels leave the shape where it is.
    CHECK(s_drawing.set_look(WidgetOfGlobal("DTile"), EXT_LOOK_WHOLE_PIXELS) == 1);
    ui.Frame();
    CHECK(HasCorners(ui, 90, diamond) && s_drawing.set_look(WidgetOfGlobal("DTile"), 0) == 1);

    // What goes by the rectangle holds them at rest, with the newer program and without it, and lets them go again.
    ext_drawing_picture sliced = WHOLE;
    sliced.flags = 3;
    ext_drawing_picture plain = { sizeof(ext_drawing_picture), 0, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0 };
    ext_drawing_picture repeated = plain;
    repeated.flags = EXT_PICTURE_REPEAT_X;

    for (const bool hasPrograms : { false, true }) {
        ui.Renderer().m_hasPrograms = hasPrograms;

        for (const ext_drawing_picture& picture : { WHOLE, sliced, repeated }) {
            CHECK(Picture("DTile", picture) == 1);
            ui.Frame();
            CHECK(Fills(ui.Marked(90), 150, 150, 80, 40) && ui.At(90, 152, 188).count == 1);
        }

        // A part of the file alone does not.
        CHECK(Picture("DTile", plain) == 1);
        ui.Frame();
        CHECK(Fills(ui.Marked(90), 150, 150, 80, 40) && ui.At(90, 152, 188).count == 0 && ui.At(90, 190.5f, 171).count == 1 && s_drawing.set_picture(WidgetOfGlobal("DTile"), nullptr) == 1);

        for (const Asked& effect : { Asked{ .from = 0.1f, .to = 0.6f }, Asked{ .left = 3.0f }, Asked{ .bottom = 3.0f } }) {
            CHECK(Effect("DTile", effect) == 1);
            ui.Frame();
            CHECK(HasCorners(ui, 90, { C2Vector(150, 190), C2Vector(150, 150), C2Vector(230, 190), C2Vector(230, 150) }));
        }

        CHECK(Effect("DTile", { .grey = 0.5f }) == 1);
        ui.Frame();
        CHECK(HasCorners(ui, 90, diamond) && s_drawing.set_effect(WidgetOfGlobal("DTile"), nullptr) == 1);
        ui.Frame();
        CHECK(HasCorners(ui, 90, diamond));
    }

    // As a mask it covers its rectangle; what has a mask keeps its own corners.
    Run("DPiece('DUnder', 91, 150, 150, 80, 40, DEarly)");
    CHECK(Masks("DUnder", { "DTile" }) == 1 && Corners("DUnder", { 40 }) == 1);
    ui.Frame();
    const C2Vector onMask = ui.At(91, 200, 160).onMask;
    CHECK(ui.Marked(90).empty() && std::fabs(onMask.x - 0.625f) < 0.001f && std::fabs(onMask.y - 0.75f) < 0.001f);
    CHECK(HasCorners(ui, 91, { C2Vector(190, 190), C2Vector(150, 150), C2Vector(230, 190), C2Vector(230, 150) }) && Masks("DUnder", {}) == 1);
    ui.Frame();
    CHECK(HasCorners(ui, 90, diamond));

    CHECK(s_drawing.set_corners(WidgetOfGlobal("DTile"), nullptr) == 1);
    ui.Frame();
    CHECK(!TextureOf("DTile")->m_shape && ui.Marked(90).size() == 4 && !std::memcmp(ui.Marked(90).data(), stock.data(), sizeof(CGxVertexPCT0) * 4));
}

void AnimationTimeCases() {
    Case("drawing: delays, orders, a pause, a hidden group, loops, both ends, and several animations on one target");
    Interface ui;
    Run(PIECES);
    Run(ANIMATIONS);
    const auto left = [&]() {
        const CRect rect = Bounds(ui.Marked(80));
        const CRect& root = Interface::Object("DRoot")->m_rect;
        return (rect.minX - root.minX) / (root.maxX - root.minX) * 500.0f - 100.0f;
    };
    const auto isAt = [&](float step, float wanted) {
        ui.Frame(step);
        const bool good = ui.Marked(80).size() == 4 && std::fabs(left() - wanted) < 0.02f;

        if (!good) {
            printf("    %.3f in place of %.3f\n", left(), wanted);
        }

        return good;
    };
    const auto move = [](float from, float to, uint32_t flags = 0) { return Change(EXT_ANIMATE_MOVE, "DFirst", { from }, { to }, flags); };

    // Before its delay is over it stands at its start, then it goes, and it holds in its last delay.
    Run("DA:SetStartDelay(1) DA:SetEndDelay(1) DGroup:Play()");
    CHECK(Animate("DA", move(10, 20)) == 1 && isAt(0.5f, 10) && isAt(0.6f, 11) && isAt(0.4f, 15) && isAt(1.0f, 20) && isAt(0.4f, 20) && isAt(0.2f, 0));

    // Paused it stays, stopped it is gone; so it is when its own frame is hidden and shown.
    Run("DA:SetStartDelay(0) DA:SetEndDelay(0) DGroup:Play()");
    CHECK(isAt(0.3f, 13));
    Run("DGroup:Pause()");
    CHECK(isAt(0.3f, 13) && isAt(5.0f, 13));
    Run("DGroup:Play()");
    CHECK(isAt(0.1f, 14));
    Run("DGroups:Hide()");
    CHECK(isAt(0.3f, 14) && isAt(5.0f, 14));
    Run("DGroups:Show()");
    CHECK(isAt(0.1f, 15));
    // A hidden target goes on, and is where it should be once it is back.
    Run("DEarly:Hide()");
    ui.Frame(0.2f);
    CHECK(ui.Marked(80).empty());
    Run("DEarly:Show()");
    CHECK(isAt(0.0f, 17));
    Run("DGroup:Stop()");
    CHECK(isAt(0.0f, 0));
    // A new start, and a new change while it plays.
    Run("DGroup:Play()");
    CHECK(isAt(0.0f, 10) && isAt(0.5f, 15) && Animate("DA", move(0, 100)) == 1 && isAt(0.0f, 50) && Animate("DA", move(10, 20)) == 1);
    Run("DGroup:Stop() DA:SetSmoothProgress(0.7)");
    CHECK(isAt(0.0f, 0));

    // Loops, there and back.
    Run("DGroup:SetLooping('REPEAT') DGroup:Play()");
    CHECK(isAt(0.6f, 16) && isAt(0.6f, 12) && isAt(0.5f, 17));
    Run("DGroup:Stop() DGroup:SetLooping('BOUNCE') DGroup:Play()");
    CHECK(isAt(0.6f, 16) && isAt(0.6f, 18) && isAt(0.5f, 13) && isAt(0.5f, 12));
    Run("DGroup:Finish()");
    CHECK(isAt(0.2f, 14) && isAt(0.9f, 0));
    // On its way back it waits at the end of its time, where its delay was.
    Run("DA:SetStartDelay(1) DGroup:Play()");
    CHECK(isAt(0.5f, 10) && isAt(1.0f, 15) && isAt(1.0f, 15) && isAt(0.4f, 11) && isAt(0.6f, 10));
    Run("DGroup:Stop() DGroup:SetLooping('NONE') DA:SetStartDelay(0)");
    CHECK(isAt(0.0f, 0));

    // One after the other: what is through holds until the group ends. Of two that replace the last to begin holds.
    Run("DAnim('DB', DGroup, 1, 2) DAnim('DC', DGroup, 1, 3) DGroup:Play()");
    CHECK(Animate("DB", move(0, 100, EXT_ANIMATION_ADD)) == 1 && Animate("DC", move(50, 60)) == 1);
    CHECK(isAt(0.5f, 15) && isAt(1.0f, 70) && isAt(1.0f, 155) && isAt(1.0f, 0));
    // The same two in one order: the later start counts, whatever the list says.
    CHECK(GiveBack("DA") == 1 && GiveBack("DB") == 1 && GiveBack("DC") == 1);
    Run("DGroup = DOwn:CreateAnimationGroup() DAnim('DA', DGroup, 1, 1, 0.5) DAnim('DB', DGroup, 1) DAnim('DC', DGroup, 1, 1, 0.1) DGroup:Play()");
    CHECK(Animate("DA", move(10, 20)) == 1 && Animate("DB", move(0, 100, EXT_ANIMATION_ADD)) == 1 && Animate("DC", move(50, 60)) == 1);
    CHECK(isAt(0.4f, 53 + 40) && isAt(0.4f, 13 + 80));
    Run("DGroup:Stop() DA:SetStartDelay(0)");
    CHECK(GiveBack("DB") == 1 && GiveBack("DC") == 1);

    // Two groups: the one that began last holds, until it ends. What is added adds up.
    Run("DOther = DLast:CreateAnimationGroup() DAnim('DD', DOther, 1) DGroup:Play()");
    CHECK(Animate("DD", move(100, 200)) == 1 && isAt(0.2f, 12));
    Run("DOther:Play()");
    CHECK(isAt(0.1f, 110) && isAt(0.1f, 120));
    Run("DGroup:Stop() DGroup:Play()");
    CHECK(isAt(0.1f, 11));
    Run("DGroup:Stop()");
    CHECK(isAt(0.1f, 140) && Animate("DD", move(100, 200, EXT_ANIMATION_ADD)) == 1);
    Run("DGroup:Play()");
    CHECK(isAt(0.1f, 11 + 150));
    Run("DGroup:Stop() DOther:Stop()");
    CHECK(isAt(0.0f, 0));
    // Scales multiply.
    CHECK(Animate("DA", Change(EXT_ANIMATE_SCALE, "DFirst", { 2.0f, 1.0f }, { 2.0f, 1.0f })) == 1 && Animate("DD", Change(EXT_ANIMATE_SCALE, "DFirst", { 1.5f, 2.0f }, { 1.5f, 2.0f }, EXT_ANIMATION_ADD)) == 1);
    Run("DGroup:Play() DOther:Play()");
    ui.Frame(0.1f);
    CHECK(Fills(ui.Marked(80), 140 - 120, 120 - 40, 240, 80));
    Run("DGroup:Stop() DOther:Stop()");

    // One that goes to another group goes with its time, and with what that group is on.
    CHECK(Animate("DA", Change(EXT_ANIMATE_MOVE, nullptr, { 10.0f }, { 20.0f })) == 1);
    Run("DGroup:Play()");
    ui.Frame(0.5f);
    CHECK(Fills(ui.Marked(82), 315, 300, 80, 40) && Fills(ui.Marked(81), 200, 200, 80, 40));
    Run("DGroup:Stop() DA:SetParent(DOther) DOther:Play()");
    ui.Frame(0.5f);
    CHECK(Fills(ui.Marked(82), 300, 300, 80, 40) && Fills(ui.Marked(81), 215, 200, 80, 40));
    Run("DOther:Stop() DA:SetParent(DGroup)");

    // An animation of a class that does something does only what it is told.
    Run("DAnim('DClass', DGroup, 1, 1, 0, 0, 'Translation') DClass:SetOffset(40, 0) DGroup:Play()");
    CHECK(GiveBack("DA") == 1 && Animate("DClass", move(10, 20)) == 1);
    ui.Frame(0.5f);
    CHECK(Fills(ui.Marked(82), 300, 300, 80, 40) && Fills(ui.Marked(80), 115, 100, 80, 40) && GiveBack("DClass") == 1);
    ui.Frame(0.1f);
    CHECK(Fills(ui.Marked(82), 324, 300, 80, 40) && Fills(ui.Marked(80), 100, 100, 80, 40));
    Run("DGroup:Stop()");
    ui.Frame();
    CHECK(Fills(ui.Marked(82), 300, 300, 80, 40));
}

void AnimationAlphaCases() {
    Case("drawing: the alpha of a frame with all below it, of a text, and the alpha a group keeps at its end");
    Interface ui;
    Run(PIECES);
    Run(ANIMATIONS);
    Run(R"(DFrame('DWindow', DLate, 0, 0, 400, 400) DFrame('DChild', DWindow, 0, 0, 400, 400) DPiece('DIn', 85, 10, 10, 40, 40, DWindow) DPiece('DDeep', 86, 60, 10, 40, 40, DChild) DDeep:SetAlpha(0.5) DWindow:SetAlpha(0.8)
        function DEnds() DGroup:Play() end)");
    const auto alphas = [&](float step, int in, int deep) {
        ui.Frame(step);
        const int isIn = AlphaAt(ui, 85, 30, 30);
        const int isDeep = AlphaAt(ui, 86, 80, 30);
        const bool good = std::abs(isIn - in) <= 1 && std::abs(isDeep - deep) <= 1;

        if (!good) {
            printf("    %d, %d in place of %d, %d\n", isIn, isDeep, in, deep);
        }

        return good;
    };
    CHECK(alphas(0.0f, 204, 102) && Animate("DA", Change(EXT_ANIMATE_ALPHA, "DWindow", { 0.0f }, { 1.0f })) == 1);
    Run("DGroup:Play()");
    CHECK(alphas(0.0f, 0, 0) && alphas(0.5f, 128, 64));
    Run("T_READ = DWindow:GetAlpha() * 10 + DChild:GetEffectiveAlpha()");
    CHECK(std::fabs(Number("T_READ") - 8.8) < 0.01);
    // A frame that comes below it while it plays, and one that leaves.
    Run("DIn:SetParent(DEarly) DChild:SetParent(DEarly)");
    CHECK(alphas(0.0f, 255, 128));
    Run("DIn:SetParent(DWindow) DChild:SetParent(DWindow)");
    CHECK(alphas(0.0f, 128, 64) && alphas(0.6f, 204, 102));

    // Kept: a script reads it, changes it, and the group starts from it again.
    const uint64_t group = WidgetOfGlobal("DGroup");
    CHECK(s_drawing.set_group_end(group, EXT_GROUP_KEEP_ALPHA) == 1 && Animate("DA", Change(EXT_ANIMATE_ALPHA, "DWindow", { -0.1f }, { -0.4f }, EXT_ANIMATION_ADD)) == 1);
    Run("DEnds()");
    CHECK(alphas(0.5f, 140, 70) && alphas(0.6f, 102, 51) && alphas(1.0f, 102, 51));
    Run("T_READ = DWindow:GetAlpha()");
    CHECK(std::fabs(Number("T_READ") - 0.4) < 0.003);
    Run("DEnds()");
    CHECK(alphas(0.0f, 77, 38) && alphas(1.1f, 0, 0));
    Run("DWindow:SetAlpha(0.8)");
    CHECK(alphas(0.0f, 204, 102));
    // Stopped it keeps nothing.
    Run("DEnds()");
    CHECK(alphas(0.5f, 140, 70));
    Run("DGroup:Stop()");
    CHECK(alphas(0.0f, 204, 102));
    // What a script sets as it ends holds, and one that plays it again there starts from the kept one.
    Run("DGroup:SetScript('OnFinished', function() T_READ = DWindow:GetAlpha() DWindow:SetAlpha(0.6) end) DEnds()");
    CHECK(alphas(1.1f, 153, 77) && std::fabs(Number("T_READ") - 0.4) < 0.003);
    Run("T_COUNT = 0 DGroup:SetScript('OnFinished', function() T_COUNT = T_COUNT + 1 if T_COUNT == 1 then DGroup:Play() end end) DWindow:SetAlpha(1) DEnds()");
    // The rest of the time of that frame is already of the second time.
    CHECK(alphas(1.1f, 120, 60) && alphas(1.1f, 51, 26) && Number("T_COUNT") == 2);
    Run("DGroup:SetScript('OnFinished', nil) DWindow:SetAlpha(1)");

    // Of a texture; and of an alpha animation of the client, on a texture and on a frame.
    CHECK(Animate("DA", Change(EXT_ANIMATE_ALPHA, "DIn", { 1.0f }, { 0.25f })) == 1);
    Run("DAnim('DStock', DGroup, 1, 1, 0, 0, 'Alpha') DStock:SetChange(-0.5) DEnds()");
    ui.Frame(0.5f);

    CHECK(std::abs(AlphaAt(ui, 82, 340, 320) - 192) <= 1);
    CHECK(alphas(0.6f, 64, 128) && std::abs(AlphaAt(ui, 82, 340, 320) - 128) <= 1);
    Run("T_READ = DIn:GetAlpha() + 10 * DOwn:GetAlpha()");
    CHECK(alphas(1.0f, 64, 128) && std::abs(AlphaAt(ui, 82, 340, 320) - 128) <= 1 && std::fabs(Number("T_READ") - 5.25) < 0.05);
    Run("DIn:SetAlpha(1) DOwn:SetAlpha(1) DFadeGroup = DChild:CreateAnimationGroup() DAnim('DFade', DFadeGroup, 1, 1, 0, 0, 'Alpha') DFade:SetChange(-0.6) DFadeGroup:Play()");
    CHECK(s_drawing.set_group_end(WidgetOfGlobal("DFadeGroup"), 1) == 1 && alphas(0.5f, 255, 89) && alphas(0.6f, 255, 51) && alphas(1.0f, 255, 51));
    // Given back, the end is that of the client; what was kept stays.
    CHECK(s_drawing.set_group_end(WidgetOfGlobal("DFadeGroup"), 0) == 1 && alphas(0.0f, 255, 51));
    Run("DChild:SetAlpha(1) DFadeGroup:Play()");
    CHECK(alphas(1.1f, 255, 128));

    // A target below a frame whose stock alpha animation still plays keeps its alpha when that ends.
    CHECK(Animate("DA", Change(EXT_ANIMATE_ALPHA, "DDeep", { 1.0f }, { 0.25f })) == 1 && GiveBack("DStock") == 1);
    Run("DFade:SetDuration(2) DFadeGroup:Play() DEnds()");
    ui.Frame(1.1f);
    CHECK(alphas(1.0f, 255, 64));
    Run("DDeep:SetAlpha(0.5)");

    // A gradient stays one.
    Run("DIn:SetGradientAlpha('HORIZONTAL', 0, 85 / 255, 0, 0, 1, 85 / 255, 0, 1)");
    CHECK(Animate("DA", Change(EXT_ANIMATE_ALPHA, "DIn", { 1.0f }, { 0.5f })) == 1);
    Run("DEnds()");
    ui.Frame(0.5f);
    CHECK(std::abs(AlphaAt(ui, 85, 30, 30) - 96) <= 2 && std::abs(AlphaAt(ui, 85, 49, 30) - 187) <= 4);
    ui.Frame(0.6f);
    CHECK(std::abs(AlphaAt(ui, 85, 30, 30) - 64) <= 2 && std::abs(AlphaAt(ui, 85, 49, 30) - 124) <= 4 && !TextureOf("DIn")->m_shape);
    Run("DIn:SetGradientAlpha('HORIZONTAL', 0, 85 / 255, 0, 0, 1, 85 / 255, 0, 1)");
    ui.Frame(0.0f);
    CHECK(std::abs(AlphaAt(ui, 85, 30, 30) - 128) <= 2);
}

void AnimationTogetherCases() {
    Case("drawing: animations with slices, repeats, masks, a sweep, a cut, sub-levels, a gradient and those of the client");
    Interface ui;
    KeepingRenderer& renderer = ui.Renderer();
    renderer.m_hasPrograms = true;
    Run(PIECES);
    Run(ANIMATIONS);
    Run("DA:SetDuration(1) DB = DAnim('DB', DGroup, 1)");
    const auto plays = [&](const ext_drawing_animation& change, float at = 0.5f) {
        CHECK(Animate("DA", change) == 1);
        Run("DGroup:Stop() DGroup:Play()");
        ui.Frame(at);
    };
    // The coordinate a picture shows, moved: along the file in its own direction, inside its borders.
    const auto isMoved = [&](const ext_drawing_picture& picture, float move) {
        int wrong = 0;

        for (int i = 0; i < 160; i++) {
            const float at = (static_cast<float>(i) + 0.537f) * 0.5f;
            const Interface::Seen seen = ui.At(80, 100.0f + at, 120.37f);
            const bool isRepeated = picture.flags & EXT_PICTURE_REPEAT_X;
            const float part = std::fabs(picture.right - picture.left) * 8.0f;
            const float middle = part - picture.margin_left - picture.margin_right;
            const float pixel = at / picture.scale;
            const float drawn = 80.0f / picture.scale;
            const auto expected = [&](float place) {
                if (place < picture.margin_left || place > drawn - picture.margin_right) {
                    return Expected(place * picture.scale, 80.0f, picture.left, picture.right, picture.margin_left, picture.margin_right, picture.scale, isRepeated);
                }

                float shown = isRepeated ? place - picture.margin_left : (place - picture.margin_left) / (drawn - picture.margin_left - picture.margin_right) * middle;
                shown += (picture.right < picture.left ? -move : move) * middle;
                shown = isRepeated ? shown - std::floor(shown / middle) * middle : shown;
                shown = picture.margin_left + std::clamp(shown, 0.5f, middle - 0.5f);
                return picture.left + (picture.right < picture.left ? -shown : shown) / 8.0f;
            };

            if (seen.count != 1 || std::ranges::none_of(std::array{ pixel - 0.01f, pixel, pixel + 0.01f }, [&](float place) { return std::fabs(seen.coordinate.x - expected(place)) < 0.003f; })) {
                if (!wrong++) {
                    printf("    at %.2f: %d shapes, %.4f in place of %.4f\n", at, seen.count, seen.coordinate.x, expected(pixel));
                }
            }
        }

        return !wrong;
    };
    const ext_drawing_picture part = { 48, 0, 0.25f, 0.0f, 0.75f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 5.0f, 0 };
    ext_drawing_picture repeated = part;
    repeated.flags = EXT_PICTURE_REPEAT_X;
    ext_drawing_picture bordered = { 48, EXT_PICTURE_REPEAT_X, 0.0f, 0.0f, 1.0f, 1.0f, 2.0f, 0.0f, 3.0f, 0.0f, 3.0f, 0 };
    ext_drawing_picture stretched = bordered;
    stretched.flags = 0;
    renderer.m_hasPrograms = false;

    for (ext_drawing_picture picture : { part, repeated, bordered, stretched }) {
        for (const bool isMirrored : { false, true }) {
            if (isMirrored) {
                std::swap(picture.left, picture.right);
            }

            CHECK(Picture("DFirst", picture) == 1);

            for (const float move : { 0.3f, -0.4f, 1.0f, 2.25f, -7.9f }) {
                plays(Change(EXT_ANIMATE_COORDINATES, "DFirst", { 0.0f }, { 2.0f * move }));
                CHECK(isMoved(picture, move) && Fills(ui.Marked(80), 100, 100, 80, 40));
            }

            // Moved by nothing it is the picture as it was, to the last bit.
            plays(Change(EXT_ANIMATE_COORDINATES, "DFirst", { 0.0f }, { 0.0f }));
            const std::vector<CGxVertexPCT0> still = ui.Marked(80);
            Run("DGroup:Stop()");
            ui.Frame();
            CHECK(ui.Marked(80).size() == still.size() && !std::memcmp(ui.Marked(80).data(), still.data(), still.size() * sizeof(CGxVertexPCT0)));
        }
    }

    renderer.m_hasPrograms = true;
    // The cells of a picture, mirrored: each cell is, and their order is that of the file.
    CHECK(Picture("DFirst", { 48, 0, 1.0f, 0.0f, 0.5f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0 }) == 1);
    plays(Sheet("DFirst", 2, 1, 2), 0.25f);
    CHECK(std::fabs(ui.At(80, 100.1f, 120).coordinate.x - (0.75f - 0.0625f)) < 0.001f && std::fabs(ui.At(80, 179.9f, 120).coordinate.x - (0.5f + 0.0625f)) < 0.001f);
    ui.Frame(0.5f);
    CHECK(std::fabs(ui.At(80, 100.1f, 120).coordinate.x - (1.0f - 0.0625f)) < 0.001f);
    CHECK(s_drawing.set_picture(WidgetOfGlobal("DFirst"), nullptr) == 1);

    // Coordinates a script has turned by a quarter: across the texture is up in the file. By another angle nothing moves.
    Run("DFirst:SetTexCoord(0, 1, 0.5, 1, 0, 0, 0.5, 0)");
    plays(Sheet("DFirst", 1, 2, 2), 0.75f);
    CHECK(std::fabs(ui.At(80, 100.1f, 120).coordinate.y - (1.0f - 0.0625f)) < 0.001f && std::fabs(ui.At(80, 179.9f, 120).coordinate.y - (0.5f + 0.0625f)) < 0.001f && std::fabs(ui.At(80, 140, 120).coordinate.x - 0.25f) < 0.001f);
    plays(Change(EXT_ANIMATE_COORDINATES, "DFirst", { 0.2f, 0.25f }, { 0.2f, 0.25f }));
    CHECK(std::fabs(ui.At(80, 140, 120).coordinate.x - 0.35f) < 0.001f && std::fabs(ui.At(80, 140, 120).coordinate.y - 0.75f) < 0.001f);
    Run("DFirst:SetRotation(0.3) T_X = DFirst:GetTexCoord()");
    ui.Frame(0.0f);
    CHECK(ui.Marked(80).size() == 4 && IsNear(ui.Marked(80)[0].tc.x, static_cast<float>(Number("T_X"))));
    Run("DFirst:SetTexCoord(0, 1, 0, 1)");

    // A file that goes on by itself.
    CGxTex* const file = TextureOf("DFirst")->GetGxTex();
    const uint32_t wasWrapped = file->m_flags.m_wrapU;
    file->m_flags.m_wrapU = 1;
    Run("DFirst:SetTexCoord(0, 3, 0, 1)");
    plays(Change(EXT_ANIMATE_COORDINATES, "DFirst", { 0.5f }, { 0.5f }));
    CHECK(std::fabs(ui.At(80, 179.9f, 120).coordinate.x - ui.At(80, 100.1f, 120).coordinate.x - 3.0f) < 0.01f && std::fabs(std::fmod(ui.At(80, 100.1f, 120).coordinate.x, 1.0f) - 0.5f) < 0.01f);
    file->m_flags.m_wrapU = 0;
    ui.Frame(0.0f);
    CHECK(std::fabs(ui.At(80, 179.9f, 120).coordinate.x - (3.0f - 0.0625f)) < 0.001f);
    file->m_flags.m_wrapU = wasWrapped;
    Run("DFirst:SetTexCoord(0, 1, 0, 1)");

    // A mask that is moved, scaled, turned, and whose picture goes through its rectangle. It lies in a frame of its own.
    Run("DPiece('DRound', 90, 100, 100, 80, 40, DMasks)");
    CHECK(Masks("DFirst", { "DRound" }) == 1);
    plays(Change(EXT_ANIMATE_MOVE, "DRound", { 0.0f, 0.0f }, { 40.0f, 20.0f }));
    CHECK(Looked(ui.Frame(0.0f)).size() == 1 && HasPlaces(*Looked(ui.Frame(0.0f))[0], 1, { 120, 110, 80, 40 }) && Fills(ui.Marked(80), 100, 100, 80, 40) && ui.Marked(90).empty());
    plays(Change(EXT_ANIMATE_SCALE, "DRound", { 1.0f, 1.0f }, { 2.0f, 2.0f }));
    CHECK(HasPlaces(*Looked(ui.Frame(0.0f))[0], 1, { 80, 90, 120, 60 }));
    plays(Change(EXT_ANIMATE_TURN, "DRound", { 0.0f }, { 0.3f }));
    CHECK(HasPlaces(*Looked(ui.Frame(0.0f))[0], 1, { 100, 100, 80, 40 }, 0.15f));
    plays(Change(EXT_ANIMATE_COORDINATES, "DRound", { 0.0f, 0.0f }, { 0.5f, -0.5f }));
    // The rectangle stays, the places go through it: 0.25 is a quarter of the mask.
    const Kept masked = *Looked(ui.Frame(0.0f))[0];
    CHECK(HasPlaces(masked, 1, { 100, 100, 80, 40 }, 0.0f, CRect(-0.25f, 0.25f, 0.75f, 1.25f)) && IsNear(masked.looked.look.mask[0].rectangle.left, 0.0f) && IsNear(masked.looked.look.mask[0].rectangle.right, 1.0f));
    plays(Sheet("DRound", 2, 2, 4), 0.55f);

    const ModernPrograms::InterfaceSides cell = Looked(ui.Frame(0.0f))[0]->looked.look.mask[0].rectangle;
    CHECK(IsNear(cell.left, 0.0f) && IsNear(cell.right, 0.5f - 0.0625f) && IsNear(cell.top, 0.5f + 0.0625f) && IsNear(cell.bottom, 1.0f));
    Run("DGroup:Stop()");
    CHECK(HasPlaces(*Looked(ui.Frame())[0], 1, { 100, 100, 80, 40 }));

    // A sweep that was set and one that moves, on a cell of a sheet. The coordinates of a swept texture stay.
    CHECK(Masks("DFirst", {}) == 1 && Effect("DFirst", { .grey = 0.5f, .from = 0.1f, .to = 0.6f }) == 1 && Animate("DB", Sheet("DFirst", 2, 1, 2)) == 1);
    plays(Change(EXT_ANIMATE_ANGLES, "DFirst", { 0.0f, 0.0f }, { 0.2f, 0.4f }, EXT_ANIMATION_ADD), 0.75f);
    const ModernPrograms::InterfaceLook swept = Looked(ui.Frame(0.0f))[0]->looked.look;
    CHECK(IsNear(swept.from, 0.25f) && IsNear(swept.to, 0.9f) && IsNear(swept.grey, 0.5f) && IsNear(swept.swept.left, 0.5f) && IsNear(swept.swept.right, 1.0f));
    CHECK(GiveBack("DB") == 1);
    plays(Change(EXT_ANIMATE_COORDINATES, "DFirst", { 0.3f }, { 0.3f }));
    CHECK(std::fabs(ui.At(80, 140, 120).coordinate.x - 0.5f) < 0.001f && Effect("DFirst", {}) == 1);
    ui.Frame(0.0f);
    CHECK(std::fabs(ui.At(80, 140, 120).coordinate.x - 0.8f) < 0.001f);
    // Borders that come while the angles go: no sweep, and no harm.
    plays(Change(EXT_ANIMATE_ANGLES, "DFirst", { 0.0f, 0.0f }, { 0.0f, 0.5f }));
    CHECK(Looked(ui.Frame(0.0f)).size() == 1 && Picture("DFirst", WHOLE) == 1 && Looked(ui.Frame(0.0f)).empty() && Shows(ui, 80, { 100, 100, 80, 40 }, WHOLE));

    // Slices that turn and move in a frame that cuts, with a gradient, under a sub-level.
    Run("DFrame('DWindow', DRoot, 95, 95, 60, 50) DFirst:SetParent(DWindow) DFirst:SetGradientAlpha('HORIZONTAL', 0, 80 / 255, 0, 0, 1, 80 / 255, 0, 1)");
    CHECK(Clip("DWindow", EXT_CLIP_OWN) == 1 && SubLevel("DFirst", 3) == 1 && Animate("DB", Change(EXT_ANIMATE_MOVE, "DFirst", { 0.0f, 0.0f }, { 20.0f, 10.0f })) == 1);
    plays(Change(EXT_ANIMATE_TURN, "DFirst", { 0.0f }, { 0.1f }));
    CHECK(Shows(ui, 80, { 110, 105, 80, 40 }, WHOLE, 0.05f, { 0.5f, 0.5f }, { 95, 95, 60, 50 }));
    Run("DGroup:Stop()");
    ui.Frame();
    CHECK(Shows(ui, 80, { 100, 100, 80, 40 }, WHOLE, 0.0f, {}, { 95, 95, 60, 50 }));
    // The two reds of the gradient under an alpha that is replaced, then under a colour.
    CHECK(Clip("DWindow", 0) == 1 && GiveBack("DB") == 1);
    plays(Change(EXT_ANIMATE_ALPHA, "DFirst", { 1.0f }, { 0.0f }));
    CHECK(std::abs(AlphaAt(ui, 80, 140, 120) - 64) <= 2 && std::abs(ui.At(80, 160, 120).color.r - 191) <= 2);
    CHECK(s_drawing.set_picture(WidgetOfGlobal("DFirst"), nullptr) == 1);
    ui.Frame(0.0f);
    CHECK(std::abs(AlphaAt(ui, 80, 140, 120) - 64) <= 2 && ui.Marked(80).size() == 4);

    // With an animation of the client on the same region: that one moves the corners, the other goes within them.
    Run("DStockGroup = DFirst:CreateAnimationGroup() DAnim('DStock', DStockGroup, 1, 1, 0, 100, 'Translation') DStock:SetOffset(0, 50) DStockGroup:Play() DFirst:SetVertexColor(1, 80 / 255, 1)");
    ui.Frame(2.0f);
    plays(Change(EXT_ANIMATE_SCALE, "DFirst", { 1.0f, 1.0f }, { 1.0f, 3.0f }, 0, 0.0f, 1.0f));
    CHECK(Fills(ui.Marked(80), 100, 150, 80, 80));
    Run("DStockGroup:Stop()");
    ui.Frame(0.0f);
    CHECK(Fills(ui.Marked(80), 100, 100, 80, 80));
    Run("DGroup:Stop()");
    ui.Frame();
    CHECK(Fills(ui.Marked(80), 100, 100, 80, 40));
}

void AnimationTextCases() {
    Case("drawing: a text that moves and changes its colour");
    Interface ui;
    Run(PIECES);
    Run(ANIMATIONS);
    // The archive of the test has no font: what counts is what the text is told.
    CSimpleFontString* text = static_cast<CSimpleFontString*>(ExtensionTables::WidgetDrawn(WidgetOfGlobal("DText")));
    Run("DText:SetVertexColor(1, 0.5, 0.25, 1)");
    CHECK(Animate("DA", Change(EXT_ANIMATE_ALPHA, "DText", { 0.0f }, { 1.0f })) == 1);
    Run("DAnim('DB', DGroup, 1) DGroup:Play()");
    ui.Frame(0.5f);
    CHECK(text->DrawnColors()[0].a == 128 && text->DrawnColors()[0].g == 127 + (text->DrawnColors()[0].g == 128) && Animate("DB", Change(EXT_ANIMATE_COLOUR, "DText", { 0.0f, 0.0f, 0.0f, 0.0f }, { 1.0f, 1.0f, 1.0f, 1.0f })) == 1);
    ui.Frame(0.25f);
    CHECK(text->DrawnColors()[0].r == 191 && text->DrawnColors()[0].a == 191 && Animate("DB", Change(EXT_ANIMATE_MOVE, "DText", { 0.0f }, { 5.0f })) == 1);
    ui.Frame(0.0f);
    CHECK(text->GetAnimatedLook() && text->GetAnimatedLook()->move.isUsed);
    Run("DGroup:Stop()");
    ui.Frame();
    CHECK(!text->GetAnimatedLook() && text->DrawnColors()[0].a == 255 && text->DrawnColors()[0].r == 255);
}

/// A window in a frame that cuts nothing yet, with a child, one in that, one that cuts what it holds, and a ScrollFrame.
constexpr const char* WINDOW = R"(DFrame('DOuter', DRoot, 0, 0, 500, 500) DFrame('DWin', DOuter, 100, 100, 200, 100)
    DPiece('DWinT', 10, 100, 100, 200, 100, DWin) DFrame('DChild', DWin, 140, 120, 40, 20) DPiece('DChildT', 11, 140, 120, 40, 20, DChild)
    DFrame('DGrand', DChild, 150, 125, 10, 10) DPiece('DGrandT', 12, 150, 125, 10, 10, DGrand)
    DFrame('DBox', DWin, 200, 110, 60, 40) DFrame('DHeld', DBox, 190, 120, 40, 60) DPiece('DHeldT', 13, 190, 120, 40, 60, DHeld)
    DFrame('DBeside', DOuter, 20, 20, 30, 30) DPiece('DBesideT', 14, 20, 20, 30, 30, DBeside))";

/// Where a window of WINDOW puts a point, in the units of the scripts: grown and turned around its middle, then moved.
struct Put {
    float scale = 1.0f;
    float turns = 0.0f;
    float right = 0.0f;
    float up = 0.0f;

    C2Vector Of(const C2Vector& at) const {
        const float angle = turns * 2.0f * 3.14159265f;
        const float x = (at.x - 200.0f) * scale;
        const float y = (at.y - 150.0f) * scale;
        return C2Vector(200.0f + right + x * std::cos(angle) + y * std::sin(angle), 150.0f + up - x * std::sin(angle) + y * std::cos(angle));
    }

    C2Vector Before(const C2Vector& at) const {
        const float angle = turns * 2.0f * 3.14159265f;
        const float x = at.x - 200.0f - right;
        const float y = at.y - 150.0f - up;
        return C2Vector(200.0f + (x * std::cos(angle) - y * std::sin(angle)) / scale, 150.0f + (x * std::sin(angle) + y * std::cos(angle)) / scale);
    }
};

/// Holds the window there from its animations DA, DB and DC.
void PutWindow(Interface& ui, const Put& put) {
    CHECK(Animate("DA", Change(EXT_ANIMATE_SCALE, "DWin", { put.scale, put.scale }, { put.scale, put.scale })) == 1);
    CHECK(Animate("DB", Change(EXT_ANIMATE_TURN, "DWin", { put.turns }, { put.turns })) == 1);
    CHECK(Animate("DC", Change(EXT_ANIMATE_MOVE, "DWin", { put.right, put.up }, { put.right, put.up })) == 1);
    Run("DGroup:Play()");
    ui.Frame(0.1f);
}

bool IsSameDraw(const Kept& one, const Kept& other) {
    const auto isSame = [](const auto& a, const auto& b) { return a.size() == b.size() && (a.empty() || !std::memcmp(a.data(), b.data(), sizeof(a[0]) * a.size())); };
    return isSame(one.corners, other.corners) && isSame(one.triangles, other.triangles) && isSame(one.vertices, other.vertices) && one.isCut == other.isCut && one.shader == other.shader && (!one.isCut || !std::memcmp(&one.scissor, &other.scissor, sizeof(CRect))) && !std::memcmp(&one.looked.look, &other.looked.look, sizeof(one.looked.look));
}

bool IsSamePicture(const std::vector<Kept>& one, const std::vector<Kept>& other) {
    return std::ranges::equal(one, other, IsSameDraw);
}

void FrameValueCases() {
    Case("drawing: a frame that grows, turns and moves with its textures and the frames in it");
    Interface ui;
    Run(PIECES);
    Run(ANIMATIONS);
    Run(WINDOW);
    Run("DAnim('DB', DGroup, 1) DAnim('DC', DGroup, 1)");
    ui.Frame();
    ui.Frame();
    const size_t draws = ui.Frame().size();
    const std::vector<int> order = ui.Order();
    const auto isAt = [&](const Rect& window, const Rect& child, const Rect& grand) {
        CHECK(Fills(ui.Marked(10), window.x, window.y, window.width, window.height) && Fills(ui.Marked(11), child.x, child.y, child.width, child.height) && Fills(ui.Marked(12), grand.x, grand.y, grand.width, grand.height));
        CHECK(Fills(ui.Marked(14), 20, 20, 30, 30) && ui.Order() == order);
    };

    // Around the middle, 200 and 150.
    CHECK(Animate("DA", Change(EXT_ANIMATE_SCALE, "DWin", { 1.0f, 1.0f }, { 2.0f, 2.0f })) == 1);
    Run("DA:SetEndDelay(1) DGroup:Play()");
    ui.Frame(0.0f);
    isAt({ 100, 100, 200, 100 }, { 140, 120, 40, 20 }, { 150, 125, 10, 10 });
    CHECK(ui.Frame(0.5f).size() == draws);
    isAt({ 50, 75, 300, 150 }, { 110, 105, 60, 30 }, { 125, 112.5f, 15, 15 });
    ui.Frame(0.6f);
    isAt({ 0, 50, 400, 200 }, { 80, 90, 80, 40 }, { 100, 100, 20, 20 });

    // One in it has an animation of its own, a second one before that: each goes within the one above.
    CHECK(Animate("DB", Change(EXT_ANIMATE_SCALE, "DGrand", { 2.0f, 2.0f }, { 2.0f, 2.0f })) == 1 && Animate("DC", Change(EXT_ANIMATE_MOVE, "DChild", { 10.0f, -5.0f }, { 10.0f, -5.0f })) == 1);
    ui.Frame(0.0f);
    isAt({ 0, 50, 400, 200 }, { 100, 80, 80, 40 }, { 110, 80, 40, 40 });
    Run("DGroup:Stop()");
    ui.Frame();
    isAt({ 100, 100, 200, 100 }, { 140, 120, 40, 20 }, { 150, 125, 10, 10 });

    // A quarter, clockwise: what is to the right goes down.
    CHECK(Animate("DA", Change(EXT_ANIMATE_TURN, "DWin", { 0.0f }, { 0.25f })) == 1 && GiveBack("DB") == 1 && GiveBack("DC") == 1);
    Run("DGroup:Play()");
    ui.Frame(1.1f);
    isAt({ 150, 50, 100, 200 }, { 170, 170, 20, 40 }, { 175, 190, 10, 10 });
    // Two on the window: a scale around its upper left corner, then a move.
    CHECK(Animate("DA", Change(EXT_ANIMATE_SCALE, "DWin", { 1.5f, 3.0f }, { 1.5f, 3.0f }, 0, 0.0f, 0.0f)) == 1 && Animate("DB", Change(EXT_ANIMATE_MOVE, "DWin", { 7.0f, 3.0f }, { 7.0f, 3.0f })) == 1);
    ui.Frame(0.0f);
    isAt({ 107, -97, 300, 300 }, { 167, -37, 60, 60 }, { 182, -22, 15, 30 });
    Run("DGroup:Stop()");

    // The move is in the units of the frame.
    Run("DFrame('DBig', DRoot, 10, 10, 20, 20) DPiece('DBigT', 15, 0, 0, 20, 20, DBig) DBigT:SetAllPoints(DBig) DBig:SetScale(2)");
    CHECK(Animate("DA", Change(EXT_ANIMATE_MOVE, "DBig", { 5.0f, 1.0f }, { 5.0f, 1.0f })) == 1 && GiveBack("DB") == 1);
    Run("DGroup:Play()");
    ui.Frame(0.1f);
    CHECK(Fills(ui.Marked(15), 30, 22, 40, 40));

    // Made, taken out, put back, hidden and dead while it plays.
    CHECK(Animate("DA", Change(EXT_ANIMATE_SCALE, "DWin", { 2.0f, 2.0f }, { 2.0f, 2.0f })) == 1);
    Run("DFrame('DNew', DChild, 200, 150, 10, 10) DPiece('DNewT', 16, 200, 150, 10, 10, DNew)");
    ui.Frame(0.0f);
    CHECK(Fills(ui.Marked(16), 200, 150, 20, 20) && Fills(ui.Marked(15), 20, 20, 40, 40));
    Run("DChild:SetParent(DOuter)");
    ui.Frame(0.0f);
    CHECK(Fills(ui.Marked(11), 140, 120, 40, 20) && Fills(ui.Marked(16), 200, 150, 10, 10) && Fills(ui.Marked(10), 0, 50, 400, 200));
    Run("DChild:SetParent(DWin)");
    ui.Frame(0.0f);
    CHECK(Fills(ui.Marked(11), 80, 90, 80, 40) && Fills(ui.Marked(16), 200, 150, 20, 20));
    Run("DWin:Hide()");
    ui.Frame(0.0f);
    CHECK(ui.Marked(10).empty() && ui.Marked(11).empty());
    Run("DWin:Show()");
    ui.Frame(0.0f);
    CHECK(Fills(ui.Marked(11), 80, 90, 80, 40) && CSimpleFrame::s_placedFrames == 1);
    delete Interface::Object("DWin");
    CHECK(!CSimpleFrame::s_placedFrames);
    ui.Frame(0.1f);
    CHECK(ui.Marked(10).empty() && Fills(ui.Marked(14), 20, 20, 30, 30));
}

void FramePictureCases() {
    Case("drawing: a placed frame shows what it showed at rest: slices, turns, masks, sweeps, colours and cuts");
    Interface ui;
    ui.Renderer().m_hasPrograms = true;
    Run(PIECES);
    Run(ANIMATIONS);
    Run(WINDOW);
    // The mask of the first lies in the window, that of the second beside it.
    Run(R"(DAnim('DB', DGroup, 1) DAnim('DC', DGroup, 1)
        DPiece('DIcon', 20, 110, 160, 40, 30, DWin) DPiece('DRound', 90, 105, 155, 50, 40, DWin) DPiece('DSwept', 21, 160, 160, 30, 30, DWin)
        DPiece('DFree', 22, 230, 160, 40, 30, DWin) DPiece('DStay', 91, 150, 100, 200, 150, DOuter)
        DPiece('DShade', 23, 270, 105, 25, 40, DWin) DShade:SetGradient('HORIZONTAL', 0, 23 / 255, 0, 1, 23 / 255, 0))");
    CHECK(Picture("DChildT", WHOLE) == 1 && Turn("DGrandT", 0.1f, 0.5f, 0.5f) == 1 && Masks("DIcon", { "DRound" }) == 1 && Masks("DFree", { "DStay" }, EXT_MASK_ALL_SHOWS, EXT_MASK_ALL_SHOWS) == 1);
    CHECK(Effect("DSwept", { .from = 0.1f, .to = 0.7f, .left = 3.0f, .top = 2.0f }) == 1 && Clip("DBox", EXT_CLIP_CHILDREN) == 1);
    const std::vector<Kept> before = (ui.Frame(), ui.Frame(), ui.Frame());
    const std::array marks = { 10, 11, 12, 13, 20, 21, 22, 23 };
    std::vector<C2Vector> points;

    for (float x = 20.37f; x < 480.0f; x += 7.3f) {
        for (float y = 20.71f; y < 480.0f; y += 6.1f) {
            points.push_back(C2Vector(x, y));
        }
    }

    // What the window shows at a point of the screen, against what it showed there before it was placed.
    const auto compare = [&](const Put& put) {
        std::vector<std::pair<C2Vector, std::array<Interface::Seen, 8>>> now;

        for (const C2Vector& point : points) {
            now.emplace_back(point, std::array<Interface::Seen, 8>{});

            for (size_t i = 0; i < marks.size(); i++) {
                now.back().second[i] = ui.At(marks[i], point.x, point.y);
            }
        }

        const std::vector<Kept> placed = ui.Frame(0.0f);
        Run("DGroup:Stop()");
        ui.Frame();
        CHECK(IsSamePicture(ui.Frame(), before));
        int wrong = 0;
        std::array<int, 8> hits = {};

        for (const auto& [point, shown] : now) {
            const C2Vector from = put.Before(point);

            for (size_t i = 0; i < marks.size(); i++) {
                Interface::Seen wanted = ui.At(marks[i], from.x, from.y);

                // The frame of this mask stays: the place on it is that of the point where it is drawn now.
                if (marks[i] == 22 && wanted.count) {
                    wanted.onMask = C2Vector((point.x - 150.0f) / 200.0f, (250.0f - point.y) / 150.0f);
                }

                const auto isNear = [](const C2Vector& one, const C2Vector& other) { return std::fabs(one.x - other.x) < 0.002f && std::fabs(one.y - other.y) < 0.002f; };
                const bool isGood = shown[i].count == wanted.count && (!wanted.count || (isNear(shown[i].coordinate, wanted.coordinate) && isNear(shown[i].onMask, wanted.onMask) && std::abs(shown[i].color.r - wanted.color.r) <= 1));
                hits[i] += wanted.count;

                if (!isGood && wrong++ < 3) {
                    printf("    mark %d at %.2f, %.2f: %d in place of %d, %.4f, %.4f in place of %.4f, %.4f, on the mask %.4f, %.4f in place of %.4f, %.4f\n", marks[i], point.x, point.y, shown[i].count, wanted.count, shown[i].coordinate.x, shown[i].coordinate.y, wanted.coordinate.x, wanted.coordinate.y, shown[i].onMask.x, shown[i].onMask.y, wanted.onMask.x, wanted.onMask.y);
                }
            }
        }

        CHECK(!wrong && std::ranges::none_of(hits, [](int count) { return count == 0; }));
        return placed.size();
    };

    const Put grown = { 1.5f, 0.0f, 20.0f, 30.0f };
    const Put turned = { 1.3f, 0.13f, -10.0f, 5.0f };
    const Put quarter = { 1.0f, 0.25f, 0.0f, 0.0f };

    for (const Put& put : { grown, turned, quarter }) {
        PutWindow(ui, put);
        CHECK(compare(put) == before.size());
    }

    // Soft edges grow with an upright window. A turned one has none, as a turned texture.
    const auto softOf = [&](const Put& put) {
        PutWindow(ui, put);
        const std::vector<Kept> placed = ui.Frame(0.0f);
        const auto found = std::ranges::find_if(placed, [](const Kept& kept) { return !kept.vertices.empty() && kept.corners[0].c.g == 21; });
        Run("DGroup:Stop()");
        ui.Frame();
        return found->looked.look.soft;
    };
    const auto soft = softOf({});
    CHECK(soft.left > 0.0f && soft.top > 0.0f && IsNear(softOf(grown).left, 1.5f * soft.left) && IsNear(softOf(grown).top, 1.5f * soft.top) && softOf(turned).left == 0.0f);

    // Outside another frame cuts, upright, turned itself, and with the one inside.
    Run("DOuter:ClearAllPoints() DOuter:SetPoint('BOTTOMLEFT', DRoot, 'BOTTOMLEFT', 120, 60) DOuter:SetWidth(170) DOuter:SetHeight(200)");
    const CRect outer = { 60.0f, 120.0f, 260.0f, 290.0f };

    for (const Put& put : { grown, turned, quarter }) {
        CHECK(Clip("DOuter", EXT_CLIP_CHILDREN) == 1);
        PutWindow(ui, put);
        const std::vector<Kept> cut = ui.Frame(0.0f);
        // How often the window and what the box in it cuts are there.
        const auto countsAt = [&](const C2Vector& point) { return std::array{ ui.At(10, point.x, point.y).count, ui.At(13, point.x, point.y).count }; };
        std::vector<std::array<int, 2>> shown;
        std::ranges::transform(points, std::back_inserter(shown), countsAt);
        CHECK(Clip("DOuter", 0) == 1 && ui.Frame(0.0f).size() == cut.size());
        int wrong = 0;
        int hits = 0;

        for (size_t i = 0; i < points.size(); i++) {
            const bool isIn = points[i].x > outer.minX && points[i].x < outer.maxX && points[i].y > outer.minY && points[i].y < outer.maxY;
            wrong += shown[i] != (isIn ? countsAt(points[i]) : std::array{ 0, 0 });
            hits += shown[i][1];
        }

        CHECK(!wrong && hits > 5);
        Run("DGroup:Stop()");
        ui.Frame();
    }

    // The frame that cuts is itself turned, and what it holds with it: an upright and a turned rectangle, then two turned ones.
    CHECK(Clip("DOuter", 0) == 1 && Clip("DWin", EXT_CLIP_CHILDREN) == 1);
    Run("DFrame('DWide', DBox, 0, 0, 500, 500) DPiece('DWideT', 30, 0, 0, 500, 500, DWide)");
    CHECK(Animate("DA", Change(EXT_ANIMATE_TURN, "DBox", { 0.125f }, { 0.125f })) == 1 && GiveBack("DB") == 1 && GiveBack("DC") == 1);
    const auto cuts = [&](float windowTurns) {
        int wrong = 0;
        int hits = 0;

        for (const C2Vector& point : points) {
            // Of the window, then of the box in it, whose middle is 230 and 130.
            const C2Vector inWindow = Put{ 1.0f, windowTurns }.Before(point);
            const C2Vector inBox = Put{ 1.0f, 0.125f }.Before(C2Vector(inWindow.x - 30.0f, inWindow.y + 20.0f));
            const bool isIn = std::fabs(inWindow.x - 200.0f) < 100.0f && std::fabs(inWindow.y - 150.0f) < 50.0f && std::fabs(inBox.x - 200.0f) < 30.0f && std::fabs(inBox.y - 150.0f) < 20.0f;
            wrong += ui.At(30, point.x, point.y).count != (isIn ? 1 : 0);
            hits += isIn;
        }

        CHECK(!wrong && hits > 20);
    };
    Run("DGroup:Play()");
    ui.Frame(0.1f);
    cuts(0.0f);
    CHECK(Animate("DB", Change(EXT_ANIMATE_TURN, "DWin", { 0.06f }, { 0.06f })) == 1);
    ui.Frame(0.0f);
    cuts(0.06f);
}

void FrameRestCases() {
    Case("drawing: a frame at scale 1 without a turn is as without an animation, and so are the mouse, the layout and the batches");
    Interface ui;
    ui.Renderer().m_hasPrograms = true;
    Run(PIECES);
    Run(ANIMATIONS);
    Run(WINDOW);
    Run("DAnim('DB', DGroup, 1) DAnim('DC', DGroup, 1) DPiece('DRound', 90, 100, 100, 50, 50, DWin) DWin:EnableMouse(true) DChild:EnableMouse(true)");
    CHECK(Masks("DChildT", { "DRound" }) == 1 && Clip("DBox", EXT_CLIP_CHILDREN) == 1 && Clip("DOuter", EXT_CLIP_CHILDREN) == 1 && Turn("DGrandT", 0.1f, 0.5f, 0.5f) == 1);
    ui.Frame();
    const std::vector<Kept> before = (ui.Frame(), ui.Frame());
    const auto places = [&]() { return ui.Under(160, 130) + ui.Under(110, 190) + ui.Under(60, 80) + ui.Under(320, 200); };
    const std::string mouse = places();
    CHECK(mouse == "DChildDWinnonenone");
    PutWindow(ui, {});
    CHECK(CSimpleFrame::s_placedFrames == 1 && IsSamePicture(ui.Frame(0.0f), before));

    const CRect rect = Interface::Object("DChild")->m_rect;
    PutWindow(ui, { 1.7f, 0.2f, 30.0f, 20.0f });
    CHECK(!IsSamePicture(ui.Frame(0.0f), before) && places() == mouse && !std::memcmp(&rect, &Interface::Object("DChild")->m_rect, sizeof(CRect)));
    Run("T_LEFT, T_SCALE = DChild:GetLeft(), DWin:GetEffectiveScale()");
    const auto isRead = [&]() {
        Run("T_SAME = DChild:GetLeft() == T_LEFT and DWin:GetEffectiveScale() == T_SCALE and 1 or 0");
        return Number("T_SAME") == 1;
    };
    Run("DGroup:Stop()");
    ui.Frame();
    CHECK(IsSamePicture(ui.Frame(), before) && !CSimpleFrame::s_placedFrames && !Interface::Object("DWin")->m_isPlaced);
    CHECK(isRead());
    // By itself at its end, the same.
    PutWindow(ui, { 1.7f, 0.2f, 30.0f, 20.0f });
    ui.Frame(1.0f);
    CHECK(IsSamePicture(ui.Frame(), before));

    const auto builds = [&](float step) {
        ui.m_top->OnLayerUpdate(step);
        const bool isBuilt = std::ranges::any_of(ui.m_top->m_strata, [](const CFrameStrata* strata) { return strata->batchDirty != 0; });
        ui.Frame(0.0f);
        return isBuilt;
    };

    for (const uint32_t property : { EXT_ANIMATE_SCALE, EXT_ANIMATE_MOVE, EXT_ANIMATE_TURN }) {
        CHECK(Animate("DA", Change(property, "DWin", { 1.0f, 1.0f }, { 3.0f, 2.0f })) == 1 && GiveBack("DB") == 1 && GiveBack("DC") == 1 && !builds(0.1f));
        Run("DGroup:Play()");
        CHECK(builds(0.1f) && !builds(0.1f) && !builds(0.3f) && !builds(0.1f));
        Run("DGroup:Stop()");
        CHECK(builds(0.0f) && !builds(0.1f));
    }
}

void FrameScrollCases() {
    Case("drawing: what draws itself follows in place and size, and is not turned");
    Interface ui;
    Run(PIECES);
    Run(ANIMATIONS);
    // The middle of the ScrollFrame, 150 and 150, is not that of the window, 200 and 150.
    Run(R"(DAnim('DB', DGroup, 1) DAnim('DC', DGroup, 1) DFrame('DOuter', DRoot, 0, 0, 500, 500) DFrame('DWin', DOuter, 100, 100, 200, 100) DPiece('DWinT', 10, 100, 100, 200, 100, DWin)
        DScroll = CreateFrame('ScrollFrame', 'DScroll', DWin); DScroll:SetPoint('BOTTOMLEFT', DRoot, 'BOTTOMLEFT', 120, 120) DScroll:SetWidth(60) DScroll:SetHeight(60)
        DIn = CreateFrame('Frame', 'DIn', DScroll); DIn:SetWidth(60) DIn:SetHeight(200); DScroll:SetScrollChild(DIn); DTexture('DInT', DIn, 70)
        DFrame('DSpin', DIn, 130, 130, 20, 20) DPiece('DSpinT', 71, 130, 130, 20, 20, DSpin))");
    ui.Frame();
    ui.Frame();
    const std::vector<Kept> before = ui.Frame();
    const auto cutOf = [&]() {
        for (const Kept& kept : ui.Frame(0.0f)) {
            if (!kept.corners.empty() && kept.corners[0].c.g == 70 && kept.isCut) {
                return kept.scissor;
            }
        }

        return CRect{ 0.0f, 0.0f, 0.0f, 0.0f };
    };
    const CRect& root = Interface::Object("DRoot")->m_rect;
    const float unit = (root.maxX - root.minX) / 500.0f;
    // The window of the ScrollFrame in units, and the rectangle it shows.
    const auto shows = [&](float x, float y, float size) {
        CRect window;
        DDCToNDC(root.minX + x * unit, root.minY + y * unit, &window.minX, &window.minY);
        DDCToNDC(root.minX + (x + size) * unit, root.minY + (y + size) * unit, &window.maxX, &window.maxY);
        const CRect cut = cutOf();
        const bool isGood = std::fabs(cut.minX - window.minX) < 1.5f / 1024 && std::fabs(cut.maxX - window.maxX) < 1.5f / 1024 && std::fabs(cut.minY - window.minY) < 1.5f / 768 && std::fabs(cut.maxY - window.maxY) < 1.5f / 768;

        if (!isGood) {
            printf("    %.4f to %.4f, %.4f to %.4f in place of %.4f to %.4f, %.4f to %.4f\n", cut.minX, cut.maxX, cut.minY, cut.maxY, window.minX, window.maxX, window.minY, window.maxY);
        }

        return isGood;
    };
    const bool isScissored = cutOf().maxX > 0.0f;
    printf("    the window of the ScrollFrame is a %s\n", isScissored ? "scissor" : "viewport");
    PutWindow(ui, { 1.5f });
    CHECK(Fills(ui.Marked(70), 80, -105, 90, 300) && Fills(ui.Marked(71), 95, 120, 30, 30));
    CHECK(!isScissored || shows(80, 105, 90));
    // A quarter: its middle goes from 150, 150 to 200, 200, and it stays upright there.
    PutWindow(ui, { 1.0f, 0.25f });
    CHECK(Fills(ui.Marked(10), 150, 50, 100, 200) && Fills(ui.Marked(70), 170, 30, 60, 200) && Fills(ui.Marked(71), 180, 180, 20, 20));
    CHECK(!isScissored || shows(170, 170, 60));
    // One in it may turn: from there on it is a frame as any other.
    CHECK(Animate("DB", Change(EXT_ANIMATE_TURN, "DSpin", { 0.125f }, { 0.125f })) == 1 && Animate("DA", Change(EXT_ANIMATE_SCALE, "DWin", { 1.5f, 1.5f }, { 1.5f, 1.5f })) == 1);
    ui.Frame(0.0f);
    const float half = 15.0f * std::sqrt(2.0f);
    CHECK(Fills(ui.Marked(71), 110 - half, 135 - half, 2 * half, 2 * half));
    Run("DGroup:Stop()");
    ui.Frame();
    CHECK(IsSamePicture(ui.Frame(), before));
}

void FrameViewportCases() {
    Case("drawing: a model outside the screen is not drawn, one at its side is cut");
    Interface ui;
    Run(PIECES);
    Run(ANIMATIONS);
    Run(R"(DAnim('DB', DGroup, 1) DAnim('DC', DGroup, 1) DFrame('DOuter', DRoot, 0, 0, 500, 500) DFrame('DWin', DOuter, 100, 100, 200, 100)
        DModel = CreateFrame('Model', 'DModel', DWin) DModel:SetPoint('BOTTOMLEFT', DRoot, 'BOTTOMLEFT', 120, 120) DModel:SetWidth(60) DModel:SetHeight(60))");
    // Without a file it draws nothing, but its viewport is set and cleared. Never deleted: its destructor needs a scene.
    static CM2Model& s_bare = *new CM2Model;
    auto* model = static_cast<CSimpleModel*>(Interface::Object("DModel"));
    model->m_model = &s_bare;
    model->NotifyDrawLayerChanged(DRAWLAYER_ARTWORK);
    ui.Frame();
    ui.Frame();

    const CRect& root = Interface::Object("DRoot")->m_rect;
    const float unit = (root.maxX - root.minX) / 500.0f;
    const auto isWhole = [&]() {
        const CBoundingBox& viewport = ui.Device().m_viewport;
        return viewport.x.l == 0.0f && viewport.x.h == 1.0f && viewport.y.l == 0.0f && viewport.y.h == 1.0f;
    };
    // A square in the units of the scripts, brought into the screen or not.
    const auto isAt = [&](float x, float y, float size, bool isSqueezed = false) {
        CRect wanted;
        DDCToNDC(root.minX + x * unit, root.minY + y * unit, &wanted.minX, &wanted.minY);
        DDCToNDC(root.minX + (x + size) * unit, root.minY + (y + size) * unit, &wanted.maxX, &wanted.maxY);

        if (isSqueezed) {
            wanted = { std::max(wanted.minY, 0.0f), std::max(wanted.minX, 0.0f), std::min(wanted.maxY, 1.0f), std::min(wanted.maxX, 1.0f) };
        }

        const auto& cleared = ui.Device().m_cleared;
        const auto isNear = [](float one, float other) { return std::fabs(one - other) < 1e-4f; };

        return isWhole() && cleared.size() == 1 && isNear(cleared[0].x.l, wanted.minX) && isNear(cleared[0].x.h, wanted.maxX) && isNear(cleared[0].y.l, wanted.minY) && isNear(cleared[0].y.h, wanted.maxY);
    };
    const auto isAway = [&]() { return isWhole() && ui.Device().m_cleared.empty(); };

    CHECK(isAt(120, 120, 60));
    PutWindow(ui, { 1.5f });
    CHECK(isAt(80, 105, 90));
    PutWindow(ui, { 1.0f, 0.0f, -150.0f });
    CHECK(isAt(-30, 120, 60));
    PutWindow(ui, { 1.0f, 0.0f, 0.0f, -150.0f });
    CHECK(isAt(120, -30, 60));

    for (const Put& put : { Put{ 1.0f, 0.0f, -400.0f }, Put{ 1.0f, 0.0f, 3000.0f }, Put{ 1.0f, 0.0f, 0.0f, -400.0f }, Put{ 1.0f, 0.0f, 0.0f, 3000.0f }, Put{ 0.0f }, Put{ 1e-9f } }) {
        PutWindow(ui, put);
        CHECK(isAway());
    }

    // Larger than the 1024 pixels the device takes. From the start again, before the group is at its end.
    Run("DGroup:Stop()");
    PutWindow(ui, { 18.0f, 0.0f, 800.0f });
    CHECK(isAt(-440, -390, 1080, true));
    // At rest at the side of the screen it is squeezed, and beside it not drawn, as in the stock interface.
    Run("DGroup:Stop() DModel:SetPoint('BOTTOMLEFT', DRoot, 'BOTTOMLEFT', -30, 120)");
    ui.Frame();
    CHECK(isAt(-30, 120, 60, true));
    Run("DModel:SetPoint('BOTTOMLEFT', DRoot, 'BOTTOMLEFT', -300, 120)");
    ui.Frame();
    CHECK(isAway());
    model->m_model = nullptr;
}

void FrameWrongWayCases() {
    Case("drawing: a ScrollFrame smaller than its margins shows nothing, and one in a turned window that cuts shows all it holds");
    Interface ui;
    Run(R"(DFrame('DWin', DRoot, 100, 100, 200, 100)
        DScroll = CreateFrame('ScrollFrame', 'DScroll', DWin); DScroll:SetPoint('BOTTOMLEFT', DRoot, 'BOTTOMLEFT', 120, 120) DScroll:SetWidth(60) DScroll:SetHeight(60)
        DIn = CreateFrame('Frame', 'DIn', DScroll); DIn:SetWidth(60) DIn:SetHeight(200); DScroll:SetScrollChild(DIn); DTexture('DInT', DIn, 70)
        DFrame('DSpin', DIn, 125, 80, 10, 10) DTexture('DSpinT', DSpin, 71))");
    ui.Frame();
    ui.Frame();
    CHECK(!ui.Marked(70).empty());

    for (const char* margins : { "40, 40, 0, 0", "0, 0, 40, 40" }) {
        Run("DScroll:SetHitRectInsets(" + std::string(margins) + ")");
        ui.Frame();
        CHECK(ui.Marked(70).empty() && ui.Marked(71).empty());
    }

    Run(PIECES);
    Run(ANIMATIONS);
    Run("DAnim('DB', DGroup, 1) DAnim('DC', DGroup, 1)");
    PutWindow(ui, { 1.5f });
    CHECK(ui.Marked(70).empty());
    Run("DScroll:SetHitRectInsets(0, 0, 0, 0)");
    ui.Frame(0.0f);
    CHECK(!ui.Marked(70).empty());
    // The ScrollFrame cuts what it holds: a piece outside the turned window stays, as a text does.
    CHECK(Clip("DWin", EXT_CLIP_CHILDREN) == 1);
    PutWindow(ui, { 1.0f, 0.125f });
    CHECK(!ui.Marked(70).empty() && !ui.Marked(71).empty());
}

void FrameIconCases() {
    Case("drawing: the icons in a text follow its move and the alpha of the frames");
    Interface ui;
    Run(PIECES);
    Run(ANIMATIONS);
    Run("DText:SetPoint('BOTTOMLEFT', DRoot, 'BOTTOMLEFT', 0, 0) DText:SetVertexColor(1, 1, 0.5, 1)");
    ui.Frame();
    // Without a font no text makes its icons: this one is given to it as the client would.
    CSimpleFontString* text = static_cast<CSimpleFontString*>(ExtensionTables::WidgetDrawn(WidgetOfGlobal("DText")));
    CSimpleEmbeddedTexture* embedded = CSimpleFontString::GetEmbeddedTextureFromStorage();
    text->m_textures.LinkToTail(embedded);
    CSimpleTexture& icon = *embedded->m_texture;
    icon.m_texture = TextureCreateSolid(CImVector(0xFF, 0xFF, 0xFF, 0xFF));
    icon.SetPoint(FRAMEPOINT_BOTTOMLEFT, Interface::Object("DRoot"), FRAMEPOINT_BOTTOMLEFT, 0.1f, 0.1f, 1);
    icon.SetWidth(0.02f);
    icon.SetHeight(0.02f);
    ui.Frame();
    icon.Resize(1);
    const auto left = [&]() { return TextureShape::CornersOf(icon)[1]; };
    const C3Vector before = left();
    CHECK(Animate("DA", Change(EXT_ANIMATE_MOVE, "DText", { 0.0f, 0.0f }, { 20.0f, -10.0f })) == 1);
    Run("DAnim('DB', DGroup, 1) DGroup:Play()");
    const CRect& root = Interface::Object("DRoot")->m_rect;
    const float unit = (root.maxX - root.minX) / 500.0f;
    ui.Frame(0.5f);
    CHECK(IsNear(left().x - before.x, 10.0f * unit) && IsNear(left().y - before.y, -5.0f * unit) && icon.GetVertexAlpha() == 255);
    // Of its frame, faded by an animation: the stock alpha of a frame does not reach the icons.
    CHECK(Animate("DB", Change(EXT_ANIMATE_ALPHA, "DLate", { 1.0f }, { 0.0f })) == 1);
    ui.Frame(0.25f);
    CHECK(std::abs(icon.GetVertexAlpha() - 64) <= 1);
    Run("DLate:SetAlpha(0.5)");
    ui.Frame(0.0f);
    CHECK(std::abs(icon.GetVertexAlpha() - 128) <= 2);
    Run("DGroup:Stop()");
    ui.Frame();
    CHECK(icon.GetVertexAlpha() == 255 && !icon.m_animated && !icon.m_shape && IsNear(left().x, before.x) && IsNear(left().y, before.y));
    // The text goes while it moves: what the next one gets is clean.
    Run("DGroup:Play()");
    ui.Frame(0.5f);
    CHECK(icon.m_animated && icon.m_shape);
    text->FreeEmbeddedTextures();
    CHECK(!icon.m_animated && !icon.m_shape);
}

void AnimationHoldCases() {
    Case("drawing: an alpha held until its animation starts");
    Interface ui;
    Run(PIECES);
    Run(ANIMATIONS);
    const auto isAt = [&](float step, int wanted) {
        ui.Frame(step);
        const std::vector<CGxVertexPCT0> seen = ui.Marked(80);
        const int alpha = seen.empty() ? 0 : AlphaAt(ui, 80, 140, 120);

        if (std::abs(alpha - wanted) > 1) {
            printf("    %d in place of %d\n", alpha, wanted);
        }

        return std::abs(alpha - wanted) <= 1;
    };
    const auto fade = [](const char* animation, float from, float to, bool isHeld = true) {
        return Animate(animation, Change(EXT_ANIMATE_ALPHA, "DFirst", { from }, { to }, isHeld ? EXT_ANIMATION_HOLD_START : 0)) == 1;
    };

    // In after two seconds: not seen before, from the first picture on.
    Run("DA:SetStartDelay(2)");
    CHECK(fade("DA", 0, 1, false) && isAt(0, 255));
    Run("DGroup:Play()");
    CHECK(isAt(0, 255) && isAt(1, 255) && fade("DA", 0, 1) && isAt(0, 0) && isAt(0.9f, 0) && isAt(0.6f, 128) && isAt(0.6f, 255));
    Run("DGroup:Play()");
    CHECK(isAt(0, 0));
    Run("DGroup:Pause()");
    CHECK(isAt(5, 0));
    Run("DGroup:Stop()");
    CHECK(isAt(0, 255));
    // Stopped by itself it holds nothing, while the group goes on.
    Run("DAnim('DLong', DGroup, 9) DGroup:Play()");
    CHECK(isAt(0.5f, 0));
    Run("DA:Stop()");
    CHECK(isAt(0.5f, 255));
    Run("DGroup:Stop() DLong:SetDuration(0)");

    // In at once and out after three seconds: the second does not hold, whichever is first in the list.
    for (const char* names : { "DIn, DOut = DA, DAnim('DB', DGroup, 1)", "DIn, DOut = DB, DA" }) {
        Run(std::string(names) + " DIn:SetStartDelay(0) DOut:SetStartDelay(3) DGroup:Play()");
        CHECK(fade("DIn", 0, 1) && fade("DOut", 1, 0));
        CHECK(isAt(0, 0) && isAt(0.5f, 128) && isAt(1.5f, 255) && isAt(1.5f, 128) && isAt(0.6f, 255));
    }

    // Both wait: the first to start holds, and so it does on the way back, once both are before their start again.
    Run("DIn:SetStartDelay(1) DIn:SetEndDelay(2) DGroup:SetLooping('BOUNCE') DGroup:Play()");
    CHECK(isAt(0, 0) && isAt(0.9f, 0) && isAt(0.6f, 128) && isAt(1.0f, 255) && isAt(1.0f, 128) && isAt(0.5f, 0));
    CHECK(isAt(0.5f, 128) && isAt(0.6f, 255) && isAt(1.4f, 128) && isAt(1.0f, 0));
    // It ends on the way back, and what holds then is kept.
    CHECK(s_drawing.set_group_end(WidgetOfGlobal("DGroup"), EXT_GROUP_KEEP_ALPHA) == 1);
    Run("DGroup:Finish()");
    CHECK(isAt(2, 0) && isAt(1, 0));
    Run("T_READ = DFirst:GetAlpha() DFirst:SetAlpha(1) DIn:SetEndDelay(0) DGroup:SetLooping('NONE')");
    CHECK(Number("T_READ") == 0 && isAt(0, 255) && s_drawing.set_group_end(WidgetOfGlobal("DGroup"), 0) == 1);

    // One that adds, one of another target, and one of a later order, which holds once its order comes.
    CHECK(GiveBack("DIn") == 1 && GiveBack("DOut") == 1);
    CHECK(Animate("DIn", Change(EXT_ANIMATE_ALPHA, "DFirst", { -0.5f }, { 0.0f }, EXT_ANIMATION_HOLD_START | EXT_ANIMATION_ADD)) == 1 && Animate("DOut", Change(EXT_ANIMATE_ALPHA, "DLast", { 0.0f }, { 1.0f })) == 1);
    Run("DOut:SetStartDelay(0) DGroup:Play()");
    CHECK(isAt(0.5f, 128) && isAt(1.0f, 191));
    Run("DGroup:Stop() DGroup = DOwn:CreateAnimationGroup() DAnim('DIn', DGroup, 1) DAnim('DOut', DGroup, 1, 2, 1)");
    CHECK(fade("DIn", 1, 0.5f) && fade("DOut", 0.25f, 1));
    Run("DGroup:Play()");
    CHECK(isAt(0, 255) && isAt(0.5f, 191) && isAt(0.6f, 64) && isAt(0.5f, 64) && isAt(0.9f, 160) && isAt(0.6f, 255));
}

void AnimationStartCases() {
    Case("drawing: what waits for its start stands at its first numbers");
    Interface ui;
    Run(PIECES);
    Run(ANIMATIONS);
    const auto isAt = [&](float step, float wanted) {
        ui.Frame(step);
        const std::vector<CGxVertexPCT0> seen = ui.Marked(80);
        const CRect& root = Interface::Object("DRoot")->m_rect;
        const float left = seen.empty() ? -1.0f : (Bounds(seen).minX - root.minX) / (root.maxX - root.minX) * 500.0f - 100.0f;

        if (std::fabs(left - wanted) >= 0.05f) {
            printf("    %.3f in place of %.3f\n", left, wanted);
        }

        return std::fabs(left - wanted) < 0.05f;
    };
    const auto move = [](const char* animation, float from, float to, uint32_t flags = 0, const char* target = "DFirst") {
        return Animate(animation, Change(EXT_ANIMATE_MOVE, target, { from }, { to }, flags)) == 1;
    };
    const auto looks = [&](float step) {
        ui.Frame(step);
        return ui.Marked(80);
    };
    const auto areSame = [](const std::vector<CGxVertexPCT0>& one, const std::vector<CGxVertexPCT0>& other) {
        return one.size() == other.size() && !one.empty() && !std::memcmp(one.data(), other.data(), one.size() * sizeof(CGxVertexPCT0));
    };

    // Each kind looks in its delay as it does at its start without one. The alpha alone waits at what the piece has.
    const std::vector<CGxVertexPCT0> rest = looks(0);

    for (const uint32_t property : { 1u, 2u, 3u, 4u, 5u, 6u, 8u }) {
        ext_drawing_animation change = Change(property, "DFirst", { 0.1f, 0.8f, 0.2f, 0.9f }, { 0.4f, 0.6f, 0.9f, 0.2f });
        change.columns = change.rows = 3;
        change.frames = 9;

        // The green of a piece is its mark.
        if (property == EXT_ANIMATE_COLOUR) {
            change.from[1] = change.to[1] = 80.0f / 255.0f;
        }

        Run("DA:SetStartDelay(0) DGroup:Play()");
        CHECK(Animate("DA", change) == 1);
        const std::vector<CGxVertexPCT0> first = looks(0);
        Run("DGroup:Stop() DA:SetStartDelay(1) DGroup:Play()");
        const std::vector<CGxVertexPCT0>& wanted = property == EXT_ANIMATE_ALPHA ? rest : first;
        CHECK(!areSame(first, rest) && areSame(looks(0), wanted) && areSame(looks(0.9f), wanted) && !areSame(looks(0.6f), first));
        // Stopped in the delay it is as before, at once.
        Run("DGroup:Stop() DGroup:Play()");
        CHECK(areSame(looks(0.5f), wanted));
        Run("DGroup:Stop()");
        CHECK(areSame(looks(0), rest));
    }

    // A sweep is drawn by the program, in the same corners.
    ui.Renderer().m_hasPrograms = true;
    Run("DGroup:Play()");
    CHECK(Animate("DA", Change(EXT_ANIMATE_ANGLES, "DFirst", { 0.1f, 0.8f }, { 0.3f, 0.6f })) == 1);

    for (const float from : { 0.1f, 0.2f }) {
        const std::vector<const Kept*> looked = Looked(ui.Frame(from == 0.1f ? 0.9f : 0.6f));
        CHECK(looked.size() == 1 && IsNear(looked[0]->looked.look.from, from) && IsNear(looked[0]->looked.look.to, 0.9f - from));
    }

    Run("DGroup:Stop()");

    // Changed in its delay, paused there, and given back.
    Run("DGroup:Play()");
    CHECK(move("DA", 10, 20) && isAt(0.5f, 10) && move("DA", 30, 20) && isAt(0, 30) && move("DA", 30, 20, 0, "DLast") && isAt(0, 0) && move("DA", 30, 20));
    Run("DGroup:Pause()");
    CHECK(isAt(5, 30));
    Run("DGroup:Play()");
    CHECK(isAt(1, 25) && GiveBack("DA") == 1 && isAt(0, 0));
    Run("DGroup:Stop()");

    // There and back: the second does not hold while the first goes or is through, whichever is first in the list.
    for (const char* names : { "DGo, DBack = DA, DAnim('DB', DGroup, 1)", "DGo, DBack = DB, DA" }) {
        Run(std::string(names) + " DGo:SetStartDelay(0) DBack:SetStartDelay(3) DGroup:Play()");
        CHECK(move("DGo", 0, 20) && move("DBack", 20, 0) && isAt(0, 0) && isAt(0.5f, 10) && isAt(1.5f, 20) && isAt(1.5f, 10) && isAt(0.6f, 0));
    }

    // Both wait: the first to start holds, what adds as well as what replaces.
    Run("DGo:SetStartDelay(1) DGroup:Play()");
    CHECK(move("DGo", 5, 20) && isAt(0, 5) && isAt(0.9f, 5) && isAt(0.6f, 12.5f) && isAt(1, 20) && isAt(1, 10));
    Run("DGroup:Stop() DGroup:Play()");
    CHECK(move("DGo", 5, 20, EXT_ANIMATION_ADD) && isAt(0, 5) && isAt(1.5f, 12.5f) && isAt(2, 20 + 10));
    // Another kind on the same target holds beside it.
    Run("DGroup:Stop() DGroup:Play()");
    CHECK(move("DGo", 5, 20) && Animate("DBack", Change(EXT_ANIMATE_SCALE, "DFirst", { 2.0f, 1.0f }, { 1.0f, 1.0f })) == 1 && isAt(0, 5 - 40));

    // In a later order it waits for its turn, and holds from there.
    Run("DGroup:Stop() DGroup = DOwn:CreateAnimationGroup() DAnim('DGo', DGroup, 1) DAnim('DBack', DGroup, 1, 2, 1) DGroup:Play()");
    CHECK(move("DGo", 5, 20) && move("DBack", 50, 60) && isAt(0, 5) && isAt(0.5f, 12.5f) && isAt(0.7f, 50) && isAt(0.5f, 50) && isAt(0.8f, 55) && isAt(0.6f, 0));
    Run("DGroup:Play()");
    CHECK(GiveBack("DGo") == 1 && isAt(0.5f, 0) && isAt(0.7f, 50));
    Run("DGroup:Stop()");

    // Two groups: the one that plays holds until the later one starts, whichever of them adds.
    Run("DGroup, DLater = DOwn:CreateAnimationGroup(), DOwn:CreateAnimationGroup() DAnim('DGo', DGroup, 2) DAnim('DBack', DLater, 1, 1, 1)");
    CHECK(move("DGo", 0, 20) && move("DBack", 50, 60));
    Run("DGroup:Play()");
    CHECK(isAt(0.5f, 5));
    Run("DLater:Play()");
    CHECK(isAt(0, 5) && isAt(0.5f, 10) && isAt(0.7f, 52) && isAt(0.5f, 57) && isAt(0.5f, 0));
    CHECK(move("DBack", 50, 60, EXT_ANIMATION_ADD));
    Run("DGroup:Play() DLater:Play()");
    CHECK(isAt(0.5f, 5) && isAt(1, 15 + 55) && isAt(1, 0));
    // Both wait: the one that was played last holds, until the first has begun.
    CHECK(move("DGo", 5, 25) && move("DBack", 50, 60));
    Run("DGo:SetStartDelay(1) DBack:SetStartDelay(3) DGroup:Play() DLater:Play()");
    CHECK(isAt(0.5f, 50) && isAt(1, 10) && isAt(1, 20) && isAt(1, 55) && isAt(1, 0));
    // Another property is nobody's business.
    CHECK(Animate("DBack", Change(EXT_ANIMATE_SCALE, "DFirst", { 2.0f, 1.0f }, { 1.0f, 1.0f })) == 1);
    Run("DGo:SetStartDelay(0) DGroup:Play() DLater:Play()");
    CHECK(isAt(1, 15 - 40));
    Run("DGroup:Stop() DLater:Stop()");
}

void PlayFromCases() {
    Case("drawing: a group played from the middle");
    Interface ui;
    Run(PIECES);
    Run(ANIMATIONS);
    const uint64_t group = WidgetOfGlobal("DGroup");
    const auto plays = [&](float seconds) { return s_drawing.play_from(group, seconds) == 1; };
    const auto isAt = [&](float step, float wanted) {
        ui.Frame(step);
        const std::vector<CGxVertexPCT0> seen = ui.Marked(80);
        const CRect& root = Interface::Object("DRoot")->m_rect;
        const float left = seen.empty() ? -1.0f : (Bounds(seen).minX - root.minX) / (root.maxX - root.minX) * 500.0f - 100.0f;

        if (std::fabs(left - wanted) >= 0.05f) {
            printf("    %.3f in place of %.3f\n", left, wanted);
        }

        return std::fabs(left - wanted) < 0.05f;
    };
    const auto told = [](const char* wanted) {
        const bool good = String("T_TOLD") == wanted;

        if (!good) {
            printf("    told %s in place of %s\n", String("T_TOLD").c_str(), wanted);
        }

        Run("T_TOLD = ''");
        return good;
    };
    Run(R"(T_TOLD = ''
        function DTell(object, event, word) object:SetScript(event, function() T_TOLD = T_TOLD .. word end) end
        DAnim('DB', DGroup, 1, 2) DTell(DA, 'OnFinished', 'a') DTell(DB, 'OnFinished', 'b')
        DTell(DGroup, 'OnPlay', 'p') DTell(DGroup, 'OnLoop', 'l') DTell(DGroup, 'OnFinished', 'f') DTell(DGroup, 'OnStop', 's')
        DA:SetStartDelay(1))");
    CHECK(Animate("DA", Change(EXT_ANIMATE_MOVE, "DFirst", { 10.0f }, { 20.0f })) == 1 && Animate("DB", Change(EXT_ANIMATE_MOVE, "DFirst", { 30.0f }, { 40.0f })) == 1);

    // In the delay, in the first order, in the second one, past the end; and from the start.
    CHECK(plays(0.5f) && isAt(0, 10) && isAt(0.6f, 11) && told("p"));
    Run("DGroup:Stop()");
    CHECK(told("s") && plays(1.3f) && isAt(0.1f, 14) && isAt(0.1f, 15) && told("p"));
    Run("DGroup:Stop()");
    CHECK(told("s") && plays(2.5f) && isAt(0, 35) && isAt(0.1f, 36) && told("pa") && isAt(0.5f, 0) && told("bf"));
    CHECK(plays(3.0f) && isAt(0, 0) && told("pabf") && plays(86400.0f) && isAt(100, 0) && told("pabf") && plays(0) && isAt(1.5f, 15) && told("p"));
    // The time of a frame is still cut at a minute, that of the call is not.
    Run("DGroup:Stop() DA:SetDuration(200)");
    CHECK(told("s") && plays(101) && isAt(0, 15) && isAt(500, 18));
    Run("DGroup:Stop() DA:SetDuration(1) T_TOLD = ''");

    // The third time through, on the way there and on the way back: one turn is told at most.
    Run("DGroup:SetLooping('REPEAT')");
    CHECK(plays(6 + 1.5f) && isAt(0, 15) && told("p") && isAt(1.0f, 35) && told("a") && isAt(0.6f, 10) && told("bl"));
    Run("DGroup:Stop() DGroup:SetLooping('BOUNCE') T_TOLD = ''");
    CHECK(plays(12 + 1.5f) && isAt(0, 15) && told("p"));
    Run("DGroup:Stop()");
    CHECK(told("s") && plays(12 + 3.5f) && isAt(0, 35) && told("pabl"));
    // Asked in OnPlay to finish, it ends the first time through.
    Run("DGroup:Stop() DGroup:SetScript('OnPlay', function() DGroup:Finish() end) T_TOLD = ''");
    CHECK(plays(13.5f) && isAt(0, 0) && told("abf"));
    Run("DGroup:SetLooping('NONE')");

    // Stopped, or paused, before that update; and stopped then played again.
    Run("DGroup:SetScript('OnPlay', function() DGroup:Stop() end)");
    CHECK(plays(2.5f) && isAt(0, 0) && told("s"));
    Run("DGroup:SetScript('OnPlay', nil) DGroup:Play()");
    CHECK(isAt(1.5f, 15));
    Run("DGroup:Stop()");
    CHECK(told("s") && plays(2.5f));
    Run("DGroup:Stop() DGroup:Play()");
    CHECK(isAt(1.5f, 15));
    Run("DGroup:Stop()");
    CHECK(plays(2.5f));
    Run("DGroup:Pause()");
    CHECK(isAt(0.1f, 10) && !plays(1));
    Run("DGroup:Play() T_TOLD = ''");
    CHECK(isAt(0.1f, 36) && told("a") && !plays(1) && isAt(0, 36));
    Run("DGroup:Stop()");
    // Hidden, the seconds wait.
    Run("DGroups:Hide()");
    CHECK(plays(2.5f) && isAt(0.1f, 10));
    Run("DGroups:Show()");
    CHECK(isAt(0.1f, 36));
    Run("DGroup:Stop() T_TOLD = ''");

    // A script that plays it again as it ends starts from the beginning; asked there from the middle, it still plays.
    Run("DGroup:SetScript('OnFinished', function() T_TOLD = T_TOLD .. 'f' DGroup:Play() end)");
    CHECK(plays(5000) && isAt(1.5f, 15) && told("abf"));
    Run("DGroup:Stop()");
    static int s_answer;
    s_answer = -1;
    FrameScript_RegisterFunction("DPlayFrom", [](lua_State*) -> int { s_answer = s_drawing.play_from(WidgetOfGlobal("DGroup"), 1.0f); return 0; });
    Run("DGroup:SetScript('OnFinished', DPlayFrom)");
    CHECK(plays(3) && isAt(0.1f, 0) && s_answer == 0);
    Run("DGroup:SetScript('OnFinished', nil)");

    // Two fades on one piece with the first held.
    Run("DGroup = DOwn:CreateAnimationGroup() DAnim('DA', DGroup, 1, 1, 1) DAnim('DB', DGroup, 1, 1, 3)");
    const auto isPlayed = [](float seconds) { return s_drawing.play_from(WidgetOfGlobal("DGroup"), seconds) == 1; };
    CHECK(Animate("DA", Change(EXT_ANIMATE_ALPHA, "DFirst", { 0.0f }, { 1.0f }, EXT_ANIMATION_HOLD_START)) == 1 && Animate("DB", Change(EXT_ANIMATE_ALPHA, "DFirst", { 1.0f }, { 0.0f }, EXT_ANIMATION_HOLD_START)) == 1 && isPlayed(0.5f));
    ui.Frame(0);
    CHECK(ui.Marked(80).empty() || AlphaAt(ui, 80, 140, 120) == 0);
    Run("DGroup:Stop()");
    CHECK(isPlayed(3.5f));
    ui.Frame(0);
    CHECK(std::abs(AlphaAt(ui, 80, 140, 120) - 128) <= 1);
    Run("DGroup:Stop()");

    // Refused.
    for (const float seconds : { -0.1f, 86401.0f, NAN, INFINITY, -INFINITY }) {
        CHECK(!plays(seconds));
    }

    for (const char* other : { "DA", "DGroups", "DFirst", "DText" }) {
        CHECK(s_drawing.play_from(WidgetOfGlobal(other), 1) == 0);
    }

    CHECK(s_drawing.play_from(0, 1) == 0 && s_drawing.play_from(0xFFFFFFFFFFFFFFFF, 1) == 0);
    Run("DNone = DOwn:CreateAnimationGroup() DA:SetDuration(0) DA:SetStartDelay(0) DB:SetDuration(0) DB:SetStartDelay(0)");
    CHECK(s_drawing.play_from(WidgetOfGlobal("DNone"), 1) == 0 && !isPlayed(1));
    std::thread([&]() { CHECK(!plays(1)); }).join();
    CHECK(plays(1));
}

void AnimationEdgeCases() {
    Case("drawing: animations and groups without a time, and pictures near the most pieces");
    Interface ui;
    ui.Renderer().m_hasPrograms = true;
    Run(PIECES);
    Run(ANIMATIONS);
    ui.Frame();
    // Played after the update of its frame, beside a longer one: it stands at its end at once.
    Run("DAnim('DB', DGroup, 1) DA:SetDuration(0) DLate:SetScript('OnUpdate', function() DLate:SetScript('OnUpdate', nil) DGroup:Play() end)");
    CHECK(Animate("DA", Change(EXT_ANIMATE_MOVE, "DFirst", { 5.0f }, { 50.0f })) == 1);
    ui.Frame(0.1f);
    CHECK(Fills(ui.Marked(80), 150, 100, 80, 40));
    ui.Frame(0.1f);
    CHECK(Fills(ui.Marked(80), 150, 100, 80, 40));
    // All of the group without a time.
    Run("DGroup:Stop() DB:SetDuration(0) T_DONE = 0 DGroup:SetScript('OnFinished', function() T_DONE = 1 end) DGroup:Play()");
    ui.Frame(0.1f);
    ui.Frame(0.1f);
    CHECK(Fills(ui.Marked(80), 100, 100, 80, 40) && Number("T_DONE") == 0);
    Run("DGroup:Stop() DA:SetDuration(1) DB:SetDuration(1)");

    // 32 by 32 pieces, as many as there may be: a move adds one each way, and the picture stays in pieces. Each has 16 corners, as
    // the half pixel at its sides is drawn by itself.
    ext_drawing_picture tiles = { sizeof(ext_drawing_picture), EXT_PICTURE_REPEAT_X | EXT_PICTURE_REPEAT_Y, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0 };
    Run("DFirst:SetWidth(256) DFirst:SetHeight(256)");
    CHECK(Picture("DFirst", tiles) == 1 && Animate("DA", Change(EXT_ANIMATE_COORDINATES, "DFirst", { 0.0f, 0.0f }, { 1.0f, 1.0f })) == 1);
    ui.Frame();
    CHECK(ui.Marked(80).size() == 16 * 32 * 32);
    Run("DGroup:Play()");
    ui.Frame(0.25f);
    CHECK(ui.Marked(80).size() > 16 * 32 * 32);
    // 490 with an effect.
    Run("DFirst:SetWidth(8 * 49) DFirst:SetHeight(80)");
    CHECK(Effect("DFirst", { .grey = 0.3f }) == 1);
    ui.Frame(0.0f);
    CHECK(ui.Marked(80).size() > 16 * 49 * 10);
}

void AnimationLifeCases() {
    Case("drawing: targets, animations, groups and frames that end in any order, also in the scripts of the animation");
    {
        Interface ui;
        Run(PIECES);
        Run(ANIMATIONS);
        const auto goes = [&](const char* target) { return Animate("DA", Change(EXT_ANIMATE_MOVE, target, { 10.0f }, { 20.0f })) == 1; };
        // The target first, in the middle: the time goes on, and the end comes.
        Run("T_DONE = 0 DGroup:SetScript('OnFinished', function() T_DONE = T_DONE + 1 end) DGroup:Play()");
        CHECK(goes("DFirst"));
        ui.Frame(0.5f);
        delete TextureOf("DFirst");
        ui.Frame(0.1f);
        CHECK(ui.Marked(80).empty() && Number("T_DONE") == 0);
        ui.Frame(0.5f);
        CHECK(Number("T_DONE") == 1);
        // The frame of the target with it.
        Run("DPiece('DFirst', 80, 100, 100, 80, 40, DEarly) DGroup:Play()");
        CHECK(goes("DFirst"));
        ui.Frame(0.5f);
        delete Interface::Object("DEarly");
        ui.Frame(0.1f);
        CHECK(GiveBack("DA") == 1);
        ui.Frame(0.6f);
        CHECK(Number("T_DONE") == 2);
        // The frame of the group: the target is put back.
        CHECK(goes("DLast"));
        Run("DGroup:Play()");
        ui.Frame(0.5f);
        CHECK(Fills(ui.Marked(81), 215, 200, 80, 40));
        const uint64_t animation = WidgetOfGlobal("DA");
        const uint64_t group = WidgetOfGlobal("DGroup");
        delete Interface::Object("DGroups");
        ui.Frame(0.1f);
        CHECK(Fills(ui.Marked(81), 200, 200, 80, 40) && !TextureOf("DLast")->m_shape && !TextureOf("DLast")->m_animated);
        CHECK(s_drawing.set_animation(animation, nullptr) == 0 && s_drawing.set_group_end(group, 1) == 0);
        // A frame that holds the group and its own target, playing. The interface ends below with one more that plays.
        Run("DFrame('DBoth', DRoot, 0, 0, 100, 100) DPiece('DMine', 83, 0, 0, 10, 10, DBoth) DGroup = DBoth:CreateAnimationGroup() DAnim('DA', DGroup, 1) DGroup:Play()");
        CHECK(Animate("DA", Change(EXT_ANIMATE_ALPHA, "DBoth", { 1.0f }, { 0.0f })) == 1 && s_drawing.set_group_end(WidgetOfGlobal("DGroup"), 1) == 1);
        Run("DAnim('DB', DGroup, 1)");
        CHECK(Animate("DB", Change(EXT_ANIMATE_COORDINATES, "DMine", { 0.0f }, { 1.0f })) == 1);
        ui.Frame(0.5f);
        delete Interface::Object("DBoth");
        ui.Frame(0.1f);

        // Scripts of the animation that hide, stop, play and change things.
        Run(R"(DFrame('DGroups', DRoot, 0, 0, 500, 500) DPiece('DOwn', 82, 300, 300, 80, 40, DGroups)
            DGroup = DOwn:CreateAnimationGroup() DAnim('DA', DGroup, 1) DAnim('DB', DGroup, 1, 2))");
        CHECK(goes("DLast") && Animate("DB", Change(EXT_ANIMATE_ALPHA, "DLate", { 1.0f }, { 0.5f })) == 1);
        Run("DA:SetScript('OnUpdate', function() DGroup:Stop() end) DGroup:Play()");
        ui.Frame(0.5f);
        CHECK(Fills(ui.Marked(81), 200, 200, 80, 40) && !TextureOf("DLast")->m_shape);
        Run("DA:SetScript('OnUpdate', function() DLast:Hide() DGroups:Hide() end) DGroup:Play()");
        ui.Frame(0.5f);
        CHECK(ui.Marked(81).empty());
        Run("DA:SetScript('OnUpdate', nil) DLast:Show() DGroups:Show()");
        ui.Frame(0.1f);
        CHECK(Fills(ui.Marked(81), 216, 200, 80, 40));
        Run("DGroup:Stop() DA:SetScript('OnFinished', function() DGroup:Stop() DGroup:Play() end) DGroup:Play()");
        ui.Frame(1.0f);
        // The client goes on to the next order all the same: this one counts as through.
        CHECK(Fills(ui.Marked(81), 220, 200, 80, 40));
        Run("DGroup:Stop() DA:SetScript('OnFinished', nil) DGroup:SetScript('OnFinished', function() DLast:Hide() DLate:Hide() DGroup:Play() end) DGroup:Play()");
        ui.Frame(1.0f);
        ui.Frame(1.1f);
        Run("DGroup:SetScript('OnFinished', nil) DLast:Show() DLate:Show()");
        ui.Frame(0.5f);
        CHECK(Fills(ui.Marked(81), 216, 200, 80, 40));
        // The group is played again by the script of an update of the frame that is updated last.
        Run("DLate:SetScript('OnUpdate', function() DGroup:Stop() DGroup:Play() end)");
        ui.Frame(0.5f);
        CHECK(Fills(ui.Marked(81), 210, 200, 80, 40));
        Run("DLate:SetScript('OnUpdate', nil)");
    }

    {
        // The scripts of the end of a group stop it, pause it or hide what holds it, whose script stops it, forward and on the way back.
        // Many groups, as what lies behind the list of the orders is anything.
        Interface ui;
        Run(R"(T_ENDS, T_LEFT, T_GROUPS = 0, 0, {}
            for i = 1, 400 do
                local frame = CreateFrame('Frame', nil, UIParent) frame:SetWidth(10) frame:SetHeight(10) frame:SetPoint('CENTER')
                local group = frame:CreateAnimationGroup() T_GROUPS[i] = group
                local first = group:CreateAnimation('Animation') first:SetDuration(0.1) first:SetOrder(1)
                for order = 2, i % 4 + 1 do local more = group:CreateAnimation('Animation') more:SetDuration(0.1) more:SetOrder(order) end
                if i % 8 > 3 then group:SetLooping('BOUNCE') group:SetScript('OnLoop', function(self, state) if state == 'REVERSE' then self:Finish() end end) end
                frame:SetScript('OnHide', function() group:Stop() first:Stop() end)
                group:SetScript('OnFinished', function() T_ENDS = T_ENDS + 1 if i % 3 == 0 then group:Stop() elseif i % 3 == 1 then group:Pause() else frame:Hide() end end)
                group:Play()
            end)");

        for (uint32_t frames = 0; frames < 20; frames++) {
            ui.Frame(0.06f);
        }

        Run("for i = 1, 400 do if T_GROUPS[i]:IsPlaying() or T_GROUPS[i]:IsPaused() then T_LEFT = T_LEFT + 1 end end");
        CHECK(Number("T_ENDS") == 400 && Number("T_LEFT") == 0);
    }

    // After a reload nothing of the interface before is known.
    Interface ui;
    Run(PIECES);
    Run(ANIMATIONS);
    ui.Frame(0.5f);
    CHECK(ui.Marked(80).size() == 4 && ui.Marked(81).size() == 4 && !TextureOf("DLast")->m_animated);
}

void AnimationCostCases() {
    Case("drawing: a batch is not built again for what is read at each draw");
    Interface ui;
    ui.Renderer().m_hasPrograms = true;
    Run(PIECES);
    Run(ANIMATIONS);
    ui.Frame();
    const auto builds = [&](float step) {
        ui.m_top->OnLayerUpdate(step);
        const bool isBuilt = std::ranges::any_of(ui.m_top->m_strata, [](const CFrameStrata* strata) { return strata->batchDirty != 0; });
        ui.Frame(0.0f);
        return isBuilt;
    };

    for (const uint32_t property : { 1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u }) {
        ext_drawing_animation change = Change(property, "DLast", { 0.9f, 0.1f, 0.2f, 0.9f }, { 0.1f, 0.9f, 0.9f, 0.2f });
        change.columns = change.rows = 3;
        change.frames = 9;
        CHECK(Animate("DA", change) == 1 && !builds(0.1f));
        Run("DGroup:Play()");
        CHECK(builds(0.1f) && !builds(0.1f) && !builds(0.3f) && !builds(0.1f));
        Run("DGroup:Stop()");
        CHECK(builds(0.0f) && !builds(0.1f));
    }

    // From white to a colour the batch is sorted anew, once.
    Run("DLast:SetVertexColor(1, 1, 1)");
    CHECK(Animate("DA", Change(EXT_ANIMATE_ALPHA, "DLast", { 1.0f }, { 0.0f })) == 1 && builds(0.0f));
    Run("DA:SetStartDelay(1) DGroup:Play()");
    CHECK(!builds(0.5f) && builds(0.6f) && !builds(0.1f));
    Run("DGroup:Stop()");
    CHECK(builds(0.0f) && !TextureOf("DLast")->m_shape && !TextureOf("DLast")->m_colorCount);
}

void OwnDrawingCases() {
    Case("drawing: a cooldown and a status bar that do not draw their own");
    Interface ui;
    FrameXML_RegisterFactory("Cooldown", CGCooldown::Create, false);
    CGCooldown::CreateScriptMetaTable();
    Run(R"(DFrame('DHold', DRoot, 0, 0, 500, 500)
        DBar = CreateFrame('StatusBar', 'DBar', DHold) DBar:SetPoint('BOTTOMLEFT', DRoot, 'BOTTOMLEFT', 100, 100) DBar:SetWidth(100) DBar:SetHeight(20)
        DBar:SetStatusBarTexture(DTexture('DBarT', DBar, 70)) DBar:SetMinMaxValues(0, 10) DBar:SetValue(5)
        DTexture('DBarU', DBar, 71) DFrame('DBarF', DBar, 0, 0, 20, 20) DTexture('DBarV', DBarF, 72)
        DCool = CreateFrame('Cooldown', 'DCool', DHold) DCool:SetPoint('BOTTOMLEFT', DRoot, 'BOTTOMLEFT', 300, 100) DCool:SetWidth(40) DCool:SetHeight(40)
        DTexture('DCoolT', DCool, 73)
        T_HIDES = 0 DCool:SetScript('OnHide', function() T_HIDES = T_HIDES + 1 end))");
    ui.Frame();
    const size_t before = ui.Frame().size();
    CHECK(Fills(ui.Marked(70), 100, 100, 50, 20));
    const uint64_t bar = WidgetOfGlobal("DBar");
    CHECK(s_drawing.set_own_drawing(bar, 0) == 1);
    ui.Frame();
    CHECK(ui.Marked(70).empty() && ui.Marked(71).size() == 4 && ui.Marked(72).size() == 4 && Interface::Object("DBar")->m_drawingFlags == CSimpleFrame::OWN_DRAWING_OFF);
    // The bar still follows its value, and another file is not drawn either.
    Run("DBar:SetValue(8) DBar:SetStatusBarTexture(DTexture('DBarW', DBar, 74))");
    ui.Frame();
    ui.Frame();
    CHECK(ui.Marked(74).empty());
    // One that was drawn in the same layer before it becomes the bar, of a frame that had none.
    Run("DBare = CreateFrame('StatusBar', 'DBare', DHold) DBare:SetPoint('BOTTOMLEFT', DRoot, 'BOTTOMLEFT', 100, 200) DBare:SetWidth(100) DBare:SetHeight(20) DTexture('DBareT', DBare, 75)");
    CHECK(s_drawing.set_own_drawing(WidgetOfGlobal("DBare"), 0) == 1);
    ui.Frame();
    ui.Frame();
    CHECK(ui.Marked(75).size() == 4);
    Run("DBare:SetStatusBarTexture(DBareT)");
    ui.Frame();
    CHECK(ui.Marked(75).empty());
    Run("DBare:Hide()");
    CHECK(s_drawing.set_own_drawing(bar, 1) == 1 && !Interface::Object("DBar")->m_drawingFlags);
    CHECK(ui.Frame().size() == before && Fills(ui.Marked(74), 100, 100, 80, 20));

    // The files of a cooldown are not in the archive of the test: what counts is what it is asked to draw.
    CSimpleFrame* cooldown = Interface::Object("DCool");
    const uint64_t number = WidgetOfGlobal("DCool");
    cooldown->Hide();
    static_cast<CGCooldown*>(cooldown)->m_starTexture = TextureCreateSolid(CImVector(0xFF, 0xFF, 0xFF, 0xFF));
    static_cast<CGCooldown*>(cooldown)->SetCooldown(static_cast<uint32_t>(OsGetAsyncTimeMs()), 30);
    ui.Frame();
    const auto corners = [&]() {
        size_t all = 0;

        for (const Kept& kept : ui.Frame()) {
            all += kept.corners.size();
        }

        return all;
    };
    Run("T_HIDES = 0");
    const size_t drawn = corners();
    CHECK(s_drawing.set_own_drawing(number, 0) == 1 && corners() + CGCooldown::NUM_STAR_VERTS + CGCooldown::NUM_QUAD_VERTS == drawn && ui.Marked(73).size() == 4);
    CHECK(s_drawing.set_own_drawing(number, 1) == 1 && corners() == drawn && s_drawing.set_own_drawing(number, 0) == 1);
    // Its time goes on: the flash that nobody sees, then it hides.
    Sleep(40);
    ui.Frame();
    CHECK(static_cast<CGCooldown*>(cooldown)->m_flashing && cooldown->IsVisible() && Number("T_HIDES") == 0);
    static_cast<CGCooldown*>(cooldown)->m_startTime -= 2000;
    ui.Frame();
    CHECK(!cooldown->IsVisible() && Number("T_HIDES") == 1);
    CGCooldown::DestroyScriptMetaTable();
}

constexpr ext_drawing_text TEXT_STOCK = { sizeof(ext_drawing_text), 0, 1.0f, -1, 0, 0 };

int Text(const char* name, uint32_t lines, float scale = 1.0f, int32_t fadeStart = -1, int32_t fadeLength = 0) {
    const ext_drawing_text text = { sizeof(ext_drawing_text), lines, scale, fadeStart, fadeLength, 0 };
    return s_drawing.set_text(WidgetOfGlobal(name), &text);
}

int Look(const char* name, uint32_t flags) {
    return s_drawing.set_look(WidgetOfGlobal(name), flags);
}

int Scale(const char* name, float scale) {
    return s_drawing.set_scale(WidgetOfGlobal(name), scale);
}

void LookAnswerCases() {
    Case("drawing: the answers for the text, the look and the scale of a region");
    Interface ui;
    Run("DFrame('DOne', DRoot, 0, 0, 100, 100) DTexture('DOneT', DOne, 1) DOne:CreateFontString('DOneS') DOne:CreateAnimationGroup('DOneG')");
    const uint64_t frame = WidgetOfGlobal("DOne");
    const uint64_t texture = WidgetOfGlobal("DOneT");
    const uint64_t string = WidgetOfGlobal("DOneS");
    const uint64_t group = WidgetOfGlobal("DOneG");
    const CSimpleFontString* text = static_cast<CSimpleFontString*>(ExtensionTables::WidgetDrawn(string));
    const ext_drawing_text good = { sizeof(ext_drawing_text), 2, 1.5f, 3, 4, 0 };
    const auto answer = [&](const auto& change) {
        ext_drawing_text asked = good;
        change(asked);
        return s_drawing.set_text(string, &asked);
    };
    CHECK(answer([](auto&) {}) == 1 && (text->m_textLook == TextLook{ .maxLines = 2, .scale = 1.5f, .fadeStart = 3, .fadeLength = 4 }));

    for (const float scale : { NAN, INFINITY, -INFINITY, 0.0f, -1.0f, 0.009f, 100.1f }) {
        CHECK(answer([&](auto& asked) { asked.scale = scale; }) == 0 && s_drawing.set_scale(texture, scale) == 0 && s_drawing.set_scale(string, scale) == 0);
    }

    CHECK(answer([](auto& asked) { asked.struct_size = 23; }) == 0 && answer([](auto& asked) { asked.flags = 1; }) == 0 && answer([](auto& asked) { asked.fade_start = -2; }) == 0 && answer([](auto& asked) { asked.fade_start = 100001; }) == 0);
    CHECK(answer([](auto& asked) { asked.fade_length = 0; }) == 0 && answer([](auto& asked) { asked.fade_length = -1; }) == 0 && answer([](auto& asked) { asked.fade_start = -1; asked.fade_length = -1; }) == 0);
    CHECK(text->m_textLook->maxLines == 2 && text->m_textLook->scale == 1.5f && text->m_ownScale == 1.0f && TextureOf("DOneT")->m_ownScale == 1.0f);
    CHECK(answer([](auto& asked) { asked.struct_size = 200; asked.max_lines = 0xFFFFFFFF; asked.fade_start = 100000; asked.fade_length = 0x7FFFFFFF; }) == 1 && s_drawing.set_text(string, &TEXT_STOCK) == 1);
    CHECK(s_drawing.set_text(string, nullptr) == 1 && s_drawing.set_text(string, nullptr) == 1 && !text->m_textLook);

    for (uint32_t flags = 0; flags <= 8; flags++) {
        CHECK(s_drawing.set_look(frame, flags) == (flags < 4) && s_drawing.set_look(texture, flags) == (flags < 8 && !(flags & EXT_LOOK_FLAT)) && s_drawing.set_look(string, flags) == (flags < 8 && !(flags & EXT_LOOK_FLAT)));
        CHECK(CSimpleFrame::s_flatFrames == (flags >= 2));
    }

    CHECK(TextureOf("DOneT")->m_look == (CSimpleRegion::OWN_ALPHA | CSimpleRegion::WHOLE_PIXELS) && Interface::Object("DOne")->m_drawingFlags == (CSimpleFrame::OWN_ALPHA | CSimpleFrame::FLAT));
    // The clips have flags of their own.
    CHECK(s_drawing.set_clip(frame, 7) == 1 && s_drawing.set_clip(frame, 0) == 1 && Interface::Object("DOne")->m_drawingFlags == (CSimpleFrame::OWN_ALPHA | CSimpleFrame::FLAT));
    CHECK(s_drawing.set_look(frame, 0) == 1 && s_drawing.set_look(texture, 0) == 1 && s_drawing.set_look(string, 0) == 1 && !CSimpleFrame::s_flatFrames && !Interface::Object("DOne")->m_drawingFlags && !TextureOf("DOneT")->m_look);
    CHECK(s_drawing.set_scale(texture, 0.01f) == 1 && s_drawing.set_scale(texture, 100.0f) == 1 && s_drawing.set_scale(texture, 1.0f) == 1 && s_drawing.set_scale(string, 2.0f) == 1 && s_drawing.set_scale(string, 1.0f) == 1);

    for (const uint64_t other : { frame, texture, group, uint64_t(0), uint64_t(1), uint64_t(0xFFFFFFFFFFFFFFFF) }) {
        CHECK(s_drawing.set_text(other, &good) == 0 && s_drawing.set_text(other, nullptr) == 0);
    }

    for (const uint64_t other : { group, uint64_t(0), uint64_t(1), uint64_t(0xFFFFFFFFFFFFFFFF) }) {
        CHECK(s_drawing.set_look(other, 0) == 0 && s_drawing.set_look(other, 1) == 0 && s_drawing.set_scale(other, 1.0f) == 0);
    }

    CHECK(s_drawing.set_scale(frame, 1.0f) == 0);
    // The text an EditBox writes in keeps its size, another one of the same box does not have to.
    Run("DBox = CreateFrame('EditBox', 'DBox', DRoot) DBoxS = DBox:GetRegions() DBoxOwn = DBox:CreateFontString()");
    const uint64_t written = WidgetOfGlobal("DBoxS");
    const auto* writtenIn = static_cast<const CSimpleFontString*>(ExtensionTables::WidgetDrawn(written));
    CHECK(writtenIn && Scale("DBoxS", 2.0f) == 0 && Text("DBoxS", 0, 2.0f) == 0 && writtenIn->m_ownScale == 1.0f && !writtenIn->m_textLook);
    CHECK(Scale("DBoxS", 1.0f) == 1 && Text("DBoxS", 0, 1.0f, 2, 3) == 1 && writtenIn->m_textLook && s_drawing.set_text(written, nullptr) == 1 && Scale("DBoxOwn", 2.0f) == 1 && Text("DBoxOwn", 0, 2.0f) == 1);
    int answers = 0;
    std::thread([&]() { answers = s_drawing.set_text(string, &good) || s_drawing.set_text(string, nullptr) || s_drawing.set_look(frame, 2) || s_drawing.set_look(texture, 1) || s_drawing.set_scale(texture, 2.0f); }).join();
    CHECK(!answers && !text->m_textLook);
    CHECK(s_drawing.set_look(frame, 3) == 1 && s_drawing.set_look(frame, 3) == 1 && CSimpleFrame::s_ownAlphaFrames == 1 && s_drawing.set_look(frame, 2) == 1 && !CSimpleFrame::s_ownAlphaFrames && s_drawing.set_look(frame, 3) == 1);
    delete Interface::Object("DOne");
    CHECK(!CSimpleFrame::s_flatFrames && !CSimpleFrame::s_ownAlphaFrames && !s_drawing.set_look(frame, 0) && !s_drawing.set_look(texture, 0) && !s_drawing.set_text(string, nullptr) && !s_drawing.set_scale(texture, 1.0f));
}

void OwnAlphaCases() {
    Case("drawing: an alpha of its own in a frame that fades");
    Interface ui;
    Run(PIECES);
    Run(ANIMATIONS);
    Run(R"(DFrame('DFading', DRoot, 0, 0, 500, 500) DFrame('DInner', DFading, 0, 0, 500, 500) DFrame('DDeep', DInner, 0, 0, 500, 500)
        DPiece('DAbove', 10, 0, 0, 50, 50, DFading) DPiece('DKept', 11, 100, 0, 50, 50, DFading) DPiece('DIn', 12, 200, 0, 50, 50, DInner) DPiece('DLow', 13, 300, 0, 50, 50, DDeep)
        DFading:SetAlpha(0.5) DInner:SetAlpha(0.8) DKept:SetVertexColor(1, 11 / 255, 1, 0.6)
        DKeptS = DFading:CreateFontString('DKeptS') DKeptS:SetTextColor(1, 1, 1, 0.6))");
    const auto shows = [&](int above, int kept, int in, int low) {
        ui.Frame();
        const std::array found = { AlphaAt(ui, 10, 25, 25), AlphaAt(ui, 11, 125, 25), AlphaAt(ui, 12, 225, 25), AlphaAt(ui, 13, 325, 25) };
        const std::array wanted = { above, kept, in, low };
        const bool good = std::ranges::equal(found, wanted, [](int one, int other) { return std::abs(one - other) <= 1; });

        if (!good) {
            printf("    %d %d %d %d\n", found[0], found[1], found[2], found[3]);
        }

        return good;
    };
    const CSimpleRegion* text = ExtensionTables::WidgetDrawn(WidgetOfGlobal("DKeptS"));
    CHECK(shows(127, 76, 102, 102) && std::abs(text->DrawnColors()[0].a - 76) <= 1);
    Run("T_STOCK = DInner:GetEffectiveAlpha() .. ' ' .. DDeep:GetEffectiveAlpha() .. ' ' .. DInner:GetAlpha()");
    CHECK(Look("DKept", EXT_LOOK_OWN_ALPHA) == 1 && Look("DKeptS", EXT_LOOK_OWN_ALPHA) == 1 && shows(127, 153, 102, 102) && std::abs(text->DrawnColors()[0].a - 153) <= 1);
    CHECK(Look("DInner", EXT_LOOK_OWN_ALPHA) == 1 && shows(127, 153, 204, 204));
    // The scripts read what they did.
    Run("T_NOW = DInner:GetEffectiveAlpha() .. ' ' .. DDeep:GetEffectiveAlpha() .. ' ' .. DInner:GetAlpha()");
    CHECK(String("T_NOW") == String("T_STOCK"));
    // Any change above leaves them, one of their own does not.
    Run("DFading:SetAlpha(0.1)");
    CHECK(shows(25, 153, 204, 204));
    Run("DInner:SetAlpha(0.4) DDeep:SetAlpha(0.5) DKept:SetAlpha(0.2)");
    CHECK(shows(25, 51, 102, 51));
    Run("DInner:SetAlpha(0.8) DDeep:SetAlpha(1) DKept:SetAlpha(0.6) DFading:SetAlpha(1)");
    // What an animation of an extension makes of the frame above does not reach them either.
    CHECK(Animate("DA", Change(EXT_ANIMATE_ALPHA, "DFading", { 0.0f }, { 1.0f })) == 1);
    Run("DGroup:Play()");
    ui.Frame(0.25f);
    CHECK(shows(66, 153, 204, 204));
    CHECK(Animate("DA", Change(EXT_ANIMATE_ALPHA, "DInner", { 0.0f }, { 1.0f })) == 1);
    ui.Frame(0.24f);
    CHECK(shows(255, 153, 130, 130) || shows(255, 153, 133, 133));
    CHECK(GiveBack("DA") == 1);
    Run("DGroup:Stop() DFading:SetAlpha(0.5) DInner:SetAlpha(1)");
    // An alpha animation of the client on such a frame, and on the one above.
    Run("DOwnGroup = DInner:CreateAnimationGroup() DAnim('DDown', DOwnGroup, 1, 1, 0, 0, 'Alpha') DDown:SetChange(-0.4) DOwnGroup:Play()");
    ui.Frame(0.5f);
    CHECK(shows(127, 153, 204, 204));
    Run("DOwnGroup:Stop() DAboveGroup = DFading:CreateAnimationGroup() DAnim('DDown2', DAboveGroup, 1, 1, 0, 0, 'Alpha') DDown2:SetChange(-0.4) DAboveGroup:Play()");
    ui.Frame(0.5f);
    CHECK(shows(76, 153, 255, 255));
    Run("DAboveGroup:Stop()");
    CHECK(shows(127, 153, 255, 255));
    Run("DInner:SetAlpha(0.8)");
    // Hidden with the frame above, with another parent, and stock again.
    Run("DFading:Hide()");
    ui.Frame();
    CHECK(ui.Marked(11).empty() && ui.Marked(12).empty());
    Run("DFading:Show() DOther = DFrame('DOther', DRoot, 0, 0, 500, 500) DOther:SetAlpha(0.3) DInner:SetParent(DOther) DKept:SetParent(DOther)");
    CHECK(shows(127, 153, 204, 204));
    Run("DInner:SetParent(DFading) DKept:SetParent(DFading)");
    CHECK(Look("DInner", 0) == 1 && Look("DKept", 0) == 1 && Look("DKeptS", 0) == 1 && shows(127, 76, 102, 102) && std::abs(text->DrawnColors()[0].a - 76) <= 1);
}

/// Two windows of one level, each with a button above it and a mark above that.
constexpr const char* WINDOWS = R"(function DWindow(name, mark, x)
        local window = DFrame(name, DRoot, x, 100, 200, 100) window:SetFrameLevel(5) window:EnableMouse(true)
        DTexture(name .. 'T', window, mark, 'OVERLAY')
        local button = DFrame(name .. 'B', window, x + 20, 120, 160, 60) button:SetFrameLevel(6) button:EnableMouse(true)
        DTexture(name .. 'BT', button, mark + 1, 'BACKGROUND') DTexture(name .. 'BU', button, mark + 2, 'ARTWORK')
        local mark_ = DFrame(name .. 'M', button, x + 40, 130, 100, 20) mark_:SetFrameLevel(8)
        DTexture(name .. 'MT', mark_, mark + 3)
    end
    DWindow('DLeft', 10, 100) DWindow('DRight', 20, 200) DLeft:SetToplevel(true))";

void FlatCases() {
    Case("drawing: frames that are drawn as one piece");
    Interface ui;
    Run(WINDOWS);
    using Marks = std::vector<int>;
    const Marks stock = { 20, 10, 21, 11, 22, 12, 23, 13 };
    const std::vector<Kept> before = ui.Frame();
    const auto order = [&](const Marks& wanted) {
        ui.Frame();
        const Marks found = ui.Order();

        if (found != wanted) {
            for (const int mark : found) {
                printf("    %d", mark);
            }

            printf("\n");
        }

        return found == wanted;
    };
    CHECK(order(stock));
    const std::string mouse = ui.Under(210, 130) + ui.Under(290, 130) + ui.Under(105, 105);
    CHECK(Look("DLeft", EXT_LOOK_FLAT) == 1 && order({ 20, 10, 11, 12, 13, 21, 22, 23 }));
    const size_t oneFlat = ui.Device().m_draws.size();
    CHECK(Look("DRight", EXT_LOOK_FLAT) == 1 && order({ 10, 11, 12, 13, 20, 21, 22, 23 }));
    printf("    draws: %zu stock, %zu with one flat window, %zu with two\n", before.size(), oneFlat, ui.Device().m_draws.size());
    CHECK(oneFlat == before.size() + 4 && ui.Device().m_draws.size() == before.size() + 4);
    CHECK(ui.Under(210, 130) + ui.Under(290, 130) + ui.Under(105, 105) == mouse);
    // A frame that is no piece of them, at a level in the middle.
    Run("DFrame('DBetween', DRoot, 150, 90, 100, 100) DBetween:SetFrameLevel(6) DTexture('DBetweenT', DBetween, 30)");
    CHECK(order({ 10, 11, 12, 13, 20, 21, 22, 23, 30 }));
    Run("DBetween:SetFrameLevel(5)");
    CHECK(order({ 30, 10, 11, 12, 13, 20, 21, 22, 23 }));
    // Raised, then lowered: the levels say where a piece goes.
    Run("DLeft:Raise()");
    CHECK(order({ 30, 20, 21, 22, 23, 10, 11, 12, 13 }));

    // To the levels of the start.
    for (const auto& [name, level] : std::initializer_list<std::pair<const char*, int>>{ { "DRight", 5 }, { "DRightB", 6 }, { "DRightM", 8 }, { "DBetween", 5 }, { "DLeft", 4 }, { "DLeftB", 5 }, { "DLeftM", 7 } }) {
        CHECK(Level(name, level) == 1);
    }

    CHECK(order({ 10, 11, 12, 13, 30, 20, 21, 22, 23 }) && Level("DLeft", 5) == 1 && order({ 30, 20, 21, 22, 23, 10, 11, 12, 13 }));
    Run("DBetween:Hide()");
    // In a piece the levels hold as before, also that of a frame that stays at its own, and that of one under the window.
    CHECK(Level("DLeftM", 3, EXT_LEVEL_FIXED) == 1 && order({ 20, 21, 22, 23, 13, 10, 11, 12 }));
    CHECK(Level("DLeftM", 900, EXT_LEVEL_FIXED) == 1 && order({ 20, 21, 22, 23, 10, 11, 12, 13 }));
    Run("DLeft:SetFrameLevel(6)");
    CHECK(LevelOf("DLeftM") == 900 && order({ 20, 21, 22, 23, 10, 11, 12, 13 }) && Level("DLeft", 5) == 1);
    // A piece in a piece: one thing at its level there.
    Run("DFrame('DBeside', DLeft, 100, 100, 200, 100) DBeside:SetFrameLevel(DLeftB:GetFrameLevel()) DTexture('DBesideT', DBeside, 31, 'OVERLAY')");
    CHECK(order({ 20, 21, 22, 23, 10, 11, 12, 31, 13 }));
    CHECK(Look("DLeftB", EXT_LOOK_FLAT) == 1 && order({ 20, 21, 22, 23, 10, 31, 11, 12, 13 }) && Look("DLeft", 0) == 1 && CSimpleFrame::s_flatFrames == 2);
    // Alone the inner one is drawn at its own level, above the window.
    CHECK(order({ 10, 20, 21, 22, 23, 31, 11, 12, 13 }) && Look("DLeft", EXT_LOOK_FLAT) == 1 && Look("DLeftB", 0) == 1 && order({ 20, 21, 22, 23, 10, 11, 12, 31, 13 }));
    // Another strata is no piece, and one again when it is back.
    Run("DLeftB:SetFrameStrata('HIGH')");
    CHECK(order({ 20, 21, 22, 23, 10, 31, 11, 12, 13 }));
    Run("DLeftB:SetFrameStrata('MEDIUM')");
    CHECK(Interface::Object("DLeftB")->m_strata == Interface::Object("DLeft")->m_strata && order({ 20, 21, 22, 23, 10, 11, 12, 31, 13 }));
    // Order in a layer, a text or a texture that comes later, and clips.
    CHECK(SubLevel("DLeftBU", 3) == 1);
    Run("DTexture('DNew', DLeftB, 32)");
    CHECK(order({ 20, 21, 22, 23, 10, 11, 32, 12, 31, 13 }) && Clip("DLeft", EXT_CLIP_CHILDREN | EXT_CLIP_OWN) == 1);
    Run("DLeftM:ClearAllPoints() DLeftM:SetPoint('BOTTOMLEFT', DRoot, 'BOTTOMLEFT', 250, 130)");
    ui.Frame();
    CHECK(Fills(ui.Marked(13), 250, 130, 50, 20) && Clip("DLeft", 0) == 1);
    ui.Frame();
    CHECK(Fills(ui.Marked(13), 250, 130, 100, 20));
    // A piece hides, shows, goes to another window, and is over.
    Run("DBeside:Hide() DNew:Hide()");
    CHECK(order({ 20, 21, 22, 23, 10, 11, 12, 13 }));
    Run("DLeftB:Hide()");
    CHECK(order({ 20, 21, 22, 23, 10 }));
    Run("DLeftB:Show() DLeftB:SetParent(DRight)");
    // The texture with a sub-level of its own is above the others of its layer.
    CHECK(order({ 20, 11, 21, 22, 12, 23, 13, 10 }));
    delete Interface::Object("DLeftM");
    ui.Frame();
    CHECK(ui.Marked(13).empty() && !ui.Marked(12).empty());
    delete Interface::Object("DRight");
    CHECK(order({ 10 }) && CSimpleFrame::s_flatFrames == 1);
    delete Interface::Object("DLeft");
    CHECK(order({}) && !CSimpleFrame::s_flatFrames);
}

/// Whatever is done to the frames, what is drawn is what a new start would draw.
void FlatChangeCases() {
    Case("drawing: flat frames while frames come, go, move and change their parents");
    Interface ui;
    std::mt19937 random(7);
    const auto some = [&](int count) { return static_cast<int>(random() % count); };
    constexpr int FRAMES = 11;
    // A ScrollFrame, and what it shows: these two stay together.
    constexpr int SCROLLS = 4;
    constexpr int SCROLLED = 5;
    std::array<int, FRAMES> parents;
    const auto name = [](int number) { return number < 0 ? std::string("DRoot") : "D" + std::to_string(number); };
    const auto make = [&](int number, int parent) {
        const std::string place = std::to_string(20 * number);
        Run((number == SCROLLS ? "DScrollFrame('" : "DFrame('") + name(number) + "', " + name(parent) + ", " + place + ", " + place + ", 100, 100) DTexture('" + name(number) + "T', " + name(number) + ", " + std::to_string(10 + number) + ") DTexture('" + name(number) + "U', " + name(number) + ", " + std::to_string(30 + number) + ", 'OVERLAY')");
        parents[number] = parent;

        if (number == SCROLLED) {
            Run(name(SCROLLS) + ":SetScrollChild(" + name(SCROLLED) + ")");
        }
    };
    const auto isBelow = [&](int number, int other) {
        while (number >= 0 && number != other) {
            number = parents[number];
        }

        return number == other;
    };

    Run("function DScrollFrame(...) local make = CreateFrame CreateFrame = function(_, ...) return make('ScrollFrame', ...) end DFrame(...) CreateFrame = make end");

    for (int number = 0; number < FRAMES; number++) {
        make(number, number == SCROLLED ? SCROLLS : some(number + 1) - 1);
    }

    int scrolled = 0;
    int same = 0;
    int flat = 0;
    constexpr int CHANGES = 3000;

    for (int i = 0; i < CHANGES; i++) {
        const int number = some(FRAMES);
        const std::string frame = name(number);

        switch (some(9)) {
            case 0:
            case 1:
                Look(frame.c_str(), some(4));
                break;
            case 2:
                Run(frame + (some(3) ? ":Show()" : ":Hide()"));
                break;
            case 3:
                Level(frame.c_str(), some(12), some(3) ? 0 : EXT_LEVEL_FIXED);
                break;
            case 4: {
                const int parent = some(FRAMES + 1) - 1;

                if (number != SCROLLED && !isBelow(parent, number)) {
                    Run(frame + ":SetParent(" + name(parent) + ")");
                    parents[number] = parent;
                }
                break;
            }
            case 5:
                Run(frame + (some(2) ? ":SetFrameStrata('HIGH')" : ":SetFrameStrata('MEDIUM')"));
                break;
            case 6:
                Run(frame + (some(2) ? ":Raise()" : "T:SetVertexColor(1, " + std::to_string(10 + number) + " / 255, 1, 0.5)"));
                break;
            case 7:
                // One without frames below it is over, and made again.
                if (std::ranges::find(parents, number) == parents.end()) {
                    delete Interface::Object(frame.c_str());
                    make(number, parents[number]);
                }
                break;
            default:
                SubLevel((frame + "T").c_str(), some(5));
                break;
        }

        const std::vector<Kept> now = ui.Frame();
        flat += CSimpleFrame::s_flatFrames > 0;

        for (int other = 0; other < FRAMES; other++) {
            CSimpleFrame* object = Interface::Object(name(other).c_str());
            ui.m_top->NotifyFrameOrderChanged(object);
            scrolled += object->IsVisible() && (object->m_frameFlags & CSimpleFrame::FrameFlags::FRAME_BEING_SCROLLED);

            for (uint32_t layer = 0; layer < NUM_SIMPLEFRAME_DRAWLAYERS; layer++) {
                object->NotifyDrawLayerChanged(layer);
            }
        }

        same += IsSamePicture(now, ui.Frame());
        // A flat frame is one run: its marks are not interrupted by those of others.
        const std::vector<int> marks = ui.Order();

        for (int root = 0; root < FRAMES; root++) {
            const CSimpleFrame* object = Interface::Object(name(root).c_str());

            // The flag does nothing in a ScrollFrame.
            if (!(object->m_drawingFlags & CSimpleFrame::FLAT) || (object->m_frameFlags & CSimpleFrame::FrameFlags::FRAME_BEING_SCROLLED)) {
                continue;
            }

            const auto isPiece = [&](int mark) {
                for (int at = (mark - 10) % 20; at >= 0; at = parents[at]) {
                    if (at == root) {
                        return true;
                    }

                    const CSimpleFrame* piece = Interface::Object(name(at).c_str());

                    // The ScrollFrame draws what it shows, whatever its strata.
                    if (parents[at] < 0 || (!(piece->m_frameFlags & CSimpleFrame::FrameFlags::FRAME_BEING_SCROLLED) && piece->m_strata != Interface::Object(name(parents[at]).c_str())->m_strata)) {
                        return false;
                    }
                }

                return false;
            };
            const auto first = std::ranges::find_if(marks, isPiece);
            const auto end = std::find_if_not(first, marks.end(), isPiece);
            CHECK(std::none_of(end, marks.end(), isPiece));
        }
    }

    printf("    %d changes, %d with flat frames, %d times a frame shown in the ScrollFrame, %d the same\n", CHANGES, flat, scrolled, same);
    CHECK(same == CHANGES && flat > CHANGES / 2 && scrolled > CHANGES / 2);

    for (int number = 0; number < FRAMES; number++) {
        Look(name(number).c_str(), 0);
    }

    CHECK(!CSimpleFrame::s_flatFrames);
}

/// The sides of what has a mark, in pixels of the window from its left and its top.
struct Sides {
    double left;
    double right;
    double top;
    double bottom;

    static bool IsWhole(double value) { return std::abs(value - std::round(value)) < 0.02; }
    bool AreWhole() const { return IsWhole(left) && IsWhole(right) && IsWhole(top) && IsWhole(bottom); }
};

Sides SidesOf(Interface& ui, int mark) {
    const CRect rect = Bounds(ui.Marked(mark));
    const CRect& all = ui.m_top->m_rect;
    const double across = 1024.0 / (all.maxX - all.minX);
    const double down = 768.0 / (all.maxY - all.minY);
    // The pixels have their middle on whole numbers, and the projection moves all by a quarter of the size of the layout.
    const double right = 0.5 - 0.25 * (all.maxX - all.minX);
    const double below = 0.5 - 0.25 * (all.maxY - all.minY);
    return { (rect.minX - all.minX) * across + right, (rect.maxX - all.minX) * across + right, (all.maxY - rect.maxY) * down + below, (all.maxY - rect.minY) * down + below };
}

void WholePixelCases() {
    Case("drawing: edges on whole pixels");
    Interface ui;
    // As the device of the client, which has its half pixel in the projection.
    g_theGxDevicePtr->Caps().m_texelCenterOnEdge = 1;
    Run(PIECES);
    Run(ANIMATIONS);
    Run(R"(DFrame('DLines', DRoot, 0, 0, 500, 500)
        for i = 0, 19 do DPiece('DLine' .. i, 100 + i, 10 + i * 7.37, 10, 1, 30.4, DLines) end
        for i = 0, 9 do DPiece('DCell' .. i, 130 + i, 10 + i * 17.3, 60, 17.3, 9.7, DLines) end
        DPiece('DBig', 140, 20.3, 90.6, 60.2, 40.9, DLines))");
    const auto name = [](const char* first, int number) { return first + std::to_string(number); };

    for (const char* scale : { "1", "0.71", "0.9", "1.37", "2.13" }) {
        Run("DRoot:SetScale(" + std::string(scale) + ")");
        const std::vector<Kept> stock = ui.Frame();
        int broken = 0;

        for (int i = 0; i < 20; i++) {
            broken += !SidesOf(ui, 100 + i).AreWhole();
            CHECK(Look(name("DLine", i).c_str(), EXT_LOOK_WHOLE_PIXELS) == 1 && (i > 9 || Look(name("DCell", i).c_str(), EXT_LOOK_WHOLE_PIXELS) == 1));
        }

        CHECK(broken > 10 && Look("DBig", EXT_LOOK_WHOLE_PIXELS) == 1);
        const Sides plain = SidesOf(ui, 140);
        ui.Frame();
        const double width = std::max(std::round(std::stod(scale)), 1.0);

        for (int i = 0; i < 20; i++) {
            const Sides line = SidesOf(ui, 100 + i);
            CHECK(line.AreWhole() && std::abs(line.right - line.left - width) < 0.05);
        }

        for (int i = 0; i < 9; i++) {
            const Sides cell = SidesOf(ui, 130 + i);
            CHECK(cell.AreWhole() && std::abs(cell.right - SidesOf(ui, 131 + i).left) < 0.02);
        }

        const Sides big = SidesOf(ui, 140);
        CHECK(big.AreWhole() && std::abs(big.left - plain.left) < 0.52 && std::abs(big.right - plain.right) < 0.52 && std::abs(big.top - plain.top) < 0.52 && std::abs(big.bottom - plain.bottom) < 0.52);

        // An animation moves one, then the frame of all: at each step on whole pixels, and a line keeps its width.
        for (const char* moved : { "DLine3", "DLines" }) {
            CHECK(Animate("DA", Change(EXT_ANIMATE_MOVE, moved, { 0.0f, 0.0f }, { 3.3f, 1.7f })) == 1);
            Run("DGroup:Play()");

            for (int step = 0; step < 9; step++) {
                ui.Frame(0.1f);
                const Sides line = SidesOf(ui, 103);
                CHECK(line.AreWhole() && std::abs(line.right - line.left - width) < 0.05);
            }

            Run("DGroup:Stop()");
        }

        // The coordinates of a turned shape are its own: one by an eighth stays, one by a quarter goes to the lines.
        CHECK(Turn("DBig", 0.125f, 0.5f, 0.5f) == 1 && Look("DBig", 0) == 1);
        ui.Frame();
        const Sides turned = SidesOf(ui, 140);
        CHECK(Look("DBig", EXT_LOOK_WHOLE_PIXELS) == 1);
        ui.Frame();
        const Sides stays = SidesOf(ui, 140);
        CHECK(std::abs(turned.left - stays.left) < 0.001 && std::abs(turned.bottom - stays.bottom) < 0.001);
        CHECK(Turn("DBig", 0.25f, 0.5f, 0.5f) == 1);
        ui.Frame();
        CHECK(SidesOf(ui, 140).AreWhole() && Turn("DBig", 0.0f, 0.0f, 0.0f) == 1);
        // With borders, repeats and a cut the outer edges are on the lines as well.
        CHECK(Picture("DBig", WHOLE) == 1);
        ui.Frame();
        CHECK(SidesOf(ui, 140).AreWhole() && Clip("DLines", EXT_CLIP_CHILDREN | EXT_CLIP_OWN) == 1);
        ui.Frame();
        CHECK(SidesOf(ui, 140).AreWhole() && Clip("DLines", 0) == 1 && s_drawing.set_picture(WidgetOfGlobal("DBig"), nullptr) == 1);

        for (int i = 0; i < 20; i++) {
            CHECK(Look(name("DLine", i).c_str(), 0) == 1 && (i > 9 || Look(name("DCell", i).c_str(), 0) == 1));
        }

        CHECK(Look("DBig", 0) == 1 && IsSamePicture(stock, ui.Frame()));
    }
}

void RegionScaleCases() {
    Case("drawing: the scale of a texture and of a text");
    Interface ui;
    Run(R"(DFrame('DBase', DRoot, 100, 100, 200, 200)
        DArt = DTexture('DArt', DBase, 10) DArt:ClearAllPoints() DArt:SetPoint('BOTTOMLEFT', DBase, 'BOTTOMLEFT', 10, 20) DArt:SetWidth(40) DArt:SetHeight(30)
        DNext = DTexture('DNext', DBase, 11) DNext:ClearAllPoints() DNext:SetPoint('BOTTOMLEFT', DArt, 'BOTTOMRIGHT', 4, 0) DNext:SetWidth(10) DNext:SetHeight(10)
        DAll = DTexture('DAll', DBase, 12, 'BACKGROUND')
        function DRead() return ('%.1f %.1f %.1f %.1f'):format(DArt:GetWidth(), DArt:GetHeight(), DArt:GetLeft(), DArt:GetBottom()) end)");
    const std::vector<Kept> stock = ui.Frame();
    CHECK(Fills(ui.Marked(10), 110, 120, 40, 30) && Scale("DArt", 2.0f) == 1 && Scale("DAll", 3.0f) == 1);
    ui.Frame();
    CHECK(Fills(ui.Marked(10), 120, 140, 80, 60) && Fills(ui.Marked(11), 204, 140, 10, 10) && Fills(ui.Marked(12), 100, 100, 200, 200));
    Run("T_READ = DRead()");
    CHECK(String("T_READ") == "40.0 30.0 60.0 70.0");
    Run("DArt:SetWidth(20) DArt:SetPoint('BOTTOMLEFT', DBase, 'BOTTOMLEFT', 5, 5)");
    ui.Frame();
    CHECK(Fills(ui.Marked(10), 110, 110, 40, 60));
    // With the scale of its frame, of one above, and in another frame.
    Run("DBase:SetScale(0.5) DBase:ClearAllPoints() DBase:SetPoint('BOTTOMLEFT', DRoot, 'BOTTOMLEFT', 200, 200)");
    ui.Frame();
    CHECK(Fills(ui.Marked(10), 105, 105, 20, 30));
    Run("DFrame('DElse', DRoot, 0, 0, 100, 100) DArt:SetParent(DElse) DArt:ClearAllPoints() DArt:SetPoint('BOTTOMLEFT', DElse, 'BOTTOMLEFT', 5, 5)");
    ui.Frame();
    CHECK(Fills(ui.Marked(10), 10, 10, 40, 60) && Scale("DArt", 0.5f) == 1);
    ui.Frame();
    CHECK(Fills(ui.Marked(10), 2.5f, 2.5f, 10, 15));
    Run("DArt:SetParent(DBase) DArt:ClearAllPoints() DArt:SetPoint('BOTTOMLEFT', DBase, 'BOTTOMLEFT', 10, 20) DArt:SetWidth(40) DBase:SetScale(1) DBase:ClearAllPoints() DBase:SetPoint('BOTTOMLEFT', DRoot, 'BOTTOMLEFT', 100, 100)");
    CHECK(Scale("DArt", 1.0f) == 1 && Scale("DAll", 1.0f) == 1);
    ui.Frame();
    CHECK(Fills(ui.Marked(10), 110, 120, 40, 30) && Fills(ui.Marked(11), 154, 120, 10, 10));
}

/// A file of 8 by 8 white pixels.
void WriteDot(const char* path) {
    std::vector<uint8_t> bytes(18 + 8 * 8 * 4, 0xFF);
    constexpr std::array<uint8_t, 18> HEAD = { 0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 8, 0, 8, 0, 32, 8 };
    std::ranges::copy(HEAD, bytes.begin());
    FILE* file = fopen(path, "wb");
    CHECK(file && fwrite(bytes.data(), 1, bytes.size(), file) == bytes.size() && !fclose(file));
}

/// A font of the computer in the folder of the test, for texts with letters. Without it the case is left out.
bool TakeFont() {
    std::array<wchar_t, MAX_PATH> windows = {};
    const UINT length = GetWindowsDirectoryW(windows.data(), MAX_PATH);
    CreateDirectoryW(L"Fonts", nullptr);
    return length && length < MAX_PATH && CopyFileW((std::wstring(windows.data()) + L"\\Fonts\\arial.ttf").c_str(), L"Fonts\\ClientTest.ttf", FALSE);
}

struct Letter {
    int alpha;
    CRect rect;
};

/// Those with a mark, in the order of the text.
std::vector<Letter> LettersOf(Interface& ui, int mark) {
    const std::vector<CGxVertexPCT0> corners = ui.Marked(mark);
    std::vector<Letter> letters;

    for (size_t i = 0; i + 3 < corners.size(); i += 4) {
        letters.push_back({ corners[i].c.a, Bounds({ corners.begin() + i, corners.begin() + i + 4 }) });
    }

    return letters;
}

void TextCases() {
    Case("drawing: the lines, the size and the fade of a text");
    Interface ui;

    if (!TakeFont()) {
        printf("    no font here: left out\n");
        return;
    }

    WriteDot("Fonts\\Dot.tga");
    GxuFontInitialize();
    Run(PIECES);
    Run(ANIMATIONS);
    Run(R"(DFrame('DPage', DRoot, 0, 0, 500, 500)
        DWords = DPage:CreateFontString('DWords', 'ARTWORK') T_FONT = DWords:SetFont('Fonts\\ClientTest.ttf', 14) and 1 or 0
        DWords:SetPoint('TOPLEFT', DPage, 'TOPLEFT', 10, -10) DWords:SetTextColor(1, 50 / 255, 1)
        DWords:SetText('one') T_LINE = DWords:GetStringHeight() T_ONE = DWords:GetStringWidth()
        function DLines() return math.floor(DWords:GetStringHeight() / T_LINE + 0.5) end)");
    CHECK(Number("T_FONT") == 1 && Number("T_LINE") > 0 && Number("T_ONE") > 0);
    CSimpleFontString& words = *static_cast<CSimpleFontString*>(ExtensionTables::WidgetDrawn(WidgetOfGlobal("DWords")));
    const auto drawn = [&]() -> std::string {
        ui.Frame();
        return words.m_string ? TextBlockGetStringPtr(words.m_string)->m_text : "";
    };
    const auto lines = [&]() {
        Run("T_LINES = DLines()");
        return static_cast<int>(Number("T_LINES"));
    };
    CHECK(drawn() == "one" && LettersOf(ui, 50).size() == 3);

    // Lines: cut at the width, with the codes whole.
    const std::string longText = "alpha beta gamma delta epsilon zeta eta theta iota kappa lambda";
    Run("DWords:SetWidth(90) DWords:SetText('" + longText + "')");
    CHECK(drawn() == longText);
    const int all = lines();
    CHECK(all > 4);

    for (int most = 1; most <= all + 1; most++) {
        CHECK(Text("DWords", most) == 1);
        const std::string shown = drawn();
        CHECK(lines() == std::min(most, all) && (most >= all ? shown == longText : shown.ends_with("...") && longText.starts_with(shown.substr(0, shown.size() - 3)) && shown.size() > 4));
        Run("T_HEIGHT = DWords:GetHeight() T_TEXT = DWords:GetText()");
        CHECK(std::abs(Number("T_HEIGHT") - std::min(most, all) * Number("T_LINE")) < 0.1 && String("T_TEXT") == longText);
    }

    CHECK(Text("DWords", 2) == 1);
    const std::string two = drawn();
    Run("DWords:SetWidth(180)");
    CHECK(drawn().size() > two.size() + 10 && lines() == 2);
    Run("DWords:SetWidth(90)");
    CHECK(drawn() == two);
    Run("DWords:SetFont('Fonts\\\\ClientTest.ttf', 10)");
    CHECK(drawn().size() > two.size() && words.m_textLook);
    Run("DWords:SetFont('Fonts\\\\ClientTest.ttf', 14) DWords:SetText('short')");
    CHECK(drawn() == "short" && lines() == 1);
    Run("DWords:SetText('')");
    CHECK(drawn().empty());
    // No width: the lines the text was given.
    Run("DWords:SetWidth(0) DWords:SetText('first\\nsecond\\nthird')");
    CHECK(drawn().starts_with("first\nsecond") && drawn().ends_with("...") && lines() == 2);
    // A height of its own says less.
    Run("DWords:SetWidth(90) DWords:SetHeight(T_LINE * 1.2) DWords:SetText('" + longText + "')");
    CHECK(Text("DWords", 3) == 1 && drawn().size() < two.size());
    Run("DWords:SetHeight(0)");
    // No code is cut in two.
    Run("DWords:SetText('|cff32ff32' .. '" + longText + "' .. '|r')");
    CHECK(drawn().starts_with("|cff32ff32alpha") && drawn().ends_with("...") && lines() == 3);
    Run("DWords:SetText('|Hitem:1|h[" + longText + "]|h')");
    CHECK(drawn().starts_with("|Hitem:1|h[alpha") && drawn().ends_with("...|h") && lines() == 3);
    Run("DWords:SetText('one |TInterface\\\\None:12|t two |TInterface\\\\None:12|t three four five six seven eight nine ten eleven twelve')");

    for (int most = 1; most <= 4; most++) {
        CHECK(Text("DWords", most) == 1);
        const std::string shown = drawn();
        size_t starts = 0;
        size_t ends = 0;

        for (size_t i = 0; i + 1 < shown.size(); i++) {
            starts += shown[i] == '|' && shown[i + 1] == 'T';
            ends += shown[i] == '|' && shown[i + 1] == 't';
        }

        CHECK(starts == ends && lines() <= most);
    }

    // Letters beyond one byte stay whole, and so do the points alone in no room.
    Run("DWords:SetText(('\\195\\169'):rep(60))");
    CHECK(Text("DWords", 1) == 1);
    const std::string accents = drawn();
    CHECK(accents.ends_with("...") && accents.size() % 2 == 1 && accents.size() > 5);
    Run("DWords:SetWidth(2)");
    CHECK(drawn().ends_with("..."));
    CHECK(s_drawing.set_text(WidgetOfGlobal("DWords"), nullptr) == 1);
    Run("DWords:SetWidth(90) DWords:SetText('" + longText + "')");
    CHECK(drawn() == longText && lines() == all);

    // Size: the letters are made anew for it, and the scripts read it.
    Run("DWords:SetWidth(0) DWords:SetText('one')");
    ui.Frame();
    const auto pixelsNow = [&]() { return std::lround(GxuFontGetOneToOneHeight(TextBlockGetFontPtr(words.m_fontHandle)) * 768.0f); };
    const long pixels = pixelsNow();
    const std::vector<Letter> plain = LettersOf(ui, 50);
    CHECK(Text("DWords", 0, 2.0f) == 1);
    ui.Frame();
    const std::vector<Letter> large = LettersOf(ui, 50);
    Run("T_WIDE = DWords:GetStringWidth() T_HIGH = DWords:GetStringHeight() T_BOX = DWords:GetWidth() local _, size = DWords:GetFont() T_SIZE = size");
    printf("    %ld pixels, %ld at twice the size, %.1f by %.1f, then %.1f by %.1f\n", pixels, pixelsNow(), Number("T_ONE"), Number("T_LINE"), Number("T_WIDE"), Number("T_HIGH"));
    CHECK(std::abs(pixelsNow() - 2 * pixels) <= 1 && plain.size() == 3 && large.size() == 3);
    CHECK(std::abs(Number("T_WIDE") / Number("T_ONE") - 2.0) < 0.1 && std::abs(Number("T_HIGH") / Number("T_LINE") - 2.0) < 0.02 && std::abs(Number("T_BOX") - Number("T_WIDE")) < 0.01 && std::abs(Number("T_SIZE") - 14.0) < 0.01);
    CHECK(large.size() == 3 && plain.size() == 3 && std::abs((large[2].rect.maxX - large[0].rect.minX) / (plain[2].rect.maxX - plain[0].rect.minX) - 2.0f) < 0.15f);
    // With lines, a font set later, and the scale of the region on top.
    Run("DWords:SetWidth(90) DWords:SetText('" + longText + "')");
    CHECK(Text("DWords", 2, 2.0f) == 1);
    CHECK(drawn().ends_with("...") && drawn().size() < two.size() && lines() == 4);
    Run("DWords:SetWidth(0) DWords:SetText('one') DWords:SetFont('Fonts\\\\ClientTest.ttf', 7) T_WIDE = DWords:GetStringWidth()");
    CHECK(std::abs(Number("T_WIDE") / Number("T_ONE") - 1.0) < 0.1);
    Run("DWords:SetFont('Fonts\\\\ClientTest.ttf', 14)");
    CHECK(Text("DWords", 0, 1.0f) == 1 && Scale("DWords", 1.5f) == 1);
    ui.Frame();
    const std::vector<Letter> scaled = LettersOf(ui, 50);
    Run("T_SCALED = DWords:GetStringWidth()");
    CHECK(scaled.size() == 3 && std::abs((scaled[2].rect.maxX - scaled[0].rect.minX) / (plain[2].rect.maxX - plain[0].rect.minX) - 1.5f) < 0.15f && std::abs(Number("T_SCALED") / Number("T_ONE") - 1.0) < 0.1);
    CHECK(Scale("DWords", 1.0f) == 1 && s_drawing.set_text(WidgetOfGlobal("DWords"), nullptr) == 1);
    ui.Frame();
    const std::vector<Letter> back = LettersOf(ui, 50);
    CHECK(std::ranges::equal(back, plain, [](const Letter& one, const Letter& other) { return one.alpha == other.alpha && !std::memcmp(&one.rect, &other.rect, sizeof(CRect)); }));

    // The icons of a text grow with it.
    Run("DWords:SetText('a|TFonts\\\\Dot.tga:12|tb')");
    ui.Frame();
    const auto icon = [&]() { return words.m_textures.Head() ? words.m_textures.Head()->m_texture : nullptr; };
    CHECK(icon());

    if (icon()) {
        const float width = icon()->CLayoutFrame::GetWidth();
        CHECK(Text("DWords", 0, 2.0f) == 1);
        ui.Frame();
        CHECK(icon() && width > 0.0f && std::abs(icon()->CLayoutFrame::GetWidth() / width - 2.0f) < 0.1f);
    }

    // Fade: whole before it, less at each letter, nothing after it.
    Run("DWords:SetText('abcdefghijkl')");
    const auto fades = [&](int start, int length, int most = 255) {
        const std::vector<Letter> letters = LettersOf(ui, 50);
        bool good = letters.size() == 12;

        for (int i = 0; good && i < 12; i++) {
            // The gradient goes by whole parts of 255.
            const int wanted = i < start ? most : std::max(most - most * (i - start) / length, 0);
            good = std::abs(letters[i].alpha - wanted) <= std::max(most / length, 6) && (i < start || i == 0 || letters[i].alpha <= letters[i - 1].alpha);
        }

        if (!good) {
            for (const Letter& letter : letters) {
                printf("    %d", letter.alpha);
            }

            printf("\n");
        }

        return good;
    };
    CHECK(Text("DWords", 0, 1.0f) == 1);
    ui.Frame();
    CHECK(fades(12, 1) && Text("DWords", 0, 1.0f, 4, 5) == 1);
    ui.Frame();
    CHECK(fades(4, 5) && LettersOf(ui, 50).back().alpha == 0);
    // Whatever makes the letters anew leaves it.
    Run("DWords:SetTextColor(1, 50 / 255, 0.5)");
    ui.Frame();
    CHECK(fades(4, 5));
    Run("DPage:SetAlpha(0.5)");
    ui.Frame();
    CHECK(fades(4, 5, 127));
    Run("DPage:SetAlpha(1) DWords:SetText('ABCDEFGHIJKL')");
    ui.Frame();
    CHECK(fades(4, 5));

    for (int i = 0; i < 40; i++) {
        ui.Frame();
    }

    CHECK(fades(4, 5));

    for (int start = 0; start <= 12; start++) {
        CHECK(Text("DWords", 0, 1.0f, start, 3) == 1);
        ui.Frame();
        CHECK(fades(start, 3));
    }

    // Long ones end where asked, as near as whole parts of 255 allow, and an icon goes with the letters beside it.
    struct Long {
        float alpha;
        int length;
        int seen;
    };

    for (const Long& fade : { Long{ 1.0f, 12, 13 }, Long{ 1.0f, 31, 32 }, Long{ 1.0f, 50, 43 }, Long{ 1.0f, 63, 64 }, Long{ 1.0f, 100, 128 }, Long{ 1.0f, 127, 128 }, Long{ 1.0f, 5000, 128 }, Long{ 0.5f, 31, 32 }, Long{ 0.5f, 60, 64 } }) {
        const int before = std::min(fade.length, 100) / 2;
        Run("DPage:SetAlpha(1) DWords:SetText(('i'):rep(" + std::to_string(before) + ") .. '|TFonts\\\\Dot.tga:4|t' .. ('i'):rep(" + std::to_string(150 - before) + ")) DWords:SetTextColor(1, 50 / 255, 1, " + std::to_string(fade.alpha) + ")");
        CHECK(Text("DWords", 0, 1.0f, 0, fade.length) == 1);
        ui.Frame();
        const std::vector<Letter> letters = LettersOf(ui, 50);
        const auto seen = std::ranges::count_if(letters, [](const Letter& letter) { return letter.alpha > 0; });
        CSimpleTexture* beside = icon();
        const int own = beside ? beside->GetVertexAlpha() : -1;
        const int next = letters.size() == 150 ? letters[before].alpha : 0;
        printf("    a fade of %d at an alpha of %.1f: %d letters seen, the icon %d beside a letter of %d\n", fade.length, fade.alpha, static_cast<int>(seen), own, next);
        CHECK(letters.size() == 150 && std::abs(seen - fade.seen) <= 1 && std::abs(own - next) <= 2);
    }

    // As many lines as it has, with a spacing, at scales where its pixels are no whole number.
    for (const char* scale : { "0.64", "0.8", "0.87", "1.3" }) {
        for (int spacing = 0; spacing <= 9; spacing++) {
            Run("DRoot:SetScale(" + std::string(scale) + ") DWords:SetSpacing(" + std::to_string(spacing) + ") DWords:SetText('1\\n2\\n3\\n4\\n5\\n6')");
            CHECK(Text("DWords", 6) == 1);
            const std::string whole = drawn();
            CHECK(Text("DWords", 5) == 1);
            const std::string five = drawn();
            CHECK(whole == "1\n2\n3\n4\n5\n6" && five.starts_with("1\n2\n3\n4\n5") && five.find('6') == std::string::npos && Text("DWords", 1) == 1 && drawn().starts_with("1") && drawn().find('2') == std::string::npos);
        }
    }

    Run("DRoot:SetScale(1) DWords:SetSpacing(0) DWords:SetTextColor(1, 50 / 255, 1) DWords:SetText('ABCDEFGHIJKL')");

    // The links of a message and of a page are where their letters are, in the next frame, and again when that is over.
    Run(R"(function DLine(frame) for _, region in ipairs({ frame:GetRegions() }) do if region.GetText and region:GetText() and region:GetText():find('a link') then return region end end end
        DChat = CreateFrame('ScrollingMessageFrame', 'DChat', DPage) DHtml = CreateFrame('SimpleHTML', 'DHtml', DPage)
        for _, frame in ipairs({ DChat, DHtml }) do frame:SetPoint('BOTTOMLEFT', DRoot, 'BOTTOMLEFT', 50, 50) frame:SetWidth(300) frame:SetHeight(200) frame:SetFont('Fonts\\ClientTest.ttf', 14) end
        DChat:AddMessage('|Hitem:1|h[a link]|h') DHtml:SetText('<html><body><p><a href="item:1">a link</a></p></body></html>'))");
    ui.Frame();
    ui.Frame();
    Run("DChatS = DLine(DChat) DHtmlS = DLine(DHtml)");
    const auto widthOf = [](const char* name) {
        CSimpleFrame* frame = Interface::Object(name);
        const auto first = [](const auto& links) { return links.Head() ? links.Head()->CLayoutFrame::GetWidth() * links.Head()->m_layoutScale : 0.0f; };
        return frame->IsA(CSimpleHTML::GetObjectType()) ? first(static_cast<CSimpleHTML*>(frame)->m_hyperlinks) : first(static_cast<CSimpleMessageScrollFrame*>(frame)->m_hyperlinks);
    };

    for (const std::string name : { "DChat", "DHtml" }) {
        const float width = widthOf(name.c_str());
        const std::string text = name + "S";
        const auto isTimes = [&](float times) {
            ui.Frame();
            const float now = widthOf(name.c_str());

            if (std::abs(now / width - times) > 0.15f) {
                printf("    %s: %.4f, then %.4f\n", name.c_str(), width, now);
            }

            return std::abs(now / width - times) <= 0.15f;
        };
        CHECK(width > 0.0f && Text(text.c_str(), 0, 2.0f) == 1 && isTimes(2.0f) && s_drawing.set_text(WidgetOfGlobal(text.c_str()), nullptr) == 1 && isTimes(1.0f));
        CHECK(Scale(text.c_str(), 1.5f) == 1 && isTimes(1.5f) && Scale(text.c_str(), 1.0f) == 1 && isTimes(1.0f));
    }

    // In a frame that cuts, one that an animation places, and with a colour of an animation.
    CHECK(Text("DWords", 0, 1.0f, 4, 5) == 1 && Clip("DPage", EXT_CLIP_CHILDREN | EXT_CLIP_OWN) == 1);
    ui.Frame();
    CHECK(fades(4, 5) && Clip("DPage", 0) == 1 && Animate("DA", Change(EXT_ANIMATE_SCALE, "DPage", { 1.5f, 1.5f }, { 1.5f, 1.5f })) == 1);
    Run("DAnim('DB', DGroup, 1) DGroup:Play()");
    ui.Frame(0.5f);
    CHECK(fades(4, 5) && Animate("DB", Change(EXT_ANIMATE_ALPHA, "DWords", { 0.0f }, { 1.0f })) == 1);
    ui.Frame(0.0f);
    CHECK(fades(4, 5, 128));
    Run("DGroup:Stop()");
    ui.Frame();
    CHECK(fades(4, 5) && Text("DWords", 0, 1.0f) == 1);
    ui.Frame();
    CHECK(fades(12, 1));
    // The gradient of the scripts is there again after a fade.
    Run("DWords:SetAlphaGradient(2, 10)");
    ui.Frame();
    const std::vector<Letter> gradient = LettersOf(ui, 50);
    CHECK(Text("DWords", 0, 1.0f, 8, 2) == 1);
    ui.Frame();
    CHECK(fades(8, 2) && s_drawing.set_text(WidgetOfGlobal("DWords"), nullptr) == 1);
    ui.Frame();
    printf("    after the gradient of a script: %d %d, then %d %d\n", gradient[3].alpha, gradient[11].alpha, LettersOf(ui, 50)[3].alpha, LettersOf(ui, 50)[11].alpha);
    // Texts of flat and of placed frames, on whole pixels: only their look is asked here.
    CHECK(Look("DWords", EXT_LOOK_WHOLE_PIXELS) == 1 && Animate("DA", Change(EXT_ANIMATE_MOVE, "DPage", { 0.3f, 0.3f }, { 7.9f, 3.1f })) == 1);
    Run("DWords:SetText('IIII') DGroup:Play()");
    ui.Frame(0.0f);
    const float first = LettersOf(ui, 50)[0].rect.minX;

    for (int step = 0; step < 9; step++) {
        ui.Frame(0.1f);
        const float moved = LettersOf(ui, 50)[0].rect.minX - first;
        CHECK(std::abs(moved - std::round(moved)) < 0.02f);
    }

    Run("DGroup:Stop()");
    // The strings go before the letters do.
    delete Interface::Object("DPage");
    delete Interface::Object("DLate");
    ui.Frame();
    GxuFontShutdown();
}

} // namespace

void DrawingCases() {
    AnswerCases();
    ProtectionCases();
    LevelCases();
    ClipCases();
    MouseCases();
    OrderCases();
    PictureCases();
    TurnCases();
    CornerCases();
    MaskAnswerCases();
    MaskCases();
    EffectCases();
    MaskEndCases();
    AnimationAnswerCases();
    AnimationValueCases();
    AnimationTimeCases();
    AnimationAlphaCases();
    AnimationTogetherCases();
    AnimationTextCases();
    AnimationLifeCases();
    AnimationCostCases();
    AnimationEdgeCases();
    AnimationHoldCases();
    AnimationStartCases();
    PlayFromCases();
    FrameValueCases();
    FramePictureCases();
    FrameRestCases();
    FrameScrollCases();
    FrameViewportCases();
    FrameWrongWayCases();
    FrameIconCases();
    OwnDrawingCases();
    LookAnswerCases();
    OwnAlphaCases();
    FlatCases();
    FlatChangeCases();
    WholePixelCases();
    RegionScaleCases();
    TextCases();
}

void DrawingHostCases(const std::wstring& folder) {
    Case("drawing: a host gives it to the scripts, and all is as before once the host is gone");
    ClearLog();
    ExtensionTables::Publish();
    CHECK(Ecs::ExtensionHostLoadFile((folder + L"\\host_drawing.dll").c_str()));
    Run("seterrorhandler(function(message) ERR = message; ERRS = (ERRS or 0) + 1 end)");
    Interface ui;
    Run(R"(DFrame('DList', DRoot, 100, 100, 100, 100); DFrame('DRow', DList, 150, 120, 100, 20); DTexture('DRowT', DRow, 20); DTexture('DRowU', DRow, 21)
        T_ANSWERS = DrawingCan() .. ' ' .. DrawingClip(DList, 7) .. ' ' .. DrawingClip(DRowT, 7) .. ' ' .. DrawingClip(DList, 9) .. ' ' .. DrawingLevel(DRow, 700, 3) .. ' ' .. DrawingLevel(DRow, 10001, 0) .. ' ' .. DrawingSubLevel(DRowT, 3) .. ' ' .. DrawingSubLevel(DRow, 3))");
    ui.Frame();
    printf("    %s\n", String("T_ANSWERS").c_str());
    CHECK(String("T_ANSWERS") == "0 1 0 0 1 0 1 0" && Fills(ui.Marked(20), 150, 120, 50, 20) && ui.Order() == std::vector<int>({ 21, 20 }) && LevelOf("DRow") == 700);
    Run("DFrame('DOther', DRoot, 0, 0, 50, 50); DTexture('DOtherT', DOther, 22); T_SHAPES = DrawingPicture(DOtherT, 0, 0, 0, 1, 1, 2, 2, 2, 2, 5) .. DrawingPicture(DOther, 0, 0, 0, 1, 1, 2, 2, 2, 2, 5) .. DrawingTurn(DOtherT, 0.1, 0.5, 0.5) .. DrawingTurn(DRow, 0.1, 0.5, 0.5) DTexture('DBent', DOther, 23) T_CORNERS = DrawingCorners(DBent, 0, 0, 0, 0, 0, 30, 0, 0) .. DrawingCorners(DOther, 0, 0, 0, 0, 0, 0, 0, 0)");
    ui.Frame();
    CHECK(String("T_SHAPES") == "1010" && ui.Marked(22).size() == 144 && String("T_CORNERS") == "10" && Fills(ui.Marked(23), 0, 0, 50, 80));
    const CSimpleTexture* bent = TextureOf("DBent");
    // Masks and effects of a host: one mask that is over before the host, one texture that is, and the rest at its end.
    ui.Renderer().m_hasPrograms = true;
    Run(R"(for i = 1, 6 do DTexture('DMask' .. i, DOther, 30 + i) end
        T_MASKS = DrawingMasks(DMask1, 2, DMask4, 3, 3, DMask5, 0, 2) .. DrawingMasks(DMask2, 1, DMask4, 1, 1) .. DrawingMasks(DMask3, 1, DMask3, 1, 1) .. DrawingEffect(DMask3, 0.5, 0, 0, 1, 0, 0, 0, 0, 0) .. DrawingOwn(DOther, 0))");
    ui.Frame();
    CHECK(String("T_MASKS") == "11010" && ui.Marked(34).empty() && ui.Marked(35).empty() && !ui.Marked(31).empty() && !ui.Marked(33).empty() && !ui.Marked(36).empty());
    delete TextureOf("DMask5");
    delete TextureOf("DMask2");
    ui.Frame();
    // Animations of a host that play when it goes, one of a group on a frame and one of a group on a texture, and an alpha kept before.
    Run(R"(DTexture('DMoved', DOther, 40) DTexture('DFaded', DOther, 41) DGroupA = DOther:CreateAnimationGroup() DGroupB = DMoved:CreateAnimationGroup()
        for name, group in pairs({ DAnimA = DGroupA, DAnimB = DGroupB }) do _G[name] = group:CreateAnimation('Translation') _G[name]:SetOffset(0, 7) _G[name]:SetDuration(1) end
        T_ANIMATIONS = DrawingAnimation(DAnimA, 1, DFaded, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0.5, 0, 0, 0) .. DrawingGroupEnd(DGroupA, 1) .. DrawingAnimation(DAnimB, 3, DMoved, 0, 0, 0, 0, 0, 0, 10, 0, 0, 0, 20, 0, 0, 0) .. DrawingAnimation(DGroupA, 1, DFaded) .. DrawingGroupEnd(DAnimA, 1)
        DGroupA:Play() DGroupB:Play())");
    ui.Frame(0.5f);
    CHECK(String("T_ANIMATIONS") == "11100" && Fills(ui.Marked(40), 15, 0, 50, 50) && std::abs(AlphaAt(ui, 41, 25, 25) - 192) <= 1);
    Run("DGroupB:SetLooping('REPEAT')");
    ui.Frame(0.7f);
    CHECK(Fills(ui.Marked(40), 12, 0, 50, 50) && std::abs(AlphaAt(ui, 41, 25, 25) - 128) <= 1);
    Run("DGroupA:Play()");
    ui.Frame(0.1f);
    const uint64_t animation = WidgetOfGlobal("DAnimA");
    const uint64_t group = WidgetOfGlobal("DGroupA");
    const CSimpleTexture* moved = TextureOf("DMoved");
    const CSimpleTexture* faded = TextureOf("DFaded");
    CHECK(moved->m_shape && faded->m_animated && std::abs(AlphaAt(ui, 41, 25, 25) - 242) <= 1);
    const uint64_t list = WidgetOfGlobal("DList");
    const std::array<CSimpleTexture*, 3> shaped = { TextureOf("DMask1"), TextureOf("DMask3"), TextureOf("DMask4") };
    CHECK(std::ranges::all_of(shaped, [](const CSimpleTexture* texture) { return texture->m_shape != nullptr; }));
    // The last three: a flat frame with an alpha of its own, and a texture and a text.
    Run(R"(DFrame('DFlat', DRoot, 300, 300, 100, 100) DFlat:SetFrameLevel(3) DFrame('DFlatIn', DFlat, 300, 300, 100, 100) DFlatIn:SetFrameLevel(8) DTexture('DFlatT', DFlatIn, 50) DFlatT:ClearAllPoints() DFlatT:SetPoint('BOTTOMLEFT', DFlatIn, 'BOTTOMLEFT', 10, 10) DFlatT:SetWidth(20) DFlatT:SetHeight(20)
        DFrame('DOver', DRoot, 300, 300, 100, 100) DOver:SetFrameLevel(5) DTexture('DOverT', DOver, 51) DFlatS = DFlat:CreateFontString()
        T_LOOKS = DrawingLook(DFlat, 3) .. DrawingLook(DFlat, 4) .. DrawingLook(DFlatT, 5) .. DrawingLook(DFlatS, 1) .. DrawingScale(DFlatT, 2) .. DrawingScale(DFlat, 2) .. DrawingText(DFlatS, 2, 1.5, 3, 4) .. DrawingText(DFlatT, 2, 1.5, 3, 4))");
    ui.Frame(0.0f);
    const auto isAbove = [&](int mark, int other) {
        const std::vector<int> marks = ui.Order();
        return std::ranges::find(marks, mark) > std::ranges::find(marks, other);
    };
    const CSimpleFontString* flatText = static_cast<CSimpleFontString*>(ExtensionTables::WidgetDrawn(WidgetOfGlobal("DFlatS")));
    const CSimpleTexture* scaled = TextureOf("DFlatT");
    const CSimpleFrame* flat = Interface::Object("DFlat");
    CHECK(String("T_LOOKS") == "10111010" && isAbove(51, 50) && std::abs(Bounds(ui.Marked(50)).maxX - Bounds(ui.Marked(50)).minX - 40.0f / 1024.0f * ui.m_top->m_rect.maxX) < 0.0001f && flatText->m_textLook && flatText->m_look && CSimpleFrame::s_flatFrames == 1 && CSimpleFrame::s_ownAlphaFrames == 1);
    Ecs::ExtensionHostStop();
    CHECK(!flatText->m_textLook && !flatText->m_look && !scaled->m_look && scaled->m_ownScale == 1.0f && !CSimpleFrame::s_flatFrames && !CSimpleFrame::s_ownAlphaFrames && !flat->m_drawingFlags);
    CHECK(!moved->m_shape && !moved->m_animated && !faded->m_animated && !bent->m_shape);
    ui.Frame();
    CHECK(isAbove(50, 51));
    CHECK(std::ranges::none_of(shaped, [](const CSimpleTexture* texture) { return texture->m_shape != nullptr; }) && ui.Marked(34).size() == 4);
    CHECK(!GetModuleHandleW((folder + L"\\host_drawing.dll").c_str()));
    // Closed, the table answers nothing.
    CHECK(!s_drawing.can() && !s_drawing.set_clip(list, 1) && !s_drawing.set_level(list, 1, 0) && !CSimpleFrame::s_clippingFrames);
    CHECK(!s_drawing.set_picture(WidgetOfGlobal("DOtherT"), nullptr) && !s_drawing.set_turn(WidgetOfGlobal("DOtherT"), 0.0f, 0.0f, 0.0f) && !s_drawing.set_corners(WidgetOfGlobal("DOtherT"), nullptr));
    CHECK(!s_drawing.set_masks(list, nullptr, 0) && !s_drawing.set_effect(list, nullptr) && !s_drawing.set_own_drawing(list, 1));
    CHECK(!s_drawing.set_animation(animation, nullptr) && !s_drawing.set_group_end(group, 0));
    CHECK(!s_drawing.set_text(WidgetOfGlobal("DFlatS"), nullptr) && !s_drawing.set_look(list, 0) && !s_drawing.set_scale(WidgetOfGlobal("DFlatT"), 1.0f));
    ExtensionTables::Publish();
    ui.Frame(0.1f);
    CHECK(Fills(ui.Marked(50), 310, 310, 20, 20));
    // The groups play on, as the client has them, 0.21 and 0.41 of 7 units, and what was kept stays: 0.5.
    CHECK(Fills(ui.Marked(40), 0, 4.34f, 50, 50) && std::abs(AlphaAt(ui, 41, 25, 25) - 128) <= 1);
    ui.Frame(1.0f);
    CHECK(std::abs(AlphaAt(ui, 41, 25, 25) - 128) <= 1);
    Run("DGroupA:Stop() DGroupB:Stop()");
    ui.Frame();
    CHECK(Fills(ui.Marked(20), 150, 120, 100, 20) && !Interface::Object("DRow")->m_drawingFlags && LevelOf("DRow") == 700);
    CHECK(ui.Marked(22).size() == 4 && Fills(ui.Marked(22), 0, 0, 50, 50));
}
