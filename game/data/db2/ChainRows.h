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
    static constexpr Formats::TableFiles FILES = { .stock = "SpellChainEffects", .newer = "SpellChainEffects", .with = "SpellVisual", .neededBy = "SpellVisual" };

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
            { "ID", offsetof(SpellChainRow, id), 1, U32 },
            { "AvgSegLen", offsetof(SpellChainRow, segmentLength), 1, F32 },
            { "NoiseScale", offsetof(SpellChainRow, noiseScale), 1, F32 },
            { "SegDuration", offsetof(SpellChainRow, duration), 1, U32 },
            { "SegDelay", offsetof(SpellChainRow, delay), 1, U32 },
            { "Flags", offsetof(SpellChainRow, flags), 1, U32 },
            { "JointCount", offsetof(SpellChainRow, jointCount), 1, U32 },
            { "JointOffsetRadius", offsetof(SpellChainRow, jointOffsetRadius), 1, F32 },
            { "JointsPerMinorJoint", offsetof(SpellChainRow, jointsPerMinorJoint), 1, U32 },
            { "MinorJointsPerMajorJoint", offsetof(SpellChainRow, minorJointsPerMajorJoint), 1, U32 },
            { "MinorJointScale", offsetof(SpellChainRow, minorJointScale), 1, F32 },
            { "MajorJointScale", offsetof(SpellChainRow, majorJointScale), 1, F32 },
            { "JointMoveSpeed", offsetof(SpellChainRow, jointMoveSpeed), 1, F32 },
            { "JointSmoothness", offsetof(SpellChainRow, jointSmoothness), 1, F32 },
            { "MinDurationBetweenJointJumps", offsetof(SpellChainRow, minJointJumpTime), 1, F32 },
            { "MaxDurationBetweenJointJumps", offsetof(SpellChainRow, maxJointJumpTime), 1, F32 },
            { "WaveHeight", offsetof(SpellChainRow, waveHeight), 1, F32 },
            { "WaveFreq", offsetof(SpellChainRow, waveFrequency), 1, F32 },
            { "WaveSpeed", offsetof(SpellChainRow, waveSpeed), 1, F32 },
            { "MinWaveAngle", offsetof(SpellChainRow, minWaveAngle), 1, F32 },
            { "MaxWaveAngle", offsetof(SpellChainRow, maxWaveAngle), 1, F32 },
            { "MinWaveSpin", offsetof(SpellChainRow, minWaveSpin), 1, F32 },
            { "MaxWaveSpin", offsetof(SpellChainRow, maxWaveSpin), 1, F32 },
            { "ArcHeight", offsetof(SpellChainRow, arcHeight), 1, F32 },
            { "MinArcAngle", offsetof(SpellChainRow, minArcAngle), 1, F32 },
            { "MaxArcAngle", offsetof(SpellChainRow, maxArcAngle), 1, F32 },
            { "MinArcSpin", offsetof(SpellChainRow, minArcSpin), 1, F32 },
            { "MaxArcSpin", offsetof(SpellChainRow, maxArcSpin), 1, F32 },
            { "DelayBetweenEffects", offsetof(SpellChainRow, delayBetween), 1, F32 },
            { "MinFlickerOnDuration", offsetof(SpellChainRow, minFlickerOn), 1, F32 },
            { "MaxFlickerOnDuration", offsetof(SpellChainRow, maxFlickerOn), 1, F32 },
            { "MinFlickerOffDuration", offsetof(SpellChainRow, minFlickerOff), 1, F32 },
            { "MaxFlickerOffDuration", offsetof(SpellChainRow, maxFlickerOff), 1, F32 },
            { "PulseSpeed", offsetof(SpellChainRow, pulseSpeed), 1, F32 },
            { "PulseOnLength", offsetof(SpellChainRow, pulseLength), 1, F32 },
            { "PulseFadeLength", offsetof(SpellChainRow, pulseFadeLength), 1, F32 },
            { "Alpha", offsetof(SpellChainRow, alpha), 1, U32 },
            { "Red", offsetof(SpellChainRow, red), 1, U32 },
            { "Green", offsetof(SpellChainRow, green), 1, U32 },
            { "Blue", offsetof(SpellChainRow, blue), 1, U32 },
            { "BlendMode", offsetof(SpellChainRow, blendMode), 1, U32 },
            { "RenderLayer", offsetof(SpellChainRow, renderLayer), 1, U32 },
            { "WavePhase", offsetof(SpellChainRow, wavePhase), 1, F32 },
            { "TimePerFlipFrame", offsetof(SpellChainRow, timePerFlipFrame), 1, F32 },
            { "VariancePerFlipFrame", offsetof(SpellChainRow, variancePerFlipFrame), 1, F32 },
            { "TextureParticleFileDataID", offsetof(SpellChainRow, particleModelFile), 1, U32 },
            { "StartWidth", offsetof(SpellChainRow, startWidth), 1, F32 },
            { "EndWidth", offsetof(SpellChainRow, endWidth), 1, F32 },
            { "WidthScaleCurveID", offsetof(SpellChainRow, widthCurveId), 1, U32 },
            { "NumFlipFramesU", offsetof(SpellChainRow, flipFramesU), 1, U32 },
            { "NumFlipFramesV", offsetof(SpellChainRow, flipFramesV), 1, U32 },
            { "SoundKitID", offsetof(SpellChainRow, soundKitId), 1, U32 },
            { "ParticleScaleMultiplier", offsetof(SpellChainRow, particleScale), 1, F32 },
            { "ParticleEmissionRateMultiplier", offsetof(SpellChainRow, particleRate), 1, F32 },
            { "SpellChainEffectID", offsetof(SpellChainRow, next), MOST_NEXT, U32 },
            { "TextureCoordScaleU", offsetof(SpellChainRow, textureSpeedU), MOST_TEXTURES, F32 },
            { "TextureCoordScaleV", offsetof(SpellChainRow, textureSpeedV), MOST_TEXTURES, F32 },
            { "TextureRepeatLengthU", offsetof(SpellChainRow, textureLengthU), MOST_TEXTURES, F32 },
            { "TextureRepeatLengthV", offsetof(SpellChainRow, textureLengthV), MOST_TEXTURES, F32 },
            { "TextureFileDataID", offsetof(SpellChainRow, textureFile), MOST_TEXTURES, U32 },
        };
        return COLUMNS;
    }
};

/** The beam of a newer kit: a chain with ends of its own. */
struct BeamEffectRow {
    static constexpr Formats::TableFiles FILES = { .newer = "BeamEffect", .with = "SpellVisual", .neededBy = "SpellVisual" };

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
            { "ID", offsetof(BeamEffectRow, id), 1, U32 },
            { "BeamID", offsetof(BeamEffectRow, chainId), 1, U32 },
            { "SourceMinDistance", offsetof(BeamEffectRow, sourceMinDistance), 1, F32 },
            { "FixedLength", offsetof(BeamEffectRow, fixedLength), 1, F32 },
            { "Flags", offsetof(BeamEffectRow, flags), 1, U32 },
            { "SourceOffset", offsetof(BeamEffectRow, sourceMatrixId), 1, U32 },
            { "DestOffset", offsetof(BeamEffectRow, destinationMatrixId), 1, U32 },
            { "SourceAttachID", offsetof(BeamEffectRow, sourceAttachment), 1, I32 },
            { "DestAttachID", offsetof(BeamEffectRow, destinationAttachment), 1, I32 },
            { "SourcePositionerID", offsetof(BeamEffectRow, sourcePositionerId), 1, U32 },
            { "DestPositionerID", offsetof(BeamEffectRow, destinationPositionerId), 1, U32 },
        };
        return COLUMNS;
    }
};

/** A place from another: a way, a turn and a size. */
struct TransformMatrixRow {
    static constexpr Formats::TableFiles FILES = { .newer = "TransformMatrix", .with = "SpellVisual", .neededBy = "SpellVisual" };

    uint32_t id = 0;
    float position[3] = {};
    float yaw = 0.0f;
    float pitch = 0.0f;
    float roll = 0.0f;
    float scale = 1.0f;

    static std::span<const Formats::RowColumn> NewerColumns() {
        using enum Formats::ColumnKind;
        static constexpr Formats::RowColumn COLUMNS[] = {
            { "ID", offsetof(TransformMatrixRow, id), 1, U32 },
            { "Pos", offsetof(TransformMatrixRow, position), 3, F32 },
            { "Yaw", offsetof(TransformMatrixRow, yaw), 1, F32 },
            { "Pitch", offsetof(TransformMatrixRow, pitch), 1, F32 },
            { "Roll", offsetof(TransformMatrixRow, roll), 1, F32 },
            { "Scale", offsetof(TransformMatrixRow, scale), 1, F32 },
        };
        return COLUMNS;
    }
};
