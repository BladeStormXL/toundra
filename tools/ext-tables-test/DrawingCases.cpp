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
#include "engine/graphics/device/gpu-resources/CGxBuf.h"
#include "engine/graphics/device/gpu-resources/CGxPool.h"
#include "engine/graphics/device/gpu-resources/CGxVertexPCT.h"
#include "engine/ui/frames/CFrameStrataNode.h"
#include "engine/ui/frames/CSimpleFrame.h"
#include "engine/ui/frames/CSimpleRender.h"
#include "engine/ui/frames/CSimpleTop.h"
#include "engine/ui/frames/PackLevels.h"
#include "engine/ui/frames/ShapeCut.h"
#include "engine/ui/frames/SimpleFrameScript.h"
#include "engine/ui/script/FrameScript.h"
#include "engine/ui/xml/FrameXML.h"
#include "game/ecs/Ecs.h"
#include "tools/ext-tables-test/Checks.h"
#include "tools/ext-tables-test/Scripts.h"
#include "tools/ext-tables-test/SilentDevice.h"

static const ext_drawing_api& s_drawing = ExtensionTables::g_drawing;

namespace {

/// Keeps the corners of each draw, and the pixels it may write.
struct KeepingDevice : SilentDevice {
    struct Kept {
        std::vector<CGxVertexPCT0> corners;
        uint32_t indices;
        bool isCut;
        CRect scissor;
    };

    std::vector<char> m_locked[2];
    std::vector<Kept> m_draws;

    KeepingDevice() {
        // Without it no render state is kept.
        this->m_context = 1;
        this->DeviceCreatePools();
        this->DeviceCreateStreamBufs();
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
    const std::vector<KeepingDevice::Kept>& Frame() {
        m_top->OnLayerUpdate(0.01f);
        m_device->m_draws.clear();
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
    CHECK(s_drawing.struct_size == 40 && s_drawing.version == 1);
    CHECK(s_drawing.can() == 0);
    CreateDirectoryA("archive.MPQ\\Shaders", nullptr);

    for (const char* stage : { "Vertex", "Pixel" }) {
        const std::string folder = std::string("archive.MPQ\\Shaders\\") + stage;
        CreateDirectoryA(folder.c_str(), nullptr);
        CreateDirectoryA((folder + "\\dx_6_0").c_str(), nullptr);
        CHECK(s_drawing.can() == 0);
        WriteFile(folder + "\\dx_6_0\\ui.bls", "program");
    }

    CHECK(s_drawing.can() == EXT_DRAWING_CAN_PROGRAM);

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
    CHECK(s_drawing.set_clip(frame, 7) == 1);
    delete Interface::Object("DOne");
    CHECK(s_drawing.set_clip(frame, 1) == 0 && s_drawing.set_level(frame, 1, 0) == 0 && s_drawing.set_sub_level(texture, 1) == 0 && !CSimpleFrame::s_clippingFrames);

    Run("DFrame('DTwo', DRoot, 0, 0, 100, 100); DTexture('DTwoT', DTwo, 1)");
    const uint64_t alive = WidgetOfGlobal("DTwo");
    const uint64_t aliveTexture = WidgetOfGlobal("DTwoT");
    int answers = 0;
    std::thread([&]() {
        answers += s_drawing.can() != 0 || s_drawing.set_clip(alive, 1) || s_drawing.set_clip(alive, 0) || s_drawing.set_level(alive, 9, 0) || s_drawing.set_sub_level(aliveTexture, 9);
    }).join();
    CHECK(!answers && !CSimpleFrame::s_clippingFrames && LevelOf("DTwo") != 9);
}

int s_blocked;

void NoteBlocked(CScriptRegion*) {
    s_blocked++;
}

void ProtectionCases() {
    Case("drawing: a protected frame in combat, with a taint and without one");
    Interface ui;
    ui.m_top->m_actionBlockedCallback = NoteBlocked;
    Run("DFrame('DHolder', DRoot, 0, 0, 100, 100); DFrame('DSafe', DHolder, 0, 0, 50, 50); DTexture('DSafeT', DSafe, 1); DFrame('DPlain', DRoot, 0, 0, 100, 100)");
    Interface::Object("DSafe")->SetProtected();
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
        std::array<ShapeCut::Corner, 4> square;
        const C2Vector places[4] = { { -1.1f, 0.0f }, { 0.0f, -1.1f }, { 0.0f, 1.1f }, { 1.1f, 0.0f } };

        for (int i = 0; i < 4; i++) {
            square[i] = { C3Vector(places[i].x, places[i].y, 0.0f), CImVector(0, static_cast<uint8_t>(i & 1 ? 255 : 0), 0, 255), { C2Vector(places[i].x, places[i].y) } };
        }

        const ShapeCut::Polygon first = ShapeCut::CutTriangle(edges, { square[0], square[1], square[2] });
        const ShapeCut::Polygon second = ShapeCut::CutTriangle(edges, { square[2], square[1], square[3] });
        float area = 0.0f;
        bool isInside = true;

        for (const ShapeCut::Polygon* polygon : { &first, &second }) {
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

} // namespace

void DrawingCases() {
    AnswerCases();
    ProtectionCases();
    LevelCases();
    ClipCases();
    MouseCases();
    OrderCases();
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
    CHECK(String("T_ANSWERS") == "1 1 0 0 1 0 1 0" && Fills(ui.Marked(20), 150, 120, 50, 20) && ui.Order() == std::vector<int>({ 21, 20 }) && LevelOf("DRow") == 700);
    const uint64_t list = WidgetOfGlobal("DList");
    Ecs::ExtensionHostStop();
    CHECK(!GetModuleHandleW((folder + L"\\host_drawing.dll").c_str()));
    // Closed, the table answers nothing.
    CHECK(!s_drawing.can() && !s_drawing.set_clip(list, 1) && !s_drawing.set_level(list, 1, 0) && !CSimpleFrame::s_clippingFrames);
    ExtensionTables::Publish();
    ui.Frame();
    CHECK(Fills(ui.Marked(20), 150, 120, 100, 20) && !Interface::Object("DRow")->m_drawingFlags && LevelOf("DRow") == 700);
}
