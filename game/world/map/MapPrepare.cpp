#include "game/world/map/CMap.h"
#include "game/world/map/MapDefs.h"
#include <unordered_set>
#include "engine/console/IConsole.h"
#include "engine/graphics/shader-effects/ShadowCache.h"
#include "engine/blizzard-core/files/SFile2-Core.h"
#include "engine/base/Handle.h"
#include "engine/graphics/device/CGxDevice.h"
#include "engine/graphics/util/GxuLight.h"
#include "engine/models/M2Model.h"
#include "engine/storm/storm.h"
#include "engine/storm/stpl.h"
#include "engine/math/cmath.h"
#include "game/world/liquid/Liquid.h"
#include "game/world/map/CMapBaseObjLink.h"
#include "game/world/doodads/DetailDoodad.h"
#include "game/world/terrain/CMapArea.h"
#include "game/world/map/MapLoad.h"
#include "game/world/terrain/MapLowDetail.h"
#include "game/world/buildings/CMapObj.h"
#include "game/world/buildings/MapObjGroup.h"
#include "game/world/terrain/MapRenderChunk.h"
#include "game/world/map/Types.h"
#include "game/world/World.h"
#include "engine/graphics/device/Gx.h"
#include "engine/console/ConsoleVar.h"
#include "engine/graphics/device/gpu-resources/CGxShader.h"

KeptFileKey CMap::TileFile(int32_t tileX, int32_t tileY, TILE_FILE kind) {
    static const char* const PARTS[] = { "", "_tex0", "_obj0", "_obj1", "_lod", "", "_n" };

    if (CMap::s_map.filesByNumber) {
        const TerrainMap::TileFiles& files = CMap::s_map.tileFiles[tileY * TERRAIN_TILES_PER_SIDE + tileX];
        const uint32_t ids[] = { files.root, files.textures, files.objects, files.farObjects, files.coarseGround, files.farPicture, files.farNormals };

        if (!ids[kind]) {
            return {};
        }

        if (const FileKey file(ids[kind]); SFile::FileExists(file)) {
            return file;
        }
    }

    char name[260];

    if (kind == TILE_FILE_FAR_PICTURE || kind == TILE_FILE_FAR_NORMALS) {
        SStrPrintf(name, sizeof(name), "World\\MapTextures\\%s\\%s_%d_%d%s.blp", CMap::mapName, CMap::mapName, tileX, tileY, PARTS[kind]);
    } else {
        SStrPrintf(name, sizeof(name), "%s\\%s_%d_%d%s.adt", CMap::mapPath, CMap::mapName, tileX, tileY, PARTS[kind]);
    }

    return FileKey(name);
}

FileKey CMap::PlacedFile(const TerrainTile& tile, uint32_t file, uint32_t name, const CMapArea* area) {
    if (!file) {
        return name == DoodadPlacement::NO_NAME ? FileKey() : FileKey(tile.Name(name));
    }

    if (SFile::Identify(FileKey(file)).name || SFile::FileExists(FileKey(file))) {
        return FileKey(file);
    }

    // Said once for each number: the same file is asked for by every chunk and every tile that uses it.
    static std::unordered_set<uint32_t> s_said;

    if (s_said.insert(file).second) {
        ConsoleWriteA("File %u is missing: left out of tile %d %d of %s", WARNING_COLOR, file, area ? area->index.x : -1, area ? area->index.y : -1, CMap::mapName);
    }

    return {};
}

void CMap::LoadArea(CMapArea* area) {
    area->Load(FileText(CMap::TileFile(area->index.x, area->index.y, TILE_FILE_ROOT)).Get());
}

CMapArea* CMap::PrepareArea(int32_t areaIndexX, int32_t areaIndexY) {
    STORM_ASSERT(CMap::s_map.tiles[areaIndexY * 64 + areaIndexX]);

    CMapArea* area = CMap::AllocArea();
    CMapBaseObjLink* areaLink = CMap::AllocBaseObjLink(area);
    CMap::areaLinkList.LinkToTail(areaLink);

    area->tileChunkIndex.x = MAP_CHUNKS_PER_AREA_AXIS * areaIndexX;
    area->index.y = areaIndexY;
    area->flags = MAPOBJ_FLAG_NONE;
    area->index.x = areaIndexX;
    area->tileChunkIndex.y = MAP_CHUNKS_PER_AREA_AXIS * areaIndexY;

    area->topLeft2.x = HALF_WORLD_SIZE - area->tileChunkIndex.y * 33.333332f;
    area->bounds.t.x = area->topLeft2.x;
    area->topLeft2.y = area->tileChunkIndex.x * -33.333332f + HALF_WORLD_SIZE;
    area->bounds.t.y = area->topLeft2.y;
    area->bounds.b.x = area->topLeft2.x - MD_AREA_POLY_SIZE;
    area->bounds.b.y = area->topLeft2.y - MD_AREA_POLY_SIZE;

    int32_t index = CMap::GetAreaIndex(areaIndexX, areaIndexY);
    STORM_ASSERT(CMap::m_areaTable[index] == nullptr);
    CMap::m_areaTable[index] = area;
    CMap::SolidsChanged();

    return area;
}
