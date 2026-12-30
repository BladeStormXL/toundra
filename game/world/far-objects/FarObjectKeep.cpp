#include "game/world/far-objects/FarObjectKeep.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <memory>
#include <mutex>
#include <optional>
#include <vector>
#include "engine/console/IConsole.h"
#include "engine/core/files/SFile2-Core.h"
#include "engine/core/files/StorageFiles.h"
#include "engine/services/JobThreads.h"
#include "engine/storm/storm.h"
#include "game/world/map/CMap.h"
#include "game/world/terrain/CoarseGroundChoice.h"

namespace {

/// How much farther than where it is asked for a tile is dropped: one that comes and goes at the edge is not read again and again.
constexpr float MARGIN = CoarseGround::TILE;
/// How far the eye goes, in yards, before the tiles around it are searched again once all of them were asked for.
constexpr float SEARCH_STEP = 16.0f;

/// A tile that is read. The job has its own hold of it, so the main thread may leave it at any time.
struct Load {
    uint32_t tile = 0;
    KeptFileKey name;
    /// Of the main thread, until the file is on this computer: the job starts then.
    StorageFiles::Arrival arrival;
    std::atomic<bool> dropped = false;
    std::unique_ptr<FarObjects> objects;
    bool isThere = false;
    ReadReport report;
};

FarObjectTiles s_tiles;
/// The tiles that were asked for, those without a file and those that were refused too.
std::array<bool, TERRAIN_TILES_PER_MAP> s_asked;
std::vector<std::shared_ptr<Load>> s_loads;
std::vector<uint32_t> s_near;
bool s_isEmpty = true;

/// Where, and for which reach, there was nothing left to ask for.
struct Searched {
    C3Vector eye;
    float reach = 0.0f;
};

std::optional<Searched> s_searched;

std::mutex s_doneMutex;
std::vector<std::shared_ptr<Load>> s_done;

void Read(Load& load) {
    // A damaged archive costs this tile its far objects, and nothing more.
    const SFileFailingReads failing;
    SFileImpl* file = nullptr;

    if (load.dropped || !SFileOpenFile(load.name, &file)) {
        return;
    }

    load.isThere = true;
    const uint32_t size = SFileGetFileSize(file, nullptr);
    const auto bytes = std::make_unique_for_overwrite<std::byte[]>(size ? size : 1);
    const bool wasRead = SFileReadFile(file, bytes.get(), size, nullptr, nullptr, 0) != 0;
    SFileCloseFile(file);

    if (wasRead) {
        load.objects = ReadFarObjects(Bytes(bytes.get(), size), load.report);
    } else {
        load.report.reason = "the file could not be read";
    }
}

void Start(const std::shared_ptr<Load>& load) {
    JobThreads::Run([load] {
        Read(*load);

        // Under the lock: DropAll marks what is dropped, then empties the list under the same one, so nothing comes after it.
        const std::lock_guard lock(s_doneMutex);

        if (!load->dropped) {
            s_done.push_back(load);
        }
    });
}

void Ask(uint32_t tile) {
    s_asked[tile] = true;
    const KeptFileKey name = CMap::TileFile(static_cast<int32_t>(tile % TERRAIN_TILES_PER_SIDE), static_cast<int32_t>(tile / TERRAIN_TILES_PER_SIDE), CMap::TILE_FILE_FAR_OBJECTS);

    if (name.IsEmpty()) {
        return;
    }

    auto load = std::make_shared<Load>();
    load->tile = tile;
    load->name = name;
    load->arrival = SFile::Bring(name, Casc::Priority::GroundSoon);
    s_loads.push_back(load);

    if (!load->arrival) {
        Start(load);
    }
}

/// One tile a frame: it may have thousands of objects to number.
void TakeDone() {
    std::shared_ptr<Load> load;

    {
        const std::lock_guard lock(s_doneMutex);

        if (s_done.empty()) {
            return;
        }

        load = std::move(s_done.front());
        s_done.erase(s_done.begin());
    }

    std::erase(s_loads, load);

    if (load->dropped) {
        return;
    }

    if (load->objects) {
        s_tiles.Add(load->tile, std::move(load->objects));
    } else if (load->isThere) {
        // A map may name a file the client does not have: that tile has then no far object.
        ConsoleWriteA("Far objects refused: %s: %s", ERROR_COLOR, load->name.GetText().c_str(), load->report.reason);
    }
}

void DropAll() {
    // What is read now ends by itself, and is then left.
    for (const std::shared_ptr<Load>& load : s_loads) {
        load->dropped = true;
    }

    s_loads.clear();

    {
        const std::lock_guard lock(s_doneMutex);
        s_done.clear();
    }

    s_tiles.Clear();
    s_asked.fill(false);
    s_searched.reset();
    s_isEmpty = true;
}

void DropFar(const C3Vector& eye, float reach) {
    const auto isFar = [&](uint32_t tile) { return CoarseGroundChoice::DistanceToTile(tile, eye) > reach; };
    s_near.clear();

    for (const FarObjectTiles::Tile& tile : s_tiles.Tiles()) {
        if (isFar(tile.number)) {
            s_near.push_back(tile.number);
        }
    }

    for (const uint32_t tile : s_near) {
        s_tiles.Remove(tile);
        s_asked[tile] = false;
    }

    std::erase_if(s_loads, [&](const std::shared_ptr<Load>& load) {
        if (!isFar(load->tile)) {
            return false;
        }

        load->dropped = true;
        s_asked[load->tile] = false;
        return true;
    });
}

/// All the tiles around were asked for, and the eye is still about there.
bool IsSearched(const C3Vector& eye, float reach) {
    if (!s_searched || s_searched->reach != reach) {
        return false;
    }

    const float x = eye.x - s_searched->eye.x;
    const float y = eye.y - s_searched->eye.y;
    return x * x + y * y <= SEARCH_STEP * SEARCH_STEP;
}

} // namespace

void FarObjectKeep::Update(const C3Vector& eye, float reach) {
    if (!(reach >= 0.0f) || !CMap::s_map.filesByNumber) {
        if (!s_isEmpty) {
            DropAll();
        }

        return;
    }

    s_isEmpty = false;
    TakeDone();

    for (const std::shared_ptr<Load>& load : s_loads) {
        if (load->arrival && load->arrival.HasEnded()) {
            load->arrival = {};
            Start(load);
        }
    }

    DropFar(eye, reach + MARGIN);

    // The full tiles are made by the same threads: a few at a time, or one that is wanted now would wait behind many far ones.
    const size_t most = std::max(JobThreads::Count(), 1u);

    if (s_loads.size() >= most || IsSearched(eye, reach)) {
        return;
    }

    CoarseGroundChoice::FindTiles(eye, reach, s_near);

    for (const uint32_t tile : s_near) {
        if (s_loads.size() >= most) {
            s_searched.reset();
            return;
        }

        if (!s_asked[tile] && CMap::s_map.tiles[tile]) {
            Ask(tile);
        }
    }

    s_searched = { .eye = eye, .reach = reach };
}

void FarObjectKeep::Unload() {
    DropAll();
}

std::span<const FarObjectTiles::Tile> FarObjectKeep::Tiles() {
    return s_tiles.Tiles();
}

bool FarObjectKeep::HasModel(uint32_t uniqueId) {
    return s_tiles.HasModel(uniqueId);
}

const FarObject* FarObjectKeep::FindBuilding(uint32_t uniqueId) {
    return s_tiles.FindBuilding(uniqueId);
}

FarObjectKeep::Counts FarObjectKeep::Count() {
    return { .tiles = static_cast<uint32_t>(s_tiles.Tiles().size()), .waiting = static_cast<uint32_t>(s_loads.size()), .bytes = s_tiles.MemorySize() };
}
