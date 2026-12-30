#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <utility>
#include "game/spells/Lightning.h"
#include "engine/base/Status.h"
#include "engine/graphics/device/CGxDevice.h"
#include "engine/graphics/device/Gx.h"
#include "engine/graphics/textures/Texture.h"
#include "engine/storm/storm.h"
#include "engine/math/C44Matrix.h"
#include "engine/math/cmath.h"
#include "engine/math/crandom.h"
#include "game/world/World.h"
#include "engine/graphics/shader-effects/Types.h"
#include "game/data/Tables.h"
#include "game/data/db2/ChainRows.h"
#include "game/spells/SpellTextures.h"

static C3Vector s_beamAxisX;

static C3Vector s_beamDir;

static C3Vector s_beamAxisZ;

static C3Vector s_jointAxisX;

static C3Vector s_jointAxisY;

static C3Vector s_jointAxisZ;

static C3Vector s_waveOffset;

static C3Vector s_arcOffset;

static CRndSeed s_rndSeed(0);

/// A row of the 3.3.5 file names its texture, a newer one gives the numbers of up to three. The edges along the chain do not meet.
static std::shared_ptr<HTEXTURE__> OpenTexture(const SpellChainRow& row, uint32_t index) {
    if (row.textureFile[index]) {
        return SpellTextures::Open(row.textureFile[index], false);
    }

    if (index || !*row.texture) {
        return nullptr;
    }

    CStatus status;
    return { TextureCreate(row.texture, CGxTexFlags(GxTex_Linear, 1, 0, 0, 0, 0, 1), &status, 0), TextureClose };
}

std::shared_ptr<const ChainTextures> ChainTextures::Of(const SpellChainRow& row) {
    auto textures = std::make_shared<ChainTextures>();

    for (uint32_t index = 0; index < SpellChainRow::MOST_TEXTURES; index++) {
        textures->open[index] = OpenTexture(row, index);
    }

    return textures->open[0] ? textures : nullptr;
}

void CLightning::SetTextures(std::shared_ptr<const ChainTextures> textures) {
    this->mTextures = std::move(textures);
}

/// The number that four letters of SpellChainRow::combo hold.
static uint32_t DecodeChain(uint32_t id) {

    uint32_t bits = id & 0xFEFEFEFE;
    uint32_t high = (bits >> 7) & 0x200000;
    high = ((high | (bits & 0x20000000)) >> 3) | (bits & 0x2000000);
    high = ((high >> 4) | (bits & 0x40000000)) >> 3;
    high |= bits & 0x4000000;

    return (high >> 11) | ((((bits >> 4) & 0xFF800000) | bits) & 0xFFFFFF);
}

std::vector<const SpellChainRow*> CLightning::ChainsOf(uint32_t chainId) {
    std::vector<const SpellChainRow*> chains;
    const SpellChainRow* const first = g_table<SpellChainRow>.Find(chainId);

    if (!first) {
        return chains;
    }

    chains.push_back(first);

    // A newer row may name none between two others.
    for (const uint32_t next : first->next) {
        if (const SpellChainRow* chain = next ? g_table<SpellChainRow>.Find(next) : nullptr) {
            chains.push_back(chain);
        }
    }

    const size_t letters = std::min(strlen(first->combo), SpellChainRow::MOST_NEXT * sizeof(uint32_t));

    for (size_t at = 0; at + sizeof(uint32_t) <= letters; at += sizeof(uint32_t)) {
        uint32_t next = 0;
        memcpy(&next, first->combo + at, sizeof(next));
        const SpellChainRow* const chain = g_table<SpellChainRow>.Find(DecodeChain(next));

        if (!chain) {
            break;
        }

        chains.push_back(chain);
    }

    return chains;
}

static float RandomFloat(float min, float max) {
    return (max - min) * CRandom::ufloat_(s_rndSeed) + min;
}

void CLightning::Reset() {
    this->mFlags &= ~RUNTIME_FLAGS::FLAG_RESET_MASK;
    this->mWaveAngle = (this->mRec->maxWaveAngle - this->mRec->minWaveAngle) * CRandom::ufloat_(s_rndSeed) + this->mRec->minWaveAngle;
    this->mWaveSpin = (this->mRec->maxWaveSpin - this->mRec->minWaveSpin) * CRandom::ufloat_(s_rndSeed) + this->mRec->minWaveSpin;

    if (this->mRec->flags & SpellChainRow::FLAG_FIXED_WAVE_PHASE) {
        this->mWavePhase = this->mRec->wavePhase;
    } else {
        this->mWavePhase = CRandom::ufloat_(s_rndSeed) * TWO_PI;
    }

    this->mArcAngle = (this->mRec->maxArcAngle - this->mRec->minArcAngle) * CRandom::ufloat_(s_rndSeed) + this->mRec->minArcAngle;
    this->mArcSpin = (this->mRec->maxArcSpin - this->mRec->minArcSpin) * CRandom::ufloat_(s_rndSeed) + this->mRec->minArcSpin;
    this->mFlickerTimer = (this->mRec->maxFlickerOn - this->mRec->minFlickerOn) * CRandom::ufloat_(s_rndSeed) + this->mRec->minFlickerOn;
    this->mPulsePos = 0.0f;

    if (this->mRec->pulseSpeed < 0.0f) {
        this->mFlags |= RUNTIME_FLAGS::FLAG_INITIAL_PULSE_WRAP;
    }

    this->mTexRandom = CRandom::ufloat_(s_rndSeed);
}

void CLightning::RandomizeJoint(LightningJoint& joint, float radius) {
    float z = CRandom::sfloat_(s_rndSeed);
    joint.m_pos.x = CRandom::sfloat_(s_rndSeed) * radius;
    joint.m_pos.y = 0.0f;
    joint.m_pos.z = radius * z;

    float speed = CRandom::sfloat_(s_rndSeed);
    joint.m_velocity.x = CRandom::sfloat_(s_rndSeed) * this->mRec->jointMoveSpeed;
    joint.m_velocity.y = 0.0f;
    joint.m_velocity.z = this->mRec->jointMoveSpeed * speed;

    if (this->mFlags & RUNTIME_FLAGS::FLAG_JOINTS_INITIALIZED) {
        joint.m_jumpTimer = CRandom::ufloat_(s_rndSeed) * this->mRec->maxJointJumpTime;
    } else {
        joint.m_jumpTimer = (this->mRec->maxJointJumpTime - this->mRec->minJointJumpTime) * CRandom::ufloat_(s_rndSeed) + this->mRec->minJointJumpTime;
    }
}

static void ComputeXZAxesFromYAxis(C3Vector& axisX, const C3Vector& axisY, C3Vector& axisZ) {
    axisX.x = axisY.y;
    axisX.z = 0.0f;

    if (fabs(axisX.x) >= 0.00000023841858f) {
        axisX.y = -axisY.x;
        float scale = 1.0f / CMath::sqrt_(axisX.y * axisX.y + axisX.x * axisX.x);
        axisX.x = axisX.x * scale;
        axisX.y = axisX.y * scale;
        axisX.z = 0.0f * scale;
    } else if (axisY.x <= 0.0f) {
        axisX.y = 1.0f;
    } else {
        axisX.y = -1.0f;
    }

    float scale = 1.0f / (CMath::sqrt_(axisY.z * axisY.z + axisY.y * axisY.y + axisY.x * axisY.x) + 0.0000000099999999f);
    axisZ.x = (axisX.y * axisY.z - axisX.z * axisY.y) * scale;
    axisZ.y = (axisY.x * axisX.z - axisX.x * axisY.z) * scale;
    axisZ.z = (axisX.x * axisY.y - axisX.y * axisY.x) * scale;
}

void CLightning::BuildPoint(C3Vector& point, const C3Vector& base, float t, LightningJoint& joint, float scale) {
    C3Vector smooth;

    if (*reinterpret_cast<int32_t*>(&joint.m_smoothPos.x) == -1) {
        smooth = joint.m_pos;
    } else {
        float smoothness = this->mRec->jointSmoothness;
        smooth.x = joint.m_smoothPos.x * smoothness + joint.m_pos.x * (1.0f - smoothness);
        smooth.y = joint.m_smoothPos.y * smoothness + joint.m_pos.y * (1.0f - smoothness);
        smooth.z = joint.m_smoothPos.z * smoothness + joint.m_pos.z * (1.0f - smoothness);
    }

    joint.m_smoothPos = smooth;

#if defined(TOUNDRA_ASSERTIONS)
    // Assertion builds only (12213).
    CMath::checkfloats(&base.x, 3, "CLightning::BuildPoint [1]", -9.9999996e24f, 9.9999996e24f);
    CMath::checkfloats(&smooth.x, 3, "CLightning::BuildPoint [2]", -9.9999996e24f, 9.9999996e24f);
    CMath::checkfloats(&s_jointAxisX.x, 3, "CLightning::BuildPoint [3]", -9.9999996e24f, 9.9999996e24f);
    CMath::checkfloats(&s_jointAxisY.x, 3, "CLightning::BuildPoint [4]", -9.9999996e24f, 9.9999996e24f);
    CMath::checkfloats(&s_jointAxisZ.x, 3, "CLightning::BuildPoint [5]", -9.9999996e24f, 9.9999996e24f);
    CMath::checkfloats(&t, 1, "CLightning::BuildPoint [6]", -9.9999996e24f, 9.9999996e24f);
    CMath::checkfloats(&scale, 1, "CLightning::BuildPoint [7]", -9.9999996e24f, 9.9999996e24f);
#endif

    point.x = s_jointAxisX.x * smooth.x;
    point.y = s_jointAxisX.y * smooth.x;
    point.z = smooth.x * s_jointAxisX.z;

    point.x = (s_jointAxisZ.x * smooth.z + point.x) * scale;
    point.y = (s_jointAxisZ.y * smooth.z + point.y) * scale;
    point.z = scale * (smooth.z * s_jointAxisZ.z + point.z);

    point.x = s_jointAxisY.x * t + point.x;
    point.y = s_jointAxisY.y * t + point.y;
    point.z = t * s_jointAxisY.z + point.z;

    point.x = point.x + base.x;
    point.y = point.y + base.y;
    point.z = point.z + base.z;
}

void CLightning::ApplyPulsingToVertexData(int32_t& start, int32_t& count) {
    const SpellChainRow* chainEffects = this->mRec;

    if (!(chainEffects->flags & SpellChainRow::FLAG_PULSE)) {
        start = 0;
        count = this->mPositions.Count();
        return;
    }

    float dx = this->mDstPos.x - this->mSrcPos.x;
    float dy = this->mDstPos.y - this->mSrcPos.y;
    float dz = this->mDstPos.z - this->mSrcPos.z;
    float step = CMath::sqrt_(dx * dx + dy * dy + dz * dz) / static_cast<float>(this->mPoints.Count() - 1);

    float fadeOutEnd = this->mPulsePos - chainEffects->pulseFadeLength;
    float fadeInEnd = fadeOutEnd - chainEffects->pulseLength;
    float fadeInStart = fadeInEnd - chainEffects->pulseFadeLength;
    uint32_t alpha = this->mColor.a;
    float fadeInScale = 255.0f / (fadeInEnd - fadeInStart);
    float fadeOutScale = 255.0f / (this->mPulsePos - fadeOutEnd);
    float alphaScale = alpha * (1.0f / 255.0f);

    start = 0;

    float pos = 0.0f;
    uint32_t i = 0;

    for (; i < this->mColors.Count(); i += 2) {
        if (pos < fadeInStart) {
            this->mColors.m_data[i].a = 0;
            start = i;
        } else if (pos < fadeInEnd) {
            this->mColors.m_data[i].a = static_cast<uint8_t>(CMath::fint_(alphaScale * (pos - fadeInStart) * fadeInScale));
        } else if (fadeOutEnd > pos) {
            this->mColors.m_data[i].a = this->mColor.a;
        } else if (pos >= this->mPulsePos) {
            this->mColors.m_data[i].a = 0;
            this->mColors.m_data[i + 1].a = 0;
            count = i + 1 - start;
            return;
        } else {
            this->mColors.m_data[i].a = static_cast<uint8_t>(CMath::fint_(alphaScale * (this->mPulsePos - pos) * fadeOutScale));
        }

        this->mColors.m_data[i + 1].a = this->mColors.m_data[i].a;
        pos += step;
    }

    count = i - start;
}

void CLightning::SetSrcPos(const C3Vector& pos) {
#if defined(TOUNDRA_ASSERTIONS)
    CMath::checkfloats(&pos.x, 3, "CLightning::SetSrcPos", -9.9999996e24f, 9.9999996e24f); // Assertion builds only (12213).
#endif
    this->mSrcPos = pos;
}

void CLightning::SetDstPos(const C3Vector& pos) {
#if defined(TOUNDRA_ASSERTIONS)
    CMath::checkfloats(&pos.x, 3, "CLightning::SetDstPos", -9.9999996e24f, 9.9999996e24f); // Assertion builds only (12213).
#endif
    this->mDstPos = pos;
}

CLightning* CLightningManager::GetTempPtr(uint32_t index) {
    if (index == 0xFFFFFFFF || index >= this->mLiveBolts.Count()) {
        return nullptr;
    }

    CLightning* bolt = this->mLiveBolts.m_data[index];

    if (reinterpret_cast<uintptr_t>(bolt) & NOTUSEDFLAG) {
        return nullptr;
    }

    return bolt;
}

void CLightningManager::Move(uint32_t boltId, C3Vector* src, C3Vector* dst) {
    STORM_ASSERT(BADBOLT != boltId && boltId < mLiveBolts.Count());
    STORM_ASSERT(0 == (NOTUSEDFLAG & (uintptr_t)mLiveBolts[boltId]));

    if (src) {
#if defined(TOUNDRA_ASSERTIONS)
        CMath::checkfloats(&src->x, 3, "CLightning::SetSrcPos", -9.9999996e24f, 9.9999996e24f); // 12213 inlines SetSrcPos/SetDstPos here.
#endif
        this->mLiveBolts.m_data[boltId]->mSrcPos = *src;

        if (!dst) {
            return;
        }
    } else if (!dst) {
        SErrSetLastError(STORM_ERROR_INVALID_PARAMETER);
        return;
    }

#if defined(TOUNDRA_ASSERTIONS)
    CMath::checkfloats(&dst->x, 3, "CLightning::SetDstPos", -9.9999996e24f, 9.9999996e24f);
#endif
    this->mLiveBolts.m_data[boltId]->mDstPos = *dst;
}

void CLightningManager::SetBoltVisible(uint32_t index, bool visible) {
    if (index == 0xFFFFFFFF || index >= this->mLiveBolts.Count()) {
        return;
    }

    CLightning* bolt = this->mLiveBolts.m_data[index];

    if (reinterpret_cast<uintptr_t>(bolt) & NOTUSEDFLAG) {
        return;
    }

    if (visible) {
        bolt->mFlags |= CLightning::RUNTIME_FLAGS::FLAG_VISIBLE;
    } else {
        bolt->mFlags &= ~CLightning::RUNTIME_FLAGS::FLAG_VISIBLE;
    }
}

CLightning::CLightning() {
    std::ranges::fill(this->mTexOffset, 0.0f);
    this->mFrame = 0;
    this->mFrameTimer = 0.0f;
    this->mSeen = 1.0f;
    this->mFlags = RUNTIME_FLAGS::FLAG_NONE;
    this->mWaveAngle = 0.0f;
    this->mWaveSpin = 0.0f;
    this->mWavePhase = 0.0f;
    this->mArcAngle = 0.0f;
    this->mArcSpin = 0.0f;
    this->mFlickerTimer = 0.0f;
    this->mPulsePos = 0.0f;
    this->mTexRandom = 0.0f;
}

CLightning::~CLightning() = default;

void CLightning::SetSeen(float seen) {
    const auto part = [seen](uint8_t value) { return static_cast<uint8_t>(std::lround(static_cast<float>(value) * seen)); };
    this->mSeen = seen;
    this->mColor.a = part(this->mColor.a);

    // These add the colour without a look at its alpha.
    if (this->mRec->blendMode == GxBlend_NoAlphaAdd || this->mRec->blendMode == GxBlend_Screen || this->mRec->blendMode == GxBlend_BlendAdd) {
        this->mColor.r = part(this->mColor.r);
        this->mColor.g = part(this->mColor.g);
        this->mColor.b = part(this->mColor.b);
    }

    std::fill_n(this->mColors.m_data, this->mColors.Count(), this->mColor);
}

void CLightning::Init(const SpellChainRow* chainEffects) {
    this->mRec = chainEffects;
    this->mSeen = 1.0f;
    this->mWidthCurve = chainEffects->widthCurveId ? Curves::Playable(chainEffects->widthCurveId) : Curves::Points();
    this->mColor.a = chainEffects->alpha;
    this->mColor.r = chainEffects->red;
    this->mColor.g = chainEffects->green;
    this->mColor.b = chainEffects->blue;

    if (!(this->mRec->flags & SpellChainRow::FLAG_PULSE)) {
        for (uint32_t i = 0; i < this->mColors.Count(); i++) {
            this->mColors.m_data[i] = this->mColor;
        }
    }

    this->mFrame = 0;
    this->mFrameTimer = chainEffects->timePerFlipFrame;
    this->mFlags &= ~RUNTIME_FLAGS::FLAG_ENDPOINT_MASK;
    this->Reset();
}

/// How wide the chain is at a share of its length.
float CLightning::WidthAt(float share) const {
    const SpellChainRow& row = *this->mRec;
    const float end = row.endWidth < 0.0f ? row.startWidth : row.endWidth;
    const float width = row.startWidth + (end - row.startWidth) * share;
    return this->mWidthCurve.empty() ? width : width * Curves::At(this->mWidthCurve, share);
}

void CLightning::PrecomputeBeamValues() {
    s_beamDir.x = this->mDstPos.x - this->mSrcPos.x;
    s_beamDir.y = this->mDstPos.y - this->mSrcPos.y;
    s_beamDir.z = this->mDstPos.z - this->mSrcPos.z;
    ComputeXZAxesFromYAxis(s_beamAxisX, s_beamDir, s_beamAxisZ);

    const SpellChainRow* chainEffects = this->mRec;

    if (fabs(chainEffects->waveHeight) >= 0.00000023841858f && !(chainEffects->flags & SpellChainRow::FLAG_HELICAL_WAVE)) {
        float c = CMath::cos_(this->mWaveAngle) * chainEffects->waveHeight;
        float cx = s_beamAxisZ.x * c;
        float cy = s_beamAxisZ.y * c;
        float cz = c * s_beamAxisZ.z;
        float s = CMath::sin_(this->mWaveAngle) * chainEffects->waveHeight;
        s_waveOffset.x = s_beamAxisX.x * s + cx;
        s_waveOffset.y = s_beamAxisX.y * s + cy;
        s_waveOffset.z = s * s_beamAxisX.z + cz;
    }

    chainEffects = this->mRec;

    if (fabs(chainEffects->arcHeight) >= 0.00000023841858f) {
        float c = CMath::cos_(this->mArcAngle) * chainEffects->arcHeight;
        float cx = s_beamAxisZ.x * c;
        float cy = s_beamAxisZ.y * c;
        float cz = c * s_beamAxisZ.z;
        float s = CMath::sin_(this->mArcAngle) * chainEffects->arcHeight;
        s_arcOffset.x = s_beamAxisX.x * s + cx;
        s_arcOffset.y = s_beamAxisX.y * s + cy;
        s_arcOffset.z = s * s_beamAxisX.z + cz;
    }
}

void CLightning::ApplyWaveToPosition(C3Vector& position, float t, float length) {
    const SpellChainRow* chainEffects = this->mRec;
    float envelope = 1.0f - (t - 0.5f) * (t - 0.5f) * 4.0f;
    float angle = t * chainEffects->waveFrequency * length + this->mWavePhase;

    if (chainEffects->flags & SpellChainRow::FLAG_HELICAL_WAVE) {
        float height = envelope * chainEffects->waveHeight;
        float s = CMath::sin_(angle) * height;
        float sx = s_beamAxisZ.x * s;
        float sy = s_beamAxisZ.y * s;
        float sz = s * s_beamAxisZ.z;
        float c = CMath::cos_(angle) * height;
        position.x = s_beamAxisX.x * c + sx + position.x;
        position.y = s_beamAxisX.y * c + sy + position.y;
        position.z = c * s_beamAxisX.z + sz + position.z;
    } else {
        float s = envelope * sin(angle);
        position.x = s_waveOffset.x * s + position.x;
        position.y = s_waveOffset.y * s + position.y;
        position.z = s * s_waveOffset.z + position.z;
    }
}

void CLightning::BuildPoints() {
    uint32_t last = this->mJoints.Count() - 1;
    this->mPoints.m_data[0] = this->mSrcPos;
    this->mPoints.m_data[last] = this->mDstPos;

    this->PrecomputeBeamValues();

    s_jointAxisX = s_beamAxisX;
    s_jointAxisY = s_beamDir;
    s_jointAxisZ = s_beamAxisZ;

    for (uint32_t i = 1; i < last; i++) {
        this->BuildPoint(this->mPoints.m_data[i], this->mPoints.m_data[0], static_cast<float>(i) * (1.0f / static_cast<float>(last)), this->mJoints.m_data[i], 1.0f);
    }
}

void CLightning::BuildPointsUsingHierarchy() {
    int32_t last = this->mJoints.Count() - 1;
    this->mPoints.m_data[0] = this->mSrcPos;
    this->mPoints.m_data[last] = this->mDstPos;

    this->PrecomputeBeamValues();

    C3Vector beam;
    beam.x = this->mDstPos.x - this->mSrcPos.x;
    beam.y = this->mDstPos.y - this->mSrcPos.y;
    beam.z = this->mDstPos.z - this->mSrcPos.z;
    s_jointAxisY = beam;
    ComputeXZAxesFromYAxis(s_jointAxisX, s_jointAxisY, s_jointAxisZ);

    const SpellChainRow* chainEffects = this->mRec;
    int32_t minorStep = chainEffects->jointsPerMinorJoint;
    int32_t majorStep = minorStep * chainEffects->minorJointsPerMajorJoint;
    float majorT = 1.0f / static_cast<float>(last);
    float majorScale = chainEffects->majorJointScale;

    for (int32_t i = majorStep; i < last; i += majorStep) {
        this->BuildPoint(this->mPoints.m_data[i], this->mPoints.m_data[0], static_cast<float>(i) * majorT, this->mJoints.m_data[i], majorScale);
    }

    float minorScale = chainEffects->minorJointScale;
    int32_t next = majorStep < last ? majorStep : last;

    C3Vector base = this->mPoints.m_data[0];
    s_jointAxisY.x = this->mPoints.m_data[next].x - base.x;
    s_jointAxisY.y = this->mPoints.m_data[next].y - base.y;
    s_jointAxisY.z = this->mPoints.m_data[next].z - base.z;
    ComputeXZAxesFromYAxis(s_jointAxisX, s_jointAxisY, s_jointAxisZ);

    float minorStepF = static_cast<float>(minorStep);
    float step = minorStepF / static_cast<float>(next);
    float t = step;

    if (minorStep < last) {
        for (int32_t i = minorStep; i < last; i += minorStep) {
            if (i == next) {
                next = i + majorStep;

                if (next >= last) {
                    next = last;
                }

                base = this->mPoints.m_data[i];
                s_jointAxisY.x = this->mPoints.m_data[next].x - base.x;
                s_jointAxisY.y = this->mPoints.m_data[next].y - base.y;
                s_jointAxisY.z = this->mPoints.m_data[next].z - base.z;
                ComputeXZAxesFromYAxis(s_jointAxisX, s_jointAxisY, s_jointAxisZ);
                step = minorStepF / static_cast<float>(next - i);
                t = step;
            } else {
                this->BuildPoint(this->mPoints.m_data[i], base, t, this->mJoints.m_data[i], minorScale);
                t += step;
            }
        }

        next = minorStep;
    } else {
        next = last;
    }

    base = this->mPoints.m_data[0];
    s_jointAxisY.x = this->mPoints.m_data[next].x - base.x;
    s_jointAxisY.y = this->mPoints.m_data[next].y - base.y;
    s_jointAxisY.z = this->mPoints.m_data[next].z - base.z;
    ComputeXZAxesFromYAxis(s_jointAxisX, s_jointAxisY, s_jointAxisZ);

    step = 1.0f / static_cast<float>(next);
    t = step;

    for (int32_t i = 1; i < last; i++) {
        if (i == next) {
            next = i + minorStep;

            if (next >= last) {
                next = last;
            }

            base = this->mPoints.m_data[i];
            s_jointAxisY.x = this->mPoints.m_data[next].x - base.x;
            s_jointAxisY.y = this->mPoints.m_data[next].y - base.y;
            s_jointAxisY.z = this->mPoints.m_data[next].z - base.z;
            ComputeXZAxesFromYAxis(s_jointAxisX, s_jointAxisY, s_jointAxisZ);
            step = 1.0f / static_cast<float>(next - i);
            t = step;
        } else {
            this->BuildPoint(this->mPoints.m_data[i], base, t, this->mJoints.m_data[i], 1.0f);
            t += step;
        }
    }
}

void CLightning::Render(uint32_t boltId, const C3Vector& cameraPos) {
    this->mFlags &= ~RUNTIME_FLAGS::FLAG_ENDPOINT_MASK;

    if (!(this->mFlags & RUNTIME_FLAGS::FLAG_VISIBLE) || (this->mFlags & RUNTIME_FLAGS::FLAG_FLICKER_OFF)) {
        return;
    }

    if (this->mCoordUpdateData.callback) {
        C3Vector srcPos = this->mSrcPos;
        C3Vector dstPos = this->mDstPos;
        this->mCoordUpdateData.callback(this->mCoordUpdateData.context, boltId, &srcPos, &dstPos);
#if defined(TOUNDRA_ASSERTIONS)
        CMath::checkfloats(&srcPos.x, 3, "CLightning::SetSrcPos", -9.9999996e24f, 9.9999996e24f); // 12213 inlines SetSrcPos/SetDstPos here.
#endif
        this->mSrcPos = srcPos;
#if defined(TOUNDRA_ASSERTIONS)
        CMath::checkfloats(&dstPos.x, 3, "CLightning::SetDstPos", -9.9999996e24f, 9.9999996e24f);
#endif
        this->mDstPos = dstPos;
    }

    if ((this->mRec->flags & SpellChainRow::FLAG_HIERARCHICAL_POINTS) && this->mRec->jointsPerMinorJoint && this->mRec->minorJointsPerMajorJoint) {
        this->BuildPointsUsingHierarchy();
    } else {
        this->BuildPoints();
    }

    uint32_t pointCount = this->mPoints.Count();

    this->mPositions.m_data[0] *= 0.0f;
    this->mPositions.m_data[1] *= 0.0f;

    C3Vector prev = this->mPoints.m_data[0];
    this->mBounds.b = prev;
    this->mBounds.t = prev;

    const SpellChainRow* chainEffects = this->mRec;
    bool wave = chainEffects->waveHeight != 0.0f;
    bool arc = chainEffects->arcHeight != 0.0f;

    float dx = this->mDstPos.x - this->mSrcPos.x;
    float dy = this->mDstPos.y - this->mSrcPos.y;
    float dz = this->mDstPos.z - this->mSrcPos.z;
    float length = CMath::sqrt_(dx * dx + dz * dz + dy * dy);
    float step = 1.0f / static_cast<float>(pointCount - 1);

    if (!(chainEffects->flags & SpellChainRow::FLAG_FLAT)) {
        float t = step;
        float prevWidth = this->WidthAt(0.0f);
        uint32_t end = 2 * pointCount - 2;

        for (uint32_t i = 0; i < end; i += 2) {
            C3Vector point = this->mPoints.m_data[(i + 2) >> 1];

#if defined(TOUNDRA_ASSERTIONS)
            // Assertion builds only (12213).
            CMath::checkfloats(&prev.x, 3, "CLightning::Render [1]", -9.9999996e24f, 9.9999996e24f);
            CMath::checkfloats(&point.x, 3, "CLightning::Render [2]", -9.9999996e24f, 9.9999996e24f);
            CMath::checkfloats(&t, 1, "CLightning::Render [3]", -9.9999996e24f, 9.9999996e24f);
            CMath::checkfloats(&length, 1, "CLightning::Render [4]", -9.9999996e24f, 9.9999996e24f);
#endif

            if (wave) {
                this->ApplyWaveToPosition(point, t, length);
            }

            if (arc) {
                float envelope = 1.0f - (t - 0.5f) * (t - 0.5f) * 4.0f;
                point.x = s_arcOffset.x * envelope + point.x;
                point.y = envelope * s_arcOffset.y + point.y;
                point.z = envelope * s_arcOffset.z + point.z;
            }

#if defined(TOUNDRA_ASSERTIONS)
            CMath::checkfloats(&point.x, 3, "CLightning::Render [5]", -9.9999996e24f, 9.9999996e24f);
            CMath::checkfloats(&cameraPos.x, 3, "CLightning::Render [6]", -9.9999996e24f, 9.9999996e24f);
#endif

            C3Vector view;
            view.x = (point.x + prev.x) * 0.5f - cameraPos.x;
            view.y = (point.y + prev.y) * 0.5f - cameraPos.y;
            view.z = (point.z + prev.z) * 0.5f - cameraPos.z;

            C3Vector segment;
            segment.x = point.x - prev.x;
            segment.y = point.y - prev.y;
            segment.z = point.z - prev.z;

            C3Vector normal;
            normal.x = segment.y * view.z - view.y * segment.z;
            normal.y = segment.z * view.x - view.z * segment.x;
            normal.z = segment.x * view.y - segment.y * view.x;

            float normalLength = CMath::sqrt_(normal.z * normal.z + normal.x * normal.x + normal.y * normal.y);

            if (normalLength > 0.001f) {
                float scale = 1.0f / normalLength;
                normal.x = normal.x * scale;
                normal.y = normal.y * scale;
                normal.z = scale * normal.z;
            }

            const float width = this->WidthAt(t);
            C3Vector offset = normal * prevWidth;
            prevWidth = width;

            C3Vector* positions = &this->mPositions.m_data[i];

            positions[0].x = positions[0].x + (offset.x + prev.x) * 0.5f;
            positions[0].y = (offset.y + prev.y) * 0.5f + positions[0].y;
            positions[0].z = (offset.z + prev.z) * 0.5f + positions[0].z;

            positions = &this->mPositions.m_data[i];

            positions[1].x = (prev.x - offset.x) * 0.5f + positions[1].x;
            positions[1].y = (prev.y - offset.y) * 0.5f + positions[1].y;
            positions[1].z = (prev.z - offset.z) * 0.5f + positions[1].z;

            offset = normal * width;
            positions = &this->mPositions.m_data[i];

            positions[2].x = (offset.x + point.x) * 0.5f;
            positions[2].y = (offset.y + point.y) * 0.5f;
            positions[2].z = (offset.z + point.z) * 0.5f;

            positions = &this->mPositions.m_data[i];

            positions[3].x = (point.x - offset.x) * 0.5f;
            positions[3].y = (point.y - offset.y) * 0.5f;
            positions[3].z = (point.z - offset.z) * 0.5f;

            prev = point;

            const C3Vector& a = this->mPositions.m_data[i];

            if (this->mBounds.b.x > a.x) {
                this->mBounds.b.x = a.x;
            }

            if (this->mBounds.b.y > a.y) {
                this->mBounds.b.y = a.y;
            }

            if (this->mBounds.b.z > a.z) {
                this->mBounds.b.z = a.z;
            }

            if (this->mBounds.t.x < a.x) {
                this->mBounds.t.x = a.x;
            }

            if (this->mBounds.t.y < a.y) {
                this->mBounds.t.y = a.y;
            }

            if (this->mBounds.t.z < a.z) {
                this->mBounds.t.z = a.z;
            }

            const C3Vector& b = this->mPositions.m_data[i + 1];

            if (this->mBounds.b.x > b.x) {
                this->mBounds.b.x = b.x;
            }

            if (this->mBounds.b.y > b.y) {
                this->mBounds.b.y = b.y;
            }

            if (this->mBounds.b.z > b.z) {
                this->mBounds.b.z = b.z;
            }

            if (this->mBounds.t.x < b.x) {
                this->mBounds.t.x = b.x;
            }

            if (this->mBounds.t.y < b.y) {
                this->mBounds.t.y = b.y;
            }

            if (this->mBounds.t.z < b.z) {
                this->mBounds.t.z = b.z;
            }

            t += step;
        }
    } else {
        C3Vector view;
        view.x = (this->mDstPos.x + this->mSrcPos.x) * 0.5f - cameraPos.x;
        view.y = (this->mDstPos.y + this->mSrcPos.y) * 0.5f - cameraPos.y;
        view.z = (this->mDstPos.z + this->mSrcPos.z) * 0.5f - cameraPos.z;

        C3Vector beam;
        beam.x = this->mDstPos.x - this->mSrcPos.x;
        beam.y = this->mDstPos.y - this->mSrcPos.y;
        beam.z = this->mDstPos.z - this->mSrcPos.z;

        C3Vector normal;
        normal.x = beam.y * view.z - beam.z * view.y;
        normal.y = beam.z * view.x - view.z * beam.x;
        normal.z = beam.x * view.y - view.x * beam.y;

        float normalLength = CMath::sqrt_(normal.z * normal.z + normal.y * normal.y + normal.x * normal.x);

        if (normalLength > 0.001f) {
            float scale = 1.0f / normalLength;
            normal.x = normal.x * scale;
            normal.y = normal.y * scale;
            normal.z = normal.z * scale;
        }

        float t = 0.0f;

        for (uint32_t i = 0; i < 2 * pointCount; i += 2) {
            C3Vector point = this->mPoints.m_data[i >> 1];

            if (wave) {
                this->ApplyWaveToPosition(point, t, length);
            }

            if (arc) {
                float envelope = 1.0f - (t - 0.5f) * (t - 0.5f) * 4.0f;
                point.x = s_arcOffset.x * envelope + point.x;
                point.y = envelope * s_arcOffset.y + point.y;
                point.z = envelope * s_arcOffset.z + point.z;
            }

            const C3Vector offset = normal * this->WidthAt(t);
            C3Vector* positions = &this->mPositions.m_data[i];

            positions[0].x = offset.x + point.x;
            positions[0].y = offset.y + point.y;
            positions[0].z = offset.z + point.z;

            positions = &this->mPositions.m_data[i];

            positions[1].x = point.x - offset.x;
            positions[1].y = point.y - offset.y;
            positions[1].z = point.z - offset.z;

            const C3Vector& a = this->mPositions.m_data[i];

            if (this->mBounds.b.x > a.x) {
                this->mBounds.b.x = a.x;
            }

            if (this->mBounds.b.y > a.y) {
                this->mBounds.b.y = a.y;
            }

            if (this->mBounds.b.z > a.z) {
                this->mBounds.b.z = a.z;
            }

            if (this->mBounds.t.x < a.x) {
                this->mBounds.t.x = a.x;
            }

            if (this->mBounds.t.y < a.y) {
                this->mBounds.t.y = a.y;
            }

            if (this->mBounds.t.z < a.z) {
                this->mBounds.t.z = a.z;
            }

            const C3Vector& b = this->mPositions.m_data[i + 1];

            if (this->mBounds.b.x > b.x) {
                this->mBounds.b.x = b.x;
            }

            if (this->mBounds.b.y > b.y) {
                this->mBounds.b.y = b.y;
            }

            if (this->mBounds.b.z > b.z) {
                this->mBounds.b.z = b.z;
            }

            if (this->mBounds.t.x < b.x) {
                this->mBounds.t.x = b.x;
            }

            if (this->mBounds.t.y < b.y) {
                this->mBounds.t.y = b.y;
            }

            if (this->mBounds.t.z < b.z) {
                this->mBounds.t.z = b.z;
            }

            t += step;
        }
    }

    this->mPositions.m_data[1] = this->mPoints.m_data[0];
    this->mPositions.m_data[0] = this->mPositions.m_data[1];

    uint32_t vertexCount = 2 * pointCount;
    this->mPositions.m_data[vertexCount - 1] = this->mPoints.m_data[pointCount - 1];
    this->mPositions.m_data[vertexCount - 2] = this->mPositions.m_data[vertexCount - 1];

    const C3Vector& end = this->mPositions.m_data[vertexCount - 2];

    if (this->mBounds.b.x > end.x) {
        this->mBounds.b.x = end.x;
    }

    if (this->mBounds.b.y > end.y) {
        this->mBounds.b.y = end.y;
    }

    if (this->mBounds.b.z > end.z) {
        this->mBounds.b.z = end.z;
    }

    if (this->mBounds.t.x < end.x) {
        this->mBounds.t.x = end.x;
    }

    if (this->mBounds.t.y < end.y) {
        this->mBounds.t.y = end.y;
    }

    if (this->mBounds.t.z < end.z) {
        this->mBounds.t.z = end.z;
    }

    int32_t start;
    int32_t count;
    this->ApplyPulsingToVertexData(start, count);

    if (start == 0) {
        this->mFlags |= RUNTIME_FLAGS::FLAG_SOURCE_ENDPOINT;
    }

    if (start + count >= static_cast<int32_t>(this->mPositions.Count())) {
        this->mFlags |= RUNTIME_FLAGS::FLAG_DESTINATION_ENDPOINT;
    }

    if (count <= 2 || World::FrustumCull(this->mBounds)) {
        return;
    }

    this->DrawStrip(start, count, length);
}

/// Draws the part of the strip that a pulse leaves: `count` corners from `start`.
void CLightning::DrawStrip(int32_t start, int32_t count, float length) {
    CGxTex* textures[SpellChainRow::MOST_TEXTURES] = {};

    for (uint32_t index = 0; index < SpellChainRow::MOST_TEXTURES; index++) {
        HTEXTURE open = this->mTextures ? this->mTextures->open[index].get() : nullptr;
        textures[index] = open ? TextureGetGxTex(open, 0, nullptr) : nullptr;

        // One that is still read would leave the others too bright.
        if (!textures[index] && (open || !index)) {
            return;
        }
    }

    CImVector emissive;

    emissive.b = this->mColor.b;
    emissive.g = this->mColor.g;
    emissive.r = this->mColor.r;
    emissive.a = 0xFF;
    g_theGxDevicePtr->RsSet(GxRs_MatEmissive, *reinterpret_cast<int32_t*>(&emissive));
    uint32_t blend = std::min(this->mRec->blendMode, static_cast<uint32_t>(GxBlends_Last - 1));

    // One that is whole, or whole but for its holes, is laid over what is behind it to be seen in part.
    if (this->mSeen < 1.0f && blend < GxBlend_Alpha) {
        blend = GxBlend_Alpha;
    }

    g_theGxDevicePtr->RsSet(GxRs_DepthWrite, blend == GxBlend_Alpha);
    g_theGxDevicePtr->RsSet(GxRs_BlendingMode, static_cast<int32_t>(blend));
    GxRsDefault(GxRs_AlphaRef);

    int32_t stage = 0;

    for (uint32_t index = 0; index < SpellChainRow::MOST_TEXTURES; index++) {
        if (!textures[index]) {
            continue;
        }

        const uint32_t flags = this->mRec->flags;
        const float along = (flags & SpellChainRow::FLAG_TEXTURE_BY_LENGTH) && this->mRec->textureLengthU[index] != 0.0f ? length / this->mRec->textureLengthU[index] : 1.0f;
        float offset = this->mTexRandom + this->mTexOffset[index];

        if ((flags & SpellChainRow::FLAG_TEXTURE_BY_LENGTH) && (flags & SpellChainRow::FLAG_TEXTURE_FROM_END)) {
            offset += along;
        }

        const float frames = !index && this->mRec->flipFramesV > 1 ? static_cast<float>(this->mRec->flipFramesV) : 1.0f;
        const float frame = !index ? static_cast<float>(this->mFrame) : 0.0f;
        const auto at = [stage](EGxRenderState first) { return static_cast<EGxRenderState>(first + stage); };
        GxXformSet(static_cast<EGxXform>(GxXform_Tex0 + stage), C44Matrix(along, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f / frames, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, -offset, frame / frames, 0.0f, 1.0f));
        g_theGxDevicePtr->RsSet(at(GxRs_Texture0), textures[index]);
        g_theGxDevicePtr->RsSet(at(GxRs_ColorOp0), GxTexOp_Mod);
        g_theGxDevicePtr->RsSet(at(GxRs_AlphaOp0), GxTexOp_Mod);
        g_theGxDevicePtr->RsSet(at(GxRs_TextureShader0), 1);
        g_theGxDevicePtr->RsSet(at(GxRs_TextureCoord0), 0);
        stage++;
    }

    for (; stage < static_cast<int32_t>(SpellChainRow::MOST_TEXTURES); stage++) {
        g_theGxDevicePtr->RsSet(static_cast<EGxRenderState>(GxRs_Texture0 + stage), nullptr);
    }

    static C3Vector s_normal(0.0f, 0.0f, 1.0f);

    GxPrimLockVertexPtrs(this->mPositions.Count(), this->mPositions.m_data, sizeof(C3Vector), &s_normal, 0, this->mColors.m_data, sizeof(CImVector), nullptr, 0, this->mTexCoords.m_data, sizeof(C2Vector), nullptr, 0);
    GxDrawLockedElements(GxPrim_TriangleStrip, count, &this->mIndices.m_data[start]);
    GxPrimUnlockVertexPtrs();
}

CLightningManager::CLightningManager() = default;

CLightningManager::~CLightningManager() {
    for (uint32_t i = this->mLiveBolts.Count(); i; i--) {
        CLightning* bolt = reinterpret_cast<CLightning*>(reinterpret_cast<uintptr_t>(this->mLiveBolts.m_data[i - 1]) & ~NOTUSEDFLAG);

        if (bolt) {
            delete bolt;
        }
    }
}

inline void CLightningManager::SetCoordUpdate(uint32_t boltId, void (*coordUpdate)(void*, uint32_t, C3Vector*, C3Vector*), void* param) {
    STORM_ASSERT(BADBOLT != boltId && boltId < mLiveBolts.Count());
    STORM_ASSERT(0 == (NOTUSEDFLAG & (uintptr_t)mLiveBolts[boltId]));

    CLightning* bolt = this->mLiveBolts.m_data[boltId];
    bolt->mCoordUpdateData.callback = coordUpdate;
    bolt->mCoordUpdateData.context = param;
}

uint32_t CLightningManager::Add(void (*coordUpdate)(void*, uint32_t, C3Vector*, C3Vector*), void* param, const SpellChainRow* chainEffects) {
    uint32_t index;

    if (this->mFreeList.Count()) {
        index = *this->mFreeList.Top();
        this->mLiveBolts.m_data[index] = reinterpret_cast<CLightning*>(reinterpret_cast<uintptr_t>(this->mLiveBolts.m_data[index]) & ~NOTUSEDFLAG);
        this->mFreeList.SetCount(this->mFreeList.Count() - 1);
        this->mLiveBolts.m_data[index]->Init(chainEffects);
    } else {
        index = this->mLiveBolts.Count();
        CLightning* bolt = new (__FILE__, __LINE__) CLightning();
        this->mLiveBolts.New(bolt);
        this->mLiveBolts.m_data[index]->Init(chainEffects);
    }

    this->SetCoordUpdate(index, coordUpdate, param);

    return index;
}

void CLightningManager::Render(const C3Vector& cameraPos) {
    g_theGxDevicePtr->XformPush(GxXform_World);

    for (int32_t stage = 0; stage < static_cast<int32_t>(SpellChainRow::MOST_TEXTURES); stage++) {
        g_theGxDevicePtr->XformPush(static_cast<EGxXform>(GxXform_Tex0 + stage));
    }

    C3Vector move(-cameraPos.x, -cameraPos.y, -cameraPos.z);
    GxXformTranslate(GxXform_World, move);

    g_theGxDevicePtr->RsPush();
    g_theGxDevicePtr->RsSet(GxRs_MatDiffuse, static_cast<int32_t>(0xFF000000));
    g_theGxDevicePtr->RsSet(GxRs_Culling, 0);
    g_theGxDevicePtr->RsSet(GxRs_Fog, 0);
    g_theGxDevicePtr->RsSet(GxRs_ColorWrite, 15);

    for (int32_t layer = 0; layer < 4; layer++) {
        for (uint32_t i = this->mLiveBolts.Count(); i;) {
            i--;

            CLightning* bolt = this->mLiveBolts.m_data[i];

            if (reinterpret_cast<uintptr_t>(bolt) & NOTUSEDFLAG) {
                continue;
            }

            if (bolt->mRec && bolt->mRec->renderLayer == static_cast<uint32_t>(layer)) {
                bolt->Render(i, cameraPos);
            }
        }
    }

    g_theGxDevicePtr->RsPop();

    GxXformPop(GxXform_World);

    for (int32_t stage = 0; stage < static_cast<int32_t>(SpellChainRow::MOST_TEXTURES); stage++) {
        GxXformPop(static_cast<EGxXform>(GxXform_Tex0 + stage));
    }
}

void CLightningManager::Remove(uint32_t boltId) {
    STORM_ASSERT(BADBOLT != boltId && boltId < mLiveBolts.Count());
    STORM_ASSERT(0 == (NOTUSEDFLAG & (uintptr_t)mLiveBolts[boltId]));

    this->mLiveBolts.m_data[boltId]->SetTextures(nullptr);
    this->mLiveBolts.m_data[boltId] = reinterpret_cast<CLightning*>(reinterpret_cast<uintptr_t>(this->mLiveBolts.m_data[boltId]) | NOTUSEDFLAG);
    this->mFreeList.Add(1, &boltId);
}

void CLightning::UpdateJointCount(float length, float radius) {
    int32_t count = 1;

    if (this->mRec->flags & SpellChainRow::FLAG_FIXED_JOINT_COUNT) {
        count = static_cast<int32_t>(std::min(this->mRec->jointCount, 1000u));
    } else if (this->mRec->segmentLength > 0.0f) {
        count = static_cast<int32_t>(std::min(length / this->mRec->segmentLength, 1000.0f)) + 2;
    }

    count++;

    if (count > 1000) {
        count = 1000;
    } else if (count < 2) {
        count = 2;
    }

    int32_t oldCount;

    if (this->mFlags & RUNTIME_FLAGS::FLAG_JOINTS_INITIALIZED) {
        oldCount = this->mJoints.Count();
    } else {
        oldCount = 0;
    }

    this->mJoints.SetCount(count);
    this->mPoints.SetCount(count);

    for (int32_t i = oldCount; i < count; i++) {
        this->RandomizeJoint(this->mJoints.m_data[i], radius);
        *reinterpret_cast<int32_t*>(&this->mJoints.m_data[i].m_smoothPos.x) = -1;
    }

    this->mFlags |= RUNTIME_FLAGS::FLAG_JOINTS_INITIALIZED;
}

void CLightning::RunTextures(float elapsed) {
    for (uint32_t index = 0; index < SpellChainRow::MOST_TEXTURES; index++) {
        const float speed = this->mRec->textureSpeedU[index];
        this->mTexOffset[index] = speed != 0.0f ? fmodf(speed * elapsed + this->mTexOffset[index], 1.0f) : 0.0f;
    }

    if (this->mRec->flipFramesV < 2 || this->mRec->timePerFlipFrame <= 0.0f) {
        return;
    }

    this->mFrameTimer -= elapsed;

    // A frame may be longer than several of the texture, never than a whole turn of them.
    for (uint32_t step = 0; this->mFrameTimer <= 0.0f && step < this->mRec->flipFramesV; step++) {
        this->mFrame = (this->mFrame + 1) % this->mRec->flipFramesV;
        this->mFrameTimer += std::max(this->mRec->timePerFlipFrame + CRandom::sfloat_(s_rndSeed) * this->mRec->variancePerFlipFrame, 0.001f);
    }

    this->mFrameTimer = std::max(this->mFrameTimer, 0.0f);
}

void CLightning::Update(float elapsed) {
    if (!(this->mFlags & RUNTIME_FLAGS::FLAG_VISIBLE)) {
        return;
    }

    this->mFlickerTimer -= elapsed;

    if (this->mFlags & RUNTIME_FLAGS::FLAG_FLICKER_OFF) {
        if (this->mFlickerTimer > 0.0f) {
            return;
        }

        this->Reset();
    } else if ((this->mRec->flags & SpellChainRow::FLAG_FLICKER) && this->mFlickerTimer <= 0.0f) {
        this->mFlickerTimer = RandomFloat(this->mRec->minFlickerOff, this->mRec->maxFlickerOff);
        this->mFlags |= RUNTIME_FLAGS::FLAG_FLICKER_OFF;
    }

    const SpellChainRow* chainEffects = this->mRec;

    this->RunTextures(elapsed);

    float dx = this->mDstPos.x - this->mSrcPos.x;
    float dy = this->mDstPos.y - this->mSrcPos.y;
    float dz = this->mDstPos.z - this->mSrcPos.z;
    float length = CMath::sqrt_(dz * dz + dy * dy + dx * dx);

    if (length > 10000.0f) {
        length = 10000.0f;
    }

    float radius = chainEffects->noiseScale * length + chainEffects->jointOffsetRadius;
    this->UpdateJointCount(length, radius);

    uint32_t vertexCount = 2 * this->mJoints.Count();
    float texStep = 1.0f / static_cast<float>(vertexCount - 2);

    if (vertexCount != this->mTexCoords.Count()) {
        this->mPositions.SetCount(vertexCount);
        this->mTexCoords.SetCount(vertexCount);
        this->mColors.SetCount(vertexCount);
        this->mIndices.SetCount(vertexCount);

        for (uint32_t i = 0; i < vertexCount; i += 2) {
            float u = static_cast<float>(i) * texStep;
            this->mTexCoords.m_data[i].x = u;
            this->mTexCoords.m_data[i].y = 0.0f;
            this->mTexCoords.m_data[i + 1].x = u;
            this->mTexCoords.m_data[i + 1].y = 1.0f;
            this->mColors.m_data[i] = this->mColor;
            this->mColors.m_data[i + 1] = this->mColor;
            this->mIndices.m_data[i] = i;
            this->mIndices.m_data[i + 1] = i + 1;
        }

        this->mTexCoords.m_data[1].x = 0.0f;
        this->mTexCoords.m_data[1].y = 0.5f;
        this->mTexCoords.m_data[0].x = 0.0f;
        this->mTexCoords.m_data[0].y = 0.5f;
        this->mTexCoords.m_data[vertexCount - 1].x = 1.0f;
        this->mTexCoords.m_data[vertexCount - 1].y = 0.5f;
        this->mTexCoords.m_data[vertexCount - 2].x = 1.0f;
        this->mTexCoords.m_data[vertexCount - 2].y = 0.5f;
    }

    int32_t jointCount = this->mJoints.Count();

    for (int32_t i = 1; i < jointCount; i++) {
        LightningJoint& joint = this->mJoints.m_data[i];
        joint.m_jumpTimer -= elapsed;

        if ((this->mRec->flags & SpellChainRow::FLAG_JOINT_JUMP) && joint.m_jumpTimer < 0.0f) {
            this->RandomizeJoint(joint, radius);
        } else {
            joint.m_pos.x = joint.m_velocity.x * elapsed + joint.m_pos.x;
            joint.m_pos.y = joint.m_velocity.y * elapsed + joint.m_pos.y;
            joint.m_pos.z = joint.m_velocity.z * elapsed + joint.m_pos.z;
        }
    }

    chainEffects = this->mRec;
    this->mWaveAngle = this->mWaveSpin * elapsed + this->mWaveAngle;
    this->mWavePhase = this->mWavePhase - chainEffects->waveSpeed * elapsed;
    this->mArcAngle = this->mArcSpin * elapsed + this->mArcAngle;

    if (!(chainEffects->flags & SpellChainRow::FLAG_PULSE)) {
        return;
    }

    this->mPulsePos = chainEffects->pulseSpeed * elapsed + this->mPulsePos;

    if (!(this->mFlags & RUNTIME_FLAGS::FLAG_INITIAL_PULSE_WRAP) && !(chainEffects->flags & SpellChainRow::FLAG_LOOP_PULSE)) {
        return;
    }

    float pulseLength = chainEffects->pulseFadeLength + chainEffects->pulseFadeLength + chainEffects->pulseLength;

    if (this->mPulsePos - pulseLength >= length) {
        this->Reset();
        this->mFlags &= ~RUNTIME_FLAGS::FLAG_INITIAL_PULSE_WRAP;
    } else if (this->mPulsePos < 0.0f) {
        this->Reset();
        this->mFlags &= ~RUNTIME_FLAGS::FLAG_INITIAL_PULSE_WRAP;
        this->mPulsePos = pulseLength + length;
    }
}

void CLightningManager::Update(float elapsed) {
    for (uint32_t i = this->mLiveBolts.Count(); i;) {
        i--;

        if (!(reinterpret_cast<uintptr_t>(this->mLiveBolts.m_data[i]) & NOTUSEDFLAG)) {
            this->mLiveBolts.m_data[i]->Update(elapsed);
        }
    }
}
