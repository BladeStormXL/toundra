#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <unordered_map>
#include <vector>
#include "game/world/buildings/BuildingDraw.h"

class CMapObj;
class CMapObjGroup;

/**
 * What is drawn of the files of the buildings that are far away: the outside alone, at the coarsest level of detail there is. The last level of
 * most files is the whole building in the file of one group; where it is not, each group of the outside has its own.
 *
 * Nothing else of a building is read than its root and these files: not its rooms, nor the whole groups. The textures and the buffers are those
 * of the client, and count in its memory as those of the buildings that are near.
 *
 * On the main thread. No frame waits for a file.
 */
class FarBuildings {
    public:
    using Parts = std::vector<std::unique_ptr<CMapObjGroup>>;

    /** A file whose parts can all be drawn. */
    struct Ready {
        /// Each is the one of File::places with its number. None for a file that shows nothing from far.
        Parts parts;
        BuildingDraw::FarParts surfaces;
        /// An address for each draw of the file in a frame, for BuildingDraw::FarPicture::Add. They stay where they are when there are more.
        std::deque<std::byte> names;
    };

    /// Null until it is ready. It is kept as long as it is asked for.
    Ready* Find(uint32_t file, uint32_t now);
    /// Has a file kept that is there or on its way. @return false when Ask was not told of it
    bool Keep(uint32_t file, uint32_t now);
    /// Whether it is ready and shows something.
    bool HasParts(uint32_t file) const;
    /// Has a file read that Find has nothing of. @return false when enough of them are on their way
    bool Ask(uint32_t file, uint32_t now);
    /// Whether Ask was told of it.
    bool Knows(uint32_t file) const { return this->m_files.contains(file); }
    /// Once a frame: goes on with those that are read, and lets go of those that were not asked for since `keep` milliseconds.
    void Update(uint32_t now, uint32_t keep);
    void Clear();

    uint32_t Count() const { return static_cast<uint32_t>(this->m_files.size()); }
    uint32_t Waiting() const { return this->m_waiting; }

    private:
    struct Part {
        uint32_t group = 0;
        uint32_t level = 0;
    };

    struct File {
        enum class State : uint8_t {
            Root,
            /// The last level is read: it may be the whole building.
            LastLevel,
            Parts,
            Textures,
            Ready,
        };

        CMapObj* building = nullptr;
        State state = State::Root;
        uint32_t askedAt = 0;
        std::vector<Part> places;
        Ready ready;
    };

    static void Advance(File& file);
    static void AskLastLevel(File& file);
    /// The coarsest file of each group of the outside.
    static void AskGroups(File& file);
    /// @param from  the coarsest level to try. @return false when the group has no file from there on
    static bool AskPart(File& file, uint32_t group, uint32_t from);
    static void Free(File& file);

    std::unordered_map<uint32_t, File> m_files;
    uint32_t m_waiting = 0;
};
