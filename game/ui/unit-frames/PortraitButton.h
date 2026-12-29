#pragma once

#include <cstddef>
#include <cstdint>
#include "engine/blizzard-core/files/FileKey.h"
#include "engine/storm/stpl.h"
#include "game/entities/objects/Object_C.h"
#include "engine/math/CImVector.h"
#include "engine/services/Types.h"

class CGPartyPetState;
class Unit;
class CSimpleTexture;

struct PORTRAITCACHE {
    uint8_t m_dirty;
    /// How often in a row it was drawn without all that the programs of the player's files will draw of it.
    uint8_t m_lateDraws;
    uint8_t m_pad[2];
    /// CM2Model::LackedLevels of the unit when it was drawn, and TextureLevelsReturns then.
    uint32_t m_lacked;
    uint32_t m_returns;
    HTEXTURE m_texture;
    TSGrowableArray<CImVector> m_texels;
    PORTRAITCACHE* m_prev;
    PORTRAITCACHE* m_next;

    PORTRAITCACHE();
    ~PORTRAITCACHE();
};

struct PLAYERPORTRAIT : public TSHashObject<PLAYERPORTRAIT, CHashKeyGUID> {
    PORTRAITCACHE cache;
};

struct ITEMPORTRAIT : public TSHashObject<ITEMPORTRAIT, HASHKEY_STR> {
    HTEXTURE texture;
    TSGrowableArray<CImVector> texels;

    ~ITEMPORTRAIT();
};

struct DIRTYFACE : public TSLinkedNode<DIRTYFACE> {
    WOWGUID m_guid;
    uint32_t m_flags;
};

struct UNITPORTRAIT : public TSHashObject<UNITPORTRAIT, HASHKEY_NONE> {
    PORTRAITCACHE cache;
};

int32_t RTAlphaSupported();
void __fastcall UpdateAllPortraits();

void PortraitInitialize();
void PortraitShutdown();
void UpdatePendingPortraits();
/**
 * Shows a picture of 64 pixels a side, cut round.
 *
 * @param file    without its extension when it is a name
 * @return        false: there is no such picture
 */
bool SetPortraitTexture(CSimpleTexture* texture, FileKey file);
void SetPortraitTexture(CSimpleTexture* texture, uint32_t race, uint32_t sex, WOWGUID guid);
void SetPortraitTexture(CSimpleTexture* texture, uint32_t displayId, CGPartyPetState* petState);
void RenderPortraitTexture(CSimpleTexture* texture, Unit unit);

int32_t ReadyModelForUI(Unit unit, uint32_t flags);

extern const char* s_sexNames[3];
