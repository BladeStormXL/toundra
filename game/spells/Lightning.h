#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>
#include "engine/graphics/particles/LightningCoordUpdateData.h"
#include "engine/storm/stpl.h"
#include "engine/math/C2Vector.h"
#include "engine/math/C3Vector.h"
#include "engine/math/geometry/CAaBox.h"
#include "engine/math/CImVector.h"
#include "game/data/db2/ChainRows.h"
#include "game/data/db2/Curves.h"
#include "engine/services/Types.h"


struct LightningJoint {
    C3Vector m_pos;
    C3Vector m_smoothPos;
    C3Vector m_velocity;
    float m_jumpTimer;
};

/**
 * The textures a chain is drawn with, multiplied with one another. They are open for as long as someone shares them:
 * the chain that waits for its moment and the bolts it draws.
 */
struct ChainTextures {
    /// Null where the row names none.
    std::array<std::shared_ptr<HTEXTURE__>, SpellChainRow::MOST_TEXTURES> open;

    /// The textures of the row, or nothing when the data lacks the first of them: the chain then does not show.
    static std::shared_ptr<const ChainTextures> Of(const SpellChainRow& row);
};

class CLightning {
    public:
    enum RUNTIME_FLAGS : int32_t {
        FLAG_NONE = 0,
        FLAG_JOINTS_INITIALIZED = 0x1,
        FLAG_VISIBLE = 0x2,
        FLAG_FLICKER_OFF = 0x4,
        FLAG_INITIAL_PULSE_WRAP = 0x8,
        FLAG_SOURCE_ENDPOINT = 0x10,
        FLAG_DESTINATION_ENDPOINT = 0x20,
        FLAG_RESET_MASK = 0x5,
        FLAG_ENDPOINT_MASK = 0x30,
    };

    /// The chain and those that show with it, itself first. Nothing when the table lacks it.
    static std::vector<const SpellChainRow*> ChainsOf(uint32_t chainId);

    private:
    friend class CLightningManager; // (inferred)

    C3Vector mSrcPos;
    C3Vector mDstPos;
    CImVector mColor;
    /// How much of it is seen: SetSeen.
    float mSeen;
    const SpellChainRow* mRec;
    /// The curve of its width, none when the row names none that can be followed.
    Curves::Points mWidthCurve;
    TSFixedArray<LightningJoint> mJoints;
    TSFixedArray<C3Vector> mPoints;
    TSFixedArray<C3Vector> mPositions;
    TSFixedArray<C2Vector> mTexCoords;
    TSFixedArray<CImVector> mColors;
    TSFixedArray<uint16_t> mIndices;
    CAaBox mBounds;
    /// How far each texture ran along the chain, in textures.
    float mTexOffset[SpellChainRow::MOST_TEXTURES];
    /// The frame of the first texture that shows, and how long it still does, in seconds.
    uint32_t mFrame;
    float mFrameTimer;
    std::shared_ptr<const ChainTextures> mTextures;
    LightningCoordUpdateData mCoordUpdateData;
    uint32_t mFlags;
    float mWaveAngle;
    float mWaveSpin;
    float mWavePhase;
    float mArcAngle;
    float mArcSpin;
    float mFlickerTimer;
    float mPulsePos;
    float mTexRandom;

    CLightning();
    ~CLightning();
    void ApplyPulsingToVertexData(int32_t& start, int32_t& count);
    void ApplyWaveToPosition(C3Vector& position, float t, float length);
    void BuildPoint(C3Vector& point, const C3Vector& base, float t, LightningJoint& joint, float scale);
    void BuildPoints();
    void BuildPointsUsingHierarchy();
    void DrawStrip(int32_t start, int32_t count, float length);
    void Init(const SpellChainRow* chainEffects);
    void RunTextures(float elapsed);
    void PrecomputeBeamValues();
    void RandomizeJoint(LightningJoint& joint, float radius);
    void Reset();
    void UpdateJointCount(float length, float radius);
    float WidthAt(float share) const;

    public:
    uint32_t GetFlags() const { return this->mFlags; } // (inferred)
    void SetDstPos(const C3Vector& pos);
    void SetSrcPos(const C3Vector& pos);
    void SetTextures(std::shared_ptr<const ChainTextures> textures);
    /// Shows a part of it, from 0 to 1, until it is given another row. One that multiplies what is behind it has nothing to take from.
    void SetSeen(float seen);
    void Render(uint32_t boltId, const C3Vector& cameraPos);
    void Update(float elapsed);
};

class CLightningManager {
    public:
    enum : uint32_t {
        BADBOLT = 0xFFFFFFFF,
    };

    CLightningManager();
    ~CLightningManager();
    uint32_t Add(void (*coordUpdate)(void*, uint32_t, C3Vector*, C3Vector*), void* param, const SpellChainRow* chainEffects);
    CLightning* GetTempPtr(uint32_t index);
    void Move(uint32_t boltId, C3Vector* src, C3Vector* dst);
    void Remove(uint32_t boltId);
    void Render(const C3Vector& cameraPos);
    void SetBoltVisible(uint32_t index, bool visible);
    void Update(float elapsed);

    private:
    static constexpr uintptr_t NOTUSEDFLAG = 1;

    TSGrowableArray<CLightning*> mLiveBolts;
    TSGrowableArray<uint32_t> mFreeList;

    public:
    void SetCoordUpdate(uint32_t boltId, void (*coordUpdate)(void*, uint32_t, C3Vector*, C3Vector*), void* param); // (inferred)
};
