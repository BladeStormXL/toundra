#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include "engine/graphics/particles/RibbonEmitter.h"
#include "engine/base/Handle.h"
#include "engine/console/ConsoleVar.h"
#include "engine/console/Types.h"
#include "engine/graphics/device/CGxDevice.h"
#include "engine/graphics/device/Gx.h"
#include "engine/graphics/device/modern-programs/Ribbon.h"
#include "engine/graphics/textures/Texture.h"
#include "engine/graphics/shader-effects/CShaderEffect.h"
#include "engine/storm/storm.h"
#include "engine/math/C44Matrix.h"
#include "engine/math/c4vector.h"
#include "engine/math/cmath.h"

static const float MIN_EDGE_LIFE_SPAN = 0.25f;

/// Of a newer file. A ribbon that asks for one edge a second and lives for half of one would have none between its two ends. The number
/// is a setting: no file gives it.
static CVar* s_edgesPerLife;
/// No two keys of a colour or of an alpha are closer than a thirtieth of a second in the files. With fewer edges than keys, the line from
/// one edge to the next cuts off what a key says.
static CVar* s_keysPerSecond;
static CVar* s_steps;
/// A newer ribbon without a life is seen for no longer than this.
static const float NEWER_LEAST_LIFE_SPAN = 0.001f;
/// The indices have 16 bits, and an edge has two vertices.
static const uint32_t MOST_EDGES = 32768;
/// Of a newer ribbon in its life. The rest is for the edges past its end and for the rounding.
static const float NEWER_MOST_EDGES_PER_LIFE = static_cast<float>(MOST_EDGES - 8);

static int32_t s_ribbonRenderEnable = 1;

void CRibbonEmitter::RegisterSettings() {
    s_edgesPerLife = CVar::Register("ribbonEdgesPerLife", "The least edges a ribbon of the newer files has from its start to its end, for the ribbons made from now on (2-32)", CVAR_FLAGS::CVAR_ARCHIVE, "8", nullptr, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Whole(2, 32));
    // Twice as many as the closest keys give each of them an edge near it.
    s_keysPerSecond = CVar::Register("ribbonKeysPerSecond", "The least edges a second of a ribbon of the newer files that changes its colour and that ribbonEdgesPerLife gives more edges than its file asks for, for the ribbons made from now on (10-60)", CVAR_FLAGS::CVAR_ARCHIVE, "30", nullptr, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Whole(10, 60));
    s_steps = CVar::Register("ribbonSteps", "In how many steps the curve between two edges of a ribbon or of a weapon trail of the newer files is drawn (1-8), 1 for straight pieces. At once", CVAR_FLAGS::CVAR_ARCHIVE, "4", nullptr, CATEGORY_GRAPHICS, false, nullptr, false,
        CVarLimits::Whole(static_cast<int32_t>(ModernPrograms::RIBBON_STEPS_BOUNDS.least), static_cast<int32_t>(ModernPrograms::RIBBON_STEPS_BOUNDS.most)));
}

uint32_t CRibbonEmitter::CurveSteps() {
    return s_steps ? static_cast<uint32_t>(s_steps->m_intValue) : ModernPrograms::RIBBON_STEPS;
}

CRibbonMat::CRibbonMat() {
    this->lit = 1;
    this->m_fogged = 1;
    this->m_depthTest = 1;
    this->m_depthWrite = 1;
    this->m_cull = 1;
    this->blendMode = 0;
}

void CRibbonEmitter::ConvertTexSlotToTexCoords() {
    uint32_t cols = this->m_cols;
    uint32_t row = this->m_texSlot / cols;
    float u = (this->m_texSlot % cols) * this->m_tmpDU + this->m_texBox.minY;
    this->m_texSlotBox.minY = u;
    float v = row * this->m_tmpDV + this->m_texBox.minX;
    this->m_texSlotBox.minX = v;
    this->m_texSlotBox.maxY = u + this->m_tmpDU;
    this->m_texSlotBox.maxX = v + this->m_tmpDV;
}

void CRibbonEmitter::SetDataEnabled(BOOL enabled) {
    this->m_flags ^= (this->m_flags ^ (4 * enabled)) & CRibbonEmitter::RUNTIME_FLAGS::DATA_ENABLED;

    if (!(this->m_flags & CRibbonEmitter::RUNTIME_FLAGS::DATA_ENABLED)) {
        this->m_flags &= ~CRibbonEmitter::RUNTIME_FLAGS::POSITION_SET;
    }
}

void CRibbonEmitter::SetUserEnabled(uint32_t enabled) {
    this->m_flags ^= (this->m_flags ^ (8 * enabled)) & CRibbonEmitter::RUNTIME_FLAGS::USER_ENABLED;

    if (!(this->m_flags & CRibbonEmitter::RUNTIME_FLAGS::USER_ENABLED)) {
        this->m_flags &= ~CRibbonEmitter::RUNTIME_FLAGS::POSITION_SET;
    }
}

void CRibbonEmitter::SetTexSlot(uint32_t slot) {
    if (this->m_isNewer) {
        slot %= this->m_rows * this->m_cols;
    }

    STORM_ASSERT(slot < m_rows * m_cols);

    if (this->m_texSlot != slot) {
        this->m_texSlot = slot;
        this->ConvertTexSlotToTexCoords();
    }
}

void CRibbonEmitter::SetAbove(float above) {
    STORM_ASSERT(m_isNewer || above >= 0.0f);

    this->m_above = above;
}

void CRibbonEmitter::SetBelow(float below) {
    STORM_ASSERT(m_isNewer || below >= 0.0f);

    this->m_below = below;
}

void CRibbonEmitter::SetGravity(float gravity) {
    this->m_gravity = gravity;
}

BOOL CRibbonEmitter::IsDead() const {
    return this->m_readPos == this->m_writePos;
}

void CRibbonEmitter::InitInterpDeltas() {
    float dz = this->m_prevPos.z - this->m_currPos.z;
    float dy = this->m_prevPos.y - this->m_currPos.y;
    float dx = this->m_prevPos.x - this->m_currPos.x;
    float distance = CMath::sqrt_(dx * dx + (dy * dy + dz * dz));

    this->m_below0 = C3Vector(this->m_prevPos.x - this->m_prevVertical.x * this->m_below, this->m_prevPos.y - this->m_prevVertical.y * this->m_below, this->m_prevPos.z - this->m_below * this->m_prevVertical.z);
    this->m_below1 = C3Vector(this->m_currPos.x - this->m_currVertical.x * this->m_below, this->m_currPos.y - this->m_currVertical.y * this->m_below, this->m_currPos.z - this->m_below * this->m_currVertical.z);
    this->m_above0 = C3Vector(this->m_above * this->m_prevVertical.x + this->m_prevPos.x, this->m_prevVertical.y * this->m_above + this->m_prevPos.y, this->m_above * this->m_prevVertical.z + this->m_prevPos.z);
    this->m_above1 = C3Vector(this->m_currVertical.x * this->m_above + this->m_currPos.x, this->m_currVertical.y * this->m_above + this->m_currPos.y, this->m_above * this->m_currVertical.z + this->m_currPos.z);
    this->m_prevDirScaled = C3Vector(this->m_prevDir.x * distance, this->m_prevDir.y * distance, this->m_prevDir.z * distance);
    this->m_currDirScaled = C3Vector(this->m_currDir.x * distance, this->m_currDir.y * distance, distance * this->m_currDir.z);
}

void CRibbonEmitter::CloseTextureHandles() {
    uint32_t count = this->m_textures.Count();

    for (uint32_t i = 0; i < count; i++) {
        if (this->m_textures[i]) {
            HandleClose(reinterpret_cast<HOBJECT>(this->m_textures[i]));
        }
    }
}

void CRibbonEmitter::SetPos(const C44Matrix& transform, const C3Vector& position, const C44Matrix* frameOfReference) {
    if (!(this->m_flags & CRibbonEmitter::RUNTIME_FLAGS::DATA_ENABLED) || !(this->m_flags & CRibbonEmitter::RUNTIME_FLAGS::USER_ENABLED)) {
        return;
    }

    C44Matrix matrix = transform;
    matrix.d0 = position.x + matrix.d0;
    matrix.d1 = position.y + matrix.d1;
    matrix.d2 = position.z + matrix.d2;

    if (frameOfReference) {
        matrix *= frameOfReference->AffineInverse();
    }

    this->m_localPos = position;

    if (this->m_flags & CRibbonEmitter::RUNTIME_FLAGS::POSITION_SET) {
        this->m_prevPos = this->m_currPos;
        this->m_prevDir = this->m_currDir;
        this->m_prevVertical = this->m_currVertical;
    } else {
        this->m_prevDir = C3Vector(matrix.c0, matrix.c1, matrix.c2);
        this->m_edgeFraction = 0.0f;
        this->m_prevVertical = C3Vector(matrix.b0, matrix.b1, matrix.b2);
        this->m_prevPos = C3Vector(matrix.d0, matrix.d1, matrix.d2);
        this->m_tintBefore = this->m_tint;
        this->m_flags |= CRibbonEmitter::RUNTIME_FLAGS::POSITION_SET;
    }

    this->m_currPos = C3Vector(matrix.d0, matrix.d1, matrix.d2);
    this->m_currDir = C3Vector(matrix.c0, matrix.c1, matrix.c2);
    this->m_currVertical = C3Vector(matrix.b0, matrix.b1, matrix.b2);
}

int32_t CRibbonEmitter::ReplaceTexture(uint32_t type, HTEXTURE texture) {
    int32_t replaced = 0;

    for (uint32_t i = 0; i < this->m_replaces.Count(); i++) {
        if (this->m_replaces[i] == type) {
            if (this->m_textures[i]) {
                HandleClose(reinterpret_cast<HOBJECT>(this->m_textures[i]));
            }

            replaced++;
            this->m_textures[i] = reinterpret_cast<HTEXTURE>(HandleDuplicate(reinterpret_cast<HOBJECT>(texture)));
        }
    }

    return replaced;
}

/// A part of a colour. A key of a file may hold what is no number, or one no whole number holds: as a byte of a colour both are 0.
static float PartOf(float value) {
    return std::fabs(value) < 1.0e6f ? value : 0.0f;
}

void CRibbonEmitter::SetColor(float r, float g, float b) {
    r = PartOf(r);
    g = PartOf(g);
    b = PartOf(b);
    this->m_diffuseClr.Set(this->m_diffuseClr.a * 255.0f, r, g, b);
    this->m_tint.colour = C3Vector(std::clamp(r, 0.0f, 1.0f), std::clamp(g, 0.0f, 1.0f), std::clamp(b, 0.0f, 1.0f));
}

void CRibbonEmitter::SetAlpha(float alpha, float fade) {
    this->m_diffuseClr.a = static_cast<uint8_t>(static_cast<int32_t>(PartOf(alpha * fade) * 255.0f + 0.5f));
    this->m_tint.alpha = std::clamp(PartOf(alpha), 0.0f, 1.0f);
}

void CRibbonEmitter::ChangeFrameOfReference(const C44Matrix* matrix) {
    const C44Matrix& m = *matrix;

    this->m_prevPos *= m;
    this->m_prevDir = C3Vector(this->m_prevDir.y * m.b0 + this->m_prevDir.z * m.c0 + this->m_prevDir.x * m.a0, m.c1 * this->m_prevDir.z + this->m_prevDir.x * m.a1 + m.b1 * this->m_prevDir.y, this->m_prevDir.y * m.b2 + m.a2 * this->m_prevDir.x + this->m_prevDir.z * m.c2);
    this->m_prevVertical = C3Vector(this->m_prevVertical.y * m.b0 + this->m_prevVertical.x * m.a0 + this->m_prevVertical.z * m.c0, m.c1 * this->m_prevVertical.z + m.b1 * this->m_prevVertical.y + this->m_prevVertical.x * m.a1, this->m_prevVertical.x * m.a2 + this->m_prevVertical.z * m.c2 + this->m_prevVertical.y * m.b2);

    this->m_currPos *= m;
    this->m_currDir = C3Vector(this->m_currDir.z * m.c0 + this->m_currDir.y * m.b0 + this->m_currDir.x * m.a0, this->m_currDir.x * m.a1 + m.c1 * this->m_currDir.z + m.b1 * this->m_currDir.y, this->m_currDir.z * m.c2 + this->m_currDir.y * m.b2 + this->m_currDir.x * m.a2);
    this->m_currVertical = C3Vector(this->m_currVertical.x * m.a0 + this->m_currVertical.y * m.b0 + this->m_currVertical.z * m.c0, this->m_currVertical.x * m.a1 + this->m_currVertical.z * m.c1 + this->m_currVertical.y * m.b1, this->m_currVertical.z * m.c2 + this->m_currVertical.y * m.b2 + m.a2 * this->m_currVertical.x);

    for (uint32_t i = 0; i < this->m_gxVertices.Count(); i++) {
        this->m_gxVertices.m_data[i].p *= m;
    }
}

uint32_t CRibbonEmitter::GetNumBatches() const {
    return this->m_materials.Count();
}

uint32_t CRibbonEmitter::GetNumPrimitives() const {
    if (this->m_readPos >= this->m_writePos) {
        return 2 * (this->m_writePos + this->m_edges.Count() - this->m_readPos);
    }

    return 2 * (this->m_writePos - this->m_readPos);
}

inline void CRibbonEmitter::AdvanceEdge(uint32_t& edge, uint32_t amount) const {
    STORM_ASSERT(amount <= m_edges.Count());
    edge += amount;
    if (edge >= this->m_edges.Count()) {
        edge -= this->m_edges.Count();
    }
}

void CRibbonEmitter::InterpEdge(float age, float t, uint32_t advance) {
    CGxVertexPCT0* vertex = &this->m_gxVertices.m_data[2 * this->m_writePos];
    float s = 1.0f - t;

    vertex[0].p.x = (this->m_below1.x - s * this->m_currDirScaled.x) * t + (this->m_prevDirScaled.x * t + this->m_below0.x) * s;
    vertex[0].p.y = (this->m_below1.y - this->m_currDirScaled.y * s) * t + (this->m_below0.y + this->m_prevDirScaled.y * t) * s;
    vertex[0].p.z = (this->m_below1.z - s * this->m_currDirScaled.z) * t + (this->m_below0.z + this->m_prevDirScaled.z * t) * s;

    vertex[1].p.x = (this->m_above1.x - this->m_currDirScaled.x * s) * t + (t * this->m_prevDirScaled.x + this->m_above0.x) * s;
    vertex[1].p.y = (this->m_above1.y - this->m_currDirScaled.y * s) * t + (this->m_prevDirScaled.y * t + this->m_above0.y) * s;
    vertex[1].p.z = s * (t * this->m_prevDirScaled.z + this->m_above0.z) + (this->m_above1.z - s * this->m_currDirScaled.z) * t;

    this->m_edges.m_data[this->m_writePos] = age;
    this->AdvanceEdge(this->m_writePos, advance);
    STORM_ASSERT(m_writePos != m_readPos || advance == 0);
}

static CRibbonEmitter::Tint Mix(const CRibbonEmitter::Tint& from, const CRibbonEmitter::Tint& to, float t) {
    const auto mix = [t](float a, float b) { return a + (b - a) * t; };
    return { C3Vector(mix(from.colour.x, to.colour.x), mix(from.colour.y, to.colour.y), mix(from.colour.z, to.colour.z)), mix(from.alpha, to.alpha) };
}

void CRibbonEmitter::Update(float elapsedSec, int32_t suppressNewEdges) {
    STORM_ASSERT(m_flags & INITIALIZED);

    float dt = elapsedSec;
    float start = 1.0f;

    if (!(this->m_flags & CRibbonEmitter::RUNTIME_FLAGS::UPDATED) && this->m_edgesPerSec > 0.0f) {
        dt = 1.0f / this->m_edgesPerSec + 0.0001f;
    }

    if (dt < 0.0f) {
        dt = 0.0f;
    } else if (this->m_edgeLifeSpan <= dt) {
        dt = this->m_edgeLifeSpan;
    }

    while (this->m_readPos != this->m_writePos) {
        uint32_t last = this->m_readPos;

        // The end of a newer ribbon lies between two edges: the first one past it stays.
        if (this->m_isNewer) {
            this->AdvanceEdge(last, 1);
        }

        if (this->m_edges.m_data[last] + dt <= this->m_edgeLifeSpan) {
            break;
        }

        this->AdvanceEdge(this->m_readPos, 1);
    }

    const bool emits = !suppressNewEdges && (this->m_flags & CRibbonEmitter::RUNTIME_FLAGS::DATA_ENABLED) && (this->m_flags & CRibbonEmitter::RUNTIME_FLAGS::USER_ENABLED) && (this->m_flags & CRibbonEmitter::RUNTIME_FLAGS::POSITION_SET);

    if (emits) {
        float target = dt * this->m_edgesPerSec + this->m_edgeFraction;
        CImVector color = this->m_diffuseClr;

        if (g_theGxDevicePtr->Caps().m_colorFormat == GxCF_rgba) {
            color.b = this->m_diffuseClr.r;
            color.g = this->m_diffuseClr.g;
            color.r = this->m_diffuseClr.b;
            color.a = this->m_diffuseClr.a;
        }

        // What is added whole does not fade by its alpha.
        if (this->m_isNewer && this->m_materials.Count() && (this->m_materials[0].blendMode == GxBlend_NoAlphaAdd || this->m_materials[0].blendMode == GxBlend_BlendAdd)) {
            const auto faded = [&](uint8_t part) { return static_cast<uint8_t>(part * color.a / 255); };
            color.r = faded(color.r);
            color.g = faded(color.g);
            color.b = faded(color.b);
        }

        this->InitInterpDeltas();

        if (target >= 1.0f) {
            float scale = 1.0f / (target - this->m_edgeFraction);
            int64_t steps = static_cast<int64_t>(floor(target - 1.0f));

            for (int32_t count = static_cast<int32_t>(steps) + 1; count; count--) {
                float t = (start - this->m_edgeFraction) * scale;
                this->m_gxVertices.m_data[2 * this->m_writePos].c = color;
                this->m_gxVertices.m_data[2 * this->m_writePos + 1].c = color;

                // It is born between two updates: its colour is of that moment, as its place is.
                if (this->m_isNewer) {
                    this->m_tints[this->m_writePos] = Mix(this->m_tintBefore, this->m_tint, t);
                }

                this->InterpEdge(-(t * dt), t, 1);
                start = start + 1.0f;
            }
        }

        this->m_edgeFraction = target - floor(target);
        this->InterpEdge(0.0f, 1.0f, 0);

        CGxVertexPCT0* vertex = &this->m_gxVertices.m_data[2 * this->m_writePos];
        vertex[0].tc.x = this->m_texSlotBox.minY;
        vertex[0].tc.y = this->m_texSlotBox.minX;
        vertex[1].tc.x = this->m_texSlotBox.minY;
        vertex[1].tc.y = this->m_texSlotBox.maxX;
        vertex[0].c = color;
        vertex[1].c = color;

        if (this->m_isNewer) {
            this->m_tints[this->m_writePos] = this->m_tint;
            this->m_tintBefore = this->m_tint;
        }
    }

    this->m_worldBounds.b.x = FLT_MAX;
    this->m_worldBounds.b.y = FLT_MAX;
    this->m_worldBounds.b.z = FLT_MAX;
    this->m_worldBounds.t.x = -FLT_MAX;
    this->m_worldBounds.t.y = -FLT_MAX;
    this->m_worldBounds.t.z = -FLT_MAX;

    for (uint32_t i = this->m_readPos; i != this->m_writePos;) {
        CGxVertexPCT0* vertex = &this->m_gxVertices.m_data[2 * i];
        float drop = (this->m_edges.m_data[i] * 2.0f + dt) * this->m_gravity * dt;
        vertex[0].p.z = vertex[0].p.z + drop;
        vertex[1].p.z = drop + vertex[1].p.z;

        for (uint32_t j = 0; j < 2; j++) {
            const C3Vector& p = vertex[j].p;

            if (this->m_worldBounds.b.x > p.x) {
                this->m_worldBounds.b.x = p.x;
            }

            if (this->m_worldBounds.b.y > p.y) {
                this->m_worldBounds.b.y = p.y;
            }

            if (this->m_worldBounds.b.z > p.z) {
                this->m_worldBounds.b.z = p.z;
            }

            if (this->m_worldBounds.t.x < p.x) {
                this->m_worldBounds.t.x = p.x;
            }

            if (this->m_worldBounds.t.y < p.y) {
                this->m_worldBounds.t.y = p.y;
            }

            if (this->m_worldBounds.t.z < p.z) {
                this->m_worldBounds.t.z = p.z;
            }
        }

        this->m_edges.m_data[i] = dt + this->m_edges.m_data[i];

        float u = this->m_edges.m_data[i] * this->m_tmpDU * this->m_ooLifeSpan + this->m_texSlotBox.minY;
        vertex[0].tc.x = u;
        vertex[0].tc.y = this->m_texSlotBox.minX;
        vertex[1].tc.x = u;
        vertex[1].tc.y = this->m_texSlotBox.maxX;

        this->AdvanceEdge(i, 1);
    }

    // The newest place of a newer ribbon that gets no new edges is one of its trail.
    if (this->m_isNewer && !emits && this->m_readPos != this->m_writePos) {
        CGxVertexPCT0* head = &this->m_gxVertices.m_data[2 * this->m_writePos];
        float& age = this->m_edges.m_data[this->m_writePos];
        const float drop = (age * 2.0f + dt) * this->m_gravity * dt;
        age += dt;

        for (uint32_t side = 0; side < 2; side++) {
            head[side].p.z += drop;
            head[side].tc.x = age * this->m_tmpDU * this->m_ooLifeSpan + this->m_texSlotBox.minY;
        }
    }

    this->m_flags = (this->m_flags & ~CRibbonEmitter::RUNTIME_FLAGS::UPDATE_STATE_MASK) | CRibbonEmitter::RUNTIME_FLAGS::UPDATED;
}

float CRibbonEmitter::GetLeastAlpha() const {
    float least = 1.0f;

    if (!this->m_isNewer || this->IsDead()) {
        return least;
    }

    for (uint32_t edge = this->m_readPos;; this->AdvanceEdge(edge, 1)) {
        least = std::min(least, this->m_tints[edge].alpha);

        if (edge == this->m_writePos) {
            return least;
        }
    }
}

void CRibbonEmitter::GetEdges(std::vector<Edge>& to) const {
    STORM_ASSERT(m_isNewer);
    to.clear();

    if (this->m_readPos == this->m_writePos) {
        return;
    }

    const uint32_t count = this->m_edges.Count();

    for (uint32_t edge = this->m_writePos;; edge = (edge + count - 1) % count) {
        const CGxVertexPCT0* const vertex = &this->m_gxVertices.m_data[2 * edge];
        to.push_back({ vertex[0].p, vertex[1].p, this->m_edges.m_data[edge], this->m_tints[edge] });

        if (edge == this->m_readPos) {
            return;
        }
    }
}

static void DuplicateTextures(const TSGrowableArray<HTEXTURE>& source, TSGrowableArray<HTEXTURE>& dest) {
    uint32_t count = source.m_count;
    dest.SetCount(count);

    for (uint32_t i = 0; i < count; i++) {
        dest.m_data[i] = reinterpret_cast<HTEXTURE>(HandleDuplicate(reinterpret_cast<HOBJECT>(source.m_data[i])));
    }
}

CRibbonEmitter::~CRibbonEmitter() {
    this->CloseTextureHandles();
    this->m_flags &= ~CRibbonEmitter::RUNTIME_FLAGS::INITIALIZED;
}

CRibbonEmitter::CRibbonEmitter() {
    this->m_refCount = 1;
    this->m_texSlotBox.minX = 0.0f;
    this->m_texSlotBox.minY = 0.0f;
    this->m_texSlotBox.maxX = 0.0f;
    this->m_texSlotBox.maxY = 0.0f;
    this->m_worldBounds.b.x = FLT_MAX;
    this->m_worldBounds.b.y = FLT_MAX;
    this->m_worldBounds.b.z = FLT_MAX;
    this->m_worldBounds.t.x = -FLT_MAX;
    this->m_worldBounds.t.y = -FLT_MAX;
    this->m_worldBounds.t.z = -FLT_MAX;
    this->m_texBox.minX = 0.0f;
    this->m_texBox.minY = 0.0f;
    this->m_texBox.maxX = 0.0f;
    this->m_texBox.maxY = 0.0f;
    this->m_flags &= ~CRibbonEmitter::RUNTIME_FLAGS::CONSTRUCTOR_RESET_MASK;
}

void CRibbonEmitter::Initialize(float edgesPerSec, float edgeLifeSpanInSec, const CImVector& color, const TSGrowableArray<HTEXTURE>& textures, const TSGrowableArray<CRibbonMat>& materials, const TSGrowableArray<uint32_t>& replaces, const CAaRect& texCoords, uint32_t rows, uint32_t cols) {
    STORM_ASSERT((m_flags & INITIALIZED) == 0);

    if (this->m_isNewer) {
        // A life or a rate that is no finite number counts as none. The rate is one edge a second at least, so that the
        // longest life has as many seconds as there may be edges.
        edgeLifeSpanInSec = std::isfinite(edgeLifeSpanInSec) ? std::clamp(edgeLifeSpanInSec, NEWER_LEAST_LIFE_SPAN, NEWER_MOST_EDGES_PER_LIFE) : NEWER_LEAST_LIFE_SPAN;
        edgesPerSec = std::isfinite(edgesPerSec) ? edgesPerSec : 0.0f;

        if (const float least = s_edgesPerLife->m_floatValue / edgeLifeSpanInSec; edgesPerSec < least) {
            edgesPerSec = this->m_hasMovingTint ? std::max(least, s_keysPerSecond->m_floatValue) : least;
        }

        edgesPerSec = std::max(edgesPerSec, 1.0f);
        edgesPerSec = std::min(edgesPerSec, std::floor(NEWER_MOST_EDGES_PER_LIFE / edgeLifeSpanInSec));
        rows = std::max(rows, 1u);
        cols = std::max(cols, 1u);
    }

    STORM_ASSERT(edgesPerSec >= 1);
    STORM_ASSERT(edgeLifeSpanInSec > 0);
    STORM_ASSERT(materials.Count() == textures.Count());
    STORM_ASSERT(textures.Count() == replaces.Count());

    float roundedEdgesPerSec = ceil(edgesPerSec);

    if (!this->m_isNewer && edgeLifeSpanInSec < MIN_EDGE_LIFE_SPAN) {
        edgeLifeSpanInSec = MIN_EDGE_LIFE_SPAN;
    }

    // One more, and one for the rounding of the ages, for the edge past the end of a newer ribbon.
    uint32_t edgeCount = static_cast<uint32_t>(ceil(roundedEdgesPerSec * edgeLifeSpanInSec) + (this->m_isNewer ? 4.0f : 2.0f));
    STORM_ASSERT(!m_isNewer || edgeCount <= MOST_EDGES);
    this->m_edges.SetCount(edgeCount);

    this->m_flags &= ~CRibbonEmitter::RUNTIME_FLAGS::POSITION_SET;
    this->m_edgeFraction = 0.0f;
    this->m_readPos = 0;
    this->m_writePos = 0;

    this->m_gxVertices.SetCount(2 * edgeCount);
    this->m_tints.assign(this->m_isNewer ? edgeCount : 0, {});
    this->m_gxIndices.SetCount(4 * edgeCount);

    for (uint32_t i = 0; i < this->m_gxIndices.Count(); i++) {
        this->m_gxIndices.m_data[i] = i % (2 * edgeCount);
    }

    this->m_ooLifeSpan = 1.0f / edgeLifeSpanInSec;
    this->m_tmpDU = (texCoords.maxY - texCoords.minY) / cols;
    this->m_tmpDV = (texCoords.maxX - texCoords.minX) / rows;
    this->m_ooTmpDU = 1.0f / this->m_tmpDU;
    this->m_ooTmpDV = 1.0f / this->m_tmpDV;
    this->m_edgesPerSec = roundedEdgesPerSec;
    this->m_edgeLifeSpan = edgeLifeSpanInSec;
    this->m_diffuseClr = color;
    this->m_materials = materials;
    DuplicateTextures(textures, this->m_textures);
    this->m_replaces = replaces;
    this->m_texBox = texCoords;
    this->m_rows = rows;
    this->m_cols = cols;
    this->m_texSlot = 0;
    this->ConvertTexSlotToTexCoords();
    this->m_flags |= CRibbonEmitter::RUNTIME_FLAGS::INITIAL_ENABLED_MASK;
    this->m_above = 10.0f;
    this->m_below = 10.0f;
    this->m_gravity = 0.0f;
}

void CRibbonEmitter::DecRef() {
    if (this->m_refCount-- == 1) {
        delete this;
    }
}

int32_t CRibbonEmitter::Render(const C44Matrix* frameOfReference, float share) {
    STORM_ASSERT(m_flags & INITIALIZED);

    if (!s_ribbonRenderEnable || this->m_readPos == this->m_writePos) {
        return 0;
    }

    C44Matrix world;

    if (frameOfReference) {
        world = *frameOfReference;
    }

    world.d0 = world.d0 - this->m_localPos.x;
    world.d1 = world.d1 - this->m_localPos.y;
    world.d2 = world.d2 - this->m_localPos.z;
    g_theGxDevicePtr->XformPushAndSet(GxXform_World, world);

    CGxBuf* vertexBuf = g_theGxDevicePtr->BufStream(GxPoolTarget_Vertex, sizeof(CGxVertexPCT0), this->m_gxVertices.Count());
    CGxBuf* indexBuf = g_theGxDevicePtr->BufStream(GxPoolTarget_Index, sizeof(uint16_t), this->m_gxIndices.Count());
    const CGxVertexPCT0* vertices = this->m_gxVertices.m_data;

    // The program of a ribbon takes the alpha of its vertices alone.
    if (share < 1.0f) {
        static std::vector<CGxVertexPCT0> s_faded;
        s_faded.assign(vertices, vertices + this->m_gxVertices.Count());

        for (CGxVertexPCT0& vertex : s_faded) {
            vertex.c.a = static_cast<uint8_t>(vertex.c.a * share + 0.5f);
        }

        vertices = s_faded.data();
    }

    GxBufData(vertexBuf, vertices, sizeof(CGxVertexPCT0) * this->m_gxVertices.Count(), 0);
    GxPrimVertexPtr(vertexBuf, GxVBF_PCT);

    uint32_t indexCount;

    if (this->m_readPos >= this->m_writePos) {
        indexCount = 2 * (this->m_writePos + this->m_edges.Count() - this->m_readPos) + 2;
    } else {
        indexCount = 2 * (this->m_writePos - this->m_readPos) + 2;
    }

    GxBufData(indexBuf, &this->m_gxIndices.m_data[2 * this->m_readPos], sizeof(uint16_t) * indexCount, 0);
    g_theGxDevicePtr->PrimIndexPtr(indexBuf);

    CGxBatch batch;
    batch.m_primType = GxPrim_TriangleStrip;
    batch.m_start = 0;
    batch.m_count = indexCount;
    batch.m_minIndex = 0;
    batch.m_maxIndex = this->m_gxVertices.Count() - 1;

    for (uint32_t i = 0; i < this->m_materials.Count(); i++) {
        g_theGxDevicePtr->RsPush();

        const CRibbonMat& material = this->m_materials.m_data[i];
        C4Vector emissive;

        if (material.lit) {
            emissive.x = 0.0f;
            emissive.y = 0.0f;
            emissive.z = 0.0f;
            emissive.w = 0.0f;
        } else {
            emissive.x = 1.0f;
            emissive.y = 1.0f;
            emissive.z = 1.0f;
            emissive.w = 0.0f;
        }

        CShaderEffect::SetEmissive(emissive);
        CShaderEffect::SetFogEnabled(material.m_fogged);
        CShaderEffect::SetLightingEnabled(material.lit);
        g_theGxDevicePtr->RsSet(GxRs_DepthTest, static_cast<int32_t>(material.m_depthTest));
        g_theGxDevicePtr->RsSet(GxRs_DepthWrite, static_cast<int32_t>(material.m_depthWrite));
        g_theGxDevicePtr->RsSet(GxRs_Culling, static_cast<int32_t>(material.m_cull));
        g_theGxDevicePtr->RsSet(GxRs_BlendingMode, static_cast<int32_t>(material.blendMode));
        CShaderEffect::SetAlphaRefDefault();

        CGxTex* gxTex = TextureGetGxTex(this->m_textures.m_data[i], 0, nullptr);

        if (gxTex) {
            g_theGxDevicePtr->RsSet(GxRs_Texture0, gxTex);
            GxTexSetWrap(gxTex, GxTex_Clamp, GxTex_Clamp);
            CShaderEffect::SetDefaultShaders(0);
            CShaderEffect::UpdateWorldViewMatrix();
            g_theGxDevicePtr->Draw(&batch, 1);
        }

        g_theGxDevicePtr->RsPop();
    }

    GxXformPop(GxXform_World);

    return 1;
}
