#pragma once

#include <cstddef>
#include <cstdint>
#include "engine/services/Types.h"

class CM2Model;
struct GroundEffectDoodadRow;

// GroundEffectDoodadRow::flags, named from the detail doodad build code.
enum GROUND_EFFECT_DOODAD_FLAGS : int32_t {
    // Orients each instance to the terrain normal (GroundEffectDoodad: bones, stones and leaves).
    GROUND_EFFECT_DOODAD_ALIGN_TO_TERRAIN = 0x1,
    // Uses white instead of the chunk vertex shading; no 3.3.5 record sets it.
    GROUND_EFFECT_DOODAD_NO_VERTEX_SHADING = 0x2,
};

class CDetailDoodadData {
    public:
    const GroundEffectDoodadRow* groundEffectDoodad;
    CM2Model* model;
    HTEXTURE texture;
    /// Once its file could not be opened: when it is asked for again.
    uint32_t askedAgain;
    bool isAbsent;

    /// How long a file that could not be opened is left alone, in milliseconds. It may still be on its way to this computer.
    static constexpr uint32_t ASKED_AGAIN_AFTER = 3000;

    int32_t Load();

    private:
    void CheckGeometry();
    static void ModelLoadedCallback(CM2Model* model, void* arg);
};
