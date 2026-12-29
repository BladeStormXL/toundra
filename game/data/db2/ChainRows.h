#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include "engine/formats/tables/NewerRows.h"
#include "engine/formats/tables/StockRows.h"
#include "engine/formats/tables/TableFiles.h"

/** The rows of what is drawn from one point to another: a chain, and the beam of a newer kit, which draws a chain. */

/**
 * The look and the movement of a chain. A row is filled from the 3.3.5 file (.dbc) or from the newer one (.db2), each from
 * its own columns; a member the file has no column for keeps the value given here.
 */
struct SpellChainRow {
    static constexpr Formats::TableFiles FILES = { .stock = "SpellChainEffects", .newer = "SpellChainEffects", .layout = 0x4B046A55 };

    static constexpr uint32_t MOST_TEXTURES = 3;
    static constexpr uint32_t MOST_NEXT = 11;

    enum Flags : uint32_t {
        FLAG_FIXED_JOINT_COUNT = 0x1,
        FLAG_HIERARCHICAL_POINTS = 0x2,
        FLAG_JOINT_JUMP = 0x4,
        FLAG_HELICAL_WAVE = 0x8,
        FLAG_FLICKER = 0x10,
        FLAG_PULSE = 0x20,
        FLAG_LOOP_PULSE = 0x40,
        FLAG_FLAT = 0x80,
        FLAG_TEXTURE_BY_LENGTH = 0x100,
        FLAG_TEXTURE_FROM_END = 0x200,
        FLAG_FIXED_WAVE_PHASE = 0x400,
    };

    uint32_t id = 0;
    float segmentLength = 0.0f;
    float noiseScale = 0.0f;
    /// How long a chain that is not held shows, and how long it waits, in milliseconds.
    uint32_t duration = 0;
    uint32_t delay = 0;
    /// The texture of a row of the 3.3.5 file; one of the newer file names textureFile.
    const char* texture = "";
    uint32_t flags = 0;
    uint32_t jointCount = 0;
    float jointOffsetRadius = 0.0f;
    uint32_t jointsPerMinorJoint = 0;
    uint32_t minorJointsPerMajorJoint = 0;
    float minorJointScale = 0.0f;
    float majorJointScale = 0.0f;
    float jointMoveSpeed = 0.0f;
    float jointSmoothness = 0.0f;
    float minJointJumpTime = 0.0f;
    float maxJointJumpTime = 0.0f;
    float waveHeight = 0.0f;
    float waveFrequency = 0.0f;
    float waveSpeed = 0.0f;
    float minWaveAngle = 0.0f;
    float maxWaveAngle = 0.0f;
    float minWaveSpin = 0.0f;
    float maxWaveSpin = 0.0f;
    float arcHeight = 0.0f;
    float minArcAngle = 0.0f;
    float maxArcAngle = 0.0f;
    float minArcSpin = 0.0f;
    float maxArcSpin = 0.0f;
    /// Milliseconds between the chain to one target and the chain to the next.
    float delayBetween = 0.0f;
    float minFlickerOn = 0.0f;
    float maxFlickerOn = 0.0f;
    float minFlickerOff = 0.0f;
    float maxFlickerOff = 0.0f;
    float pulseSpeed = 0.0f;
    float pulseLength = 0.0f;
    float pulseFadeLength = 0.0f;
    uint32_t alpha = 0;
    uint32_t red = 0;
    uint32_t green = 0;
    uint32_t blue = 0;
    uint32_t blendMode = 0;
    /// Of the 3.3.5 file: the chains that show with this one, as text of four letters each. The newer file has `next`.
    const char* combo = "";
    uint32_t renderLayer = 0;
    float wavePhase = 0.0f;
    /// How long each frame of the texture shows, in seconds, and how much that varies.
    float timePerFlipFrame = 0.0f;
    float variancePerFlipFrame = 0.0f;
    /// The file of the model whose emitters throw particles along the chain.
    uint32_t particleModelFile = 0;
    float startWidth = 0.0f;
    float endWidth = -1.0f; ///< below 0: as at the start
    /// A Curve row: a share of the width, from the start of the chain to its end.
    uint32_t widthCurveId = 0;
    /// The frames of the first texture, side by side and one above the other; 0: it has one.
    uint32_t flipFramesU = 0;
    uint32_t flipFramesV = 0;
    uint32_t soundKitId = 0;
    float particleScale = 0.0f;
    float particleRate = 0.0f;
    /// The chains that show with this one: SpellChainRow rows.
    uint32_t next[MOST_NEXT] = {};
    /// Of each texture: how fast it runs along the chain (U), in textures a second, and how long one is, in yards, for a chain
    /// with FLAG_TEXTURE_BY_LENGTH. The same across the chain (V) is not used: one texture lies across it, and stays.
    float textureSpeedU[MOST_TEXTURES] = {};
    float textureSpeedV[MOST_TEXTURES] = {};
    float textureLengthU[MOST_TEXTURES] = {};
    float textureLengthV[MOST_TEXTURES] = {};
    uint32_t textureFile[MOST_TEXTURES] = {};

    static consteval auto StockColumns() {
        using Formats::Byte;
        return Formats::StockList(
            Formats::Id(&SpellChainRow::id),
            &SpellChainRow::segmentLength,
            &SpellChainRow::startWidth,
            &SpellChainRow::noiseScale,
            Formats::FirstOf<1>(&SpellChainRow::textureSpeedU),
            &SpellChainRow::duration,
            &SpellChainRow::delay,
            &SpellChainRow::texture,
            &SpellChainRow::flags,
            &SpellChainRow::jointCount,
            &SpellChainRow::jointOffsetRadius,
            &SpellChainRow::jointsPerMinorJoint,
            &SpellChainRow::minorJointsPerMajorJoint,
            &SpellChainRow::minorJointScale,
            &SpellChainRow::majorJointScale,
            &SpellChainRow::jointMoveSpeed,
            &SpellChainRow::jointSmoothness,
            &SpellChainRow::minJointJumpTime,
            &SpellChainRow::maxJointJumpTime,
            &SpellChainRow::waveHeight,
            &SpellChainRow::waveFrequency,
            &SpellChainRow::waveSpeed,
            &SpellChainRow::minWaveAngle,
            &SpellChainRow::maxWaveAngle,
            &SpellChainRow::minWaveSpin,
            &SpellChainRow::maxWaveSpin,
            &SpellChainRow::arcHeight,
            &SpellChainRow::minArcAngle,
            &SpellChainRow::maxArcAngle,
            &SpellChainRow::minArcSpin,
            &SpellChainRow::maxArcSpin,
            &SpellChainRow::delayBetween,
            &SpellChainRow::minFlickerOn,
            &SpellChainRow::maxFlickerOn,
            &SpellChainRow::minFlickerOff,
            &SpellChainRow::maxFlickerOff,
            &SpellChainRow::pulseSpeed,
            &SpellChainRow::pulseLength,
            &SpellChainRow::pulseFadeLength,
            Byte(&SpellChainRow::alpha),
            Byte(&SpellChainRow::red),
            Byte(&SpellChainRow::green),
            Byte(&SpellChainRow::blue),
            Byte(&SpellChainRow::blendMode),
            &SpellChainRow::combo,
            &SpellChainRow::renderLayer,
            Formats::FirstOf<1>(&SpellChainRow::textureLengthU),
            &SpellChainRow::wavePhase);
    }

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { offsetof(SpellChainRow, id), Formats::COLUMN_ID, 1, U32 },
            { offsetof(SpellChainRow, segmentLength), 0, 1, F32 },
            { offsetof(SpellChainRow, noiseScale), 1, 1, F32 },
            { offsetof(SpellChainRow, duration), 3, 1, U32 },
            { offsetof(SpellChainRow, delay), 4, 1, U32, 16 },
            { offsetof(SpellChainRow, flags), 5, 1, U32 },
            { offsetof(SpellChainRow, jointCount), 6, 1, U32, 16 },
            { offsetof(SpellChainRow, jointOffsetRadius), 7, 1, F32 },
            { offsetof(SpellChainRow, jointsPerMinorJoint), 8, 1, U32, 8 },
            { offsetof(SpellChainRow, minorJointsPerMajorJoint), 9, 1, U32, 8 },
            { offsetof(SpellChainRow, minorJointScale), 10, 1, F32 },
            { offsetof(SpellChainRow, majorJointScale), 11, 1, F32 },
            { offsetof(SpellChainRow, jointMoveSpeed), 12, 1, F32 },
            { offsetof(SpellChainRow, jointSmoothness), 13, 1, F32 },
            { offsetof(SpellChainRow, minJointJumpTime), 14, 1, F32 },
            { offsetof(SpellChainRow, maxJointJumpTime), 15, 1, F32 },
            { offsetof(SpellChainRow, waveHeight), 16, 1, F32 },
            { offsetof(SpellChainRow, waveFrequency), 17, 1, F32 },
            { offsetof(SpellChainRow, waveSpeed), 18, 1, F32 },
            { offsetof(SpellChainRow, minWaveAngle), 19, 1, F32 },
            { offsetof(SpellChainRow, maxWaveAngle), 20, 1, F32 },
            { offsetof(SpellChainRow, minWaveSpin), 21, 1, F32 },
            { offsetof(SpellChainRow, maxWaveSpin), 22, 1, F32 },
            { offsetof(SpellChainRow, arcHeight), 23, 1, F32 },
            { offsetof(SpellChainRow, minArcAngle), 24, 1, F32 },
            { offsetof(SpellChainRow, maxArcAngle), 25, 1, F32 },
            { offsetof(SpellChainRow, minArcSpin), 26, 1, F32 },
            { offsetof(SpellChainRow, maxArcSpin), 27, 1, F32 },
            { offsetof(SpellChainRow, delayBetween), 28, 1, F32 },
            { offsetof(SpellChainRow, minFlickerOn), 29, 1, F32 },
            { offsetof(SpellChainRow, maxFlickerOn), 30, 1, F32 },
            { offsetof(SpellChainRow, minFlickerOff), 31, 1, F32 },
            { offsetof(SpellChainRow, maxFlickerOff), 32, 1, F32 },
            { offsetof(SpellChainRow, pulseSpeed), 33, 1, F32 },
            { offsetof(SpellChainRow, pulseLength), 34, 1, F32 },
            { offsetof(SpellChainRow, pulseFadeLength), 35, 1, F32 },
            { offsetof(SpellChainRow, alpha), 36, 1, U32, 8 },
            { offsetof(SpellChainRow, red), 37, 1, U32, 8 },
            { offsetof(SpellChainRow, green), 38, 1, U32, 8 },
            { offsetof(SpellChainRow, blue), 39, 1, U32, 8 },
            { offsetof(SpellChainRow, blendMode), 40, 1, U32, 8 },
            { offsetof(SpellChainRow, renderLayer), 41, 1, U32, 8 },
            { offsetof(SpellChainRow, wavePhase), 42, 1, F32 },
            { offsetof(SpellChainRow, timePerFlipFrame), 43, 1, F32 },
            { offsetof(SpellChainRow, variancePerFlipFrame), 44, 1, F32 },
            { offsetof(SpellChainRow, particleModelFile), 45, 1, U32 },
            { offsetof(SpellChainRow, startWidth), 46, 1, F32 },
            { offsetof(SpellChainRow, endWidth), 47, 1, F32 },
            { offsetof(SpellChainRow, widthCurveId), 48, 1, U32 },
            { offsetof(SpellChainRow, flipFramesU), 49, 1, U32, 8 },
            { offsetof(SpellChainRow, flipFramesV), 50, 1, U32, 8 },
            { offsetof(SpellChainRow, soundKitId), 51, 1, U32 },
            { offsetof(SpellChainRow, particleScale), 52, 1, F32 },
            { offsetof(SpellChainRow, particleRate), 53, 1, F32 },
            { offsetof(SpellChainRow, next), 55, MOST_NEXT, U32, 16 },
            { offsetof(SpellChainRow, textureSpeedU), 56, MOST_TEXTURES, F32 },
            { offsetof(SpellChainRow, textureSpeedV), 57, MOST_TEXTURES, F32 },
            { offsetof(SpellChainRow, textureLengthU), 58, MOST_TEXTURES, F32 },
            { offsetof(SpellChainRow, textureLengthV), 59, MOST_TEXTURES, F32 },
            { offsetof(SpellChainRow, textureFile), 60, MOST_TEXTURES, U32 },
        };
        return COLUMNS;
    }
};

/** The beam of a newer kit: a chain with ends of its own. */
struct BeamEffectRow {
    static constexpr Formats::TableFiles FILES = { .newer = "BeamEffect", .layout = 0x26B15341, .with = "SpellVisual" };

    enum Flags : uint32_t {
        FLAG_LASTS = 0x1,           ///< until its event ends, else as long as its chain says
        FLAG_ALL_FROM_SOURCE = 0x2, ///< each target has its own from the source, else they follow one another
    };

    uint32_t id = 0;
    /// A SpellChainRow.
    uint32_t chainId = 0;
    /// How far from the source it starts, and how long it is when that is not the distance.
    float sourceMinDistance = 0.0f;
    float fixedLength = 0.0f;
    uint32_t flags = 0;
    /// TransformMatrixRow rows: where each end is from its attachment.
    uint32_t sourceMatrixId = 0;
    uint32_t destinationMatrixId = 0;
    /// -1: none.
    int32_t sourceAttachment = 0;
    int32_t destinationAttachment = 0;
    /// PositionerRow rows.
    uint32_t sourcePositionerId = 0;
    uint32_t destinationPositionerId = 0;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { offsetof(BeamEffectRow, id), Formats::COLUMN_ID, 1, U32 },
            { offsetof(BeamEffectRow, chainId), 0, 1, U32 },
            { offsetof(BeamEffectRow, sourceMinDistance), 1, 1, F32 },
            { offsetof(BeamEffectRow, fixedLength), 2, 1, F32 },
            { offsetof(BeamEffectRow, flags), 3, 1, U32 },
            { offsetof(BeamEffectRow, sourceMatrixId), 4, 1, U32 },
            { offsetof(BeamEffectRow, destinationMatrixId), 5, 1, U32 },
            { offsetof(BeamEffectRow, sourceAttachment), 6, 1, I32, 8 },
            { offsetof(BeamEffectRow, destinationAttachment), 7, 1, I32, 8 },
            { offsetof(BeamEffectRow, sourcePositionerId), 8, 1, U32 },
            { offsetof(BeamEffectRow, destinationPositionerId), 9, 1, U32 },
        };
        return COLUMNS;
    }
};

/** A place from another: a way, a turn and a size. */
struct TransformMatrixRow {
    static constexpr Formats::TableFiles FILES = { .newer = "TransformMatrix", .layout = 0x45999148, .with = "SpellVisual" };

    uint32_t id = 0;
    float position[3] = {};
    float yaw = 0.0f;
    float pitch = 0.0f;
    float roll = 0.0f;
    float scale = 1.0f;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { offsetof(TransformMatrixRow, id), Formats::COLUMN_ID, 1, U32 },
            { offsetof(TransformMatrixRow, position), 0, 3, F32 },
            { offsetof(TransformMatrixRow, yaw), 1, 1, F32 },
            { offsetof(TransformMatrixRow, pitch), 2, 1, F32 },
            { offsetof(TransformMatrixRow, roll), 3, 1, F32 },
            { offsetof(TransformMatrixRow, scale), 4, 1, F32 },
        };
        return COLUMNS;
    }
};
