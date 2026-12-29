#pragma once

#include <cstddef>
#include <cstdint>
#include "engine/graphics/device/Types.h"

struct CGxTexFlags {
    uint32_t m_filter : 3;
    uint32_t m_wrapU : 1;
    uint32_t m_wrapV : 1;
    uint32_t m_forceMipTracking : 1;
    uint32_t m_generateMipMaps : 1;
    uint32_t m_renderTarget : 1;
    uint32_t m_bit8 : 1;
    uint32_t m_maxAnisotropy : 5;
    uint32_t m_bit14 : 1;
    uint32_t m_bit15 : 1;
    /// Sampled as textureFilteringMode says, now and after each change of it. Then m_filter says no more than that its levels are read.
    uint32_t m_isWorldFiltered : 1;
    uint32_t m_unk17 : 14;
    uint32_t m_bit31 : 1;

    bool operator!=(const CGxTexFlags& flags) const;
    bool operator==(const CGxTexFlags& flags) const;
    CGxTexFlags(EGxTexFilter filter = GxTex_Linear, uint32_t wrapU = 0, uint32_t wrapV = 0, uint32_t forceMipTracking = 0, uint32_t generateMipMaps = 0, uint32_t renderTarget = 0, uint32_t maxAnisotropy = 1, uint32_t bit8 = 0, uint32_t bit14 = 0, uint32_t bit15 = 0);
};
