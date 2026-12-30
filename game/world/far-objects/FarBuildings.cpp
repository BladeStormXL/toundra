#include "game/world/far-objects/FarBuildings.h"
#include <algorithm>
#include <utility>
#include "engine/core/files/SFile2-Core.h"
#include "engine/storm/storm.h"
#include "game/world/buildings/BuildingData.h"
#include "game/world/buildings/CMapObj.h"
#include "game/world/buildings/MapObjGroup.h"

namespace {

/// How many files may be on their way at once: what is near is read by the same threads.
constexpr uint32_t MOST_WAITING = 8;

} // namespace

FarBuildings::Ready* FarBuildings::Find(uint32_t file, uint32_t now) {
    const auto found = this->m_files.find(file);

    if (found == this->m_files.end()) {
        return nullptr;
    }

    found->second.askedAt = now;
    return found->second.state == File::State::Ready ? &found->second.ready : nullptr;
}

bool FarBuildings::Keep(uint32_t file, uint32_t now) {
    const auto found = this->m_files.find(file);

    if (found == this->m_files.end()) {
        return false;
    }

    found->second.askedAt = now;
    return true;
}

bool FarBuildings::HasParts(uint32_t file) const {
    const auto found = this->m_files.find(file);
    return found != this->m_files.end() && found->second.state == File::State::Ready && !found->second.ready.parts.empty();
}

bool FarBuildings::Ask(uint32_t file, uint32_t now) {
    if (this->m_files.contains(file)) {
        return true;
    }

    if (this->m_waiting >= MOST_WAITING) {
        return false;
    }

    File& added = this->m_files[file];
    added.building = CMapObj::Create(FileKey(file));
    added.askedAt = now;
    this->m_waiting++;
    return true;
}

void FarBuildings::Update(uint32_t now, uint32_t keep) {
    this->m_waiting = 0;

    std::erase_if(this->m_files, [&](auto& entry) {
        File& file = entry.second;

        if (now - file.askedAt > keep) {
            Free(file);
            return true;
        }

        if (file.state != File::State::Ready) {
            Advance(file);
            this->m_waiting += file.state != File::State::Ready;
        }

        return false;
    });
}

void FarBuildings::Clear() {
    for (auto& entry : this->m_files) {
        Free(entry.second);
    }

    this->m_files.clear();
    this->m_waiting = 0;
}

void FarBuildings::Free(File& file) {
    // The parts have textures of the building, and the surfaces its materials.
    file.ready.surfaces = {};
    file.ready.parts.clear();
    CMapObj::Delete(file.building);
}

void FarBuildings::Advance(File& file) {
    using State = File::State;

    if (file.state == State::Root) {
        if (!file.building->isGroupLoaded) {
            return;
        }

        // A stock file has no level and no number for its groups, and a refused one has no group.
        if (!file.building->root->filesByNumber) {
            file.state = State::Ready;
            return;
        }

        AskLastLevel(file);
    }

    if (std::ranges::any_of(file.ready.parts, [](const std::unique_ptr<CMapObjGroup>& part) { return !part->IsLoaded(); })) {
        return;
    }

    if (file.state == State::LastLevel) {
        if (file.ready.parts.empty() || !file.ready.parts.front()->holdsOthers || !file.ready.parts.front()->VertexCount()) {
            AskGroups(file);
            return;
        }

        file.state = State::Textures;
    }

    if (file.state == State::Parts) {
        bool asksAgain = false;

        for (size_t i = 0; i < file.ready.parts.size(); i++) {
            // One that was refused has a finer file.
            if (file.ready.parts[i]->IsLoaded() && !file.ready.parts[i]->VertexCount() && file.places[i].level) {
                const Part place = file.places[i];
                file.ready.parts.erase(file.ready.parts.begin() + static_cast<ptrdiff_t>(i));
                file.places.erase(file.places.begin() + static_cast<ptrdiff_t>(i));
                asksAgain |= AskPart(file, place.group, place.level - 1);
                i--;
            }
        }

        if (asksAgain) {
            return;
        }

        file.state = State::Textures;
    }

    if (file.state == State::Textures) {
        bool hasTextures = true;

        // To the end, though one is missing: all are asked for.
        for (const std::unique_ptr<CMapObjGroup>& part : file.ready.parts) {
            hasTextures = file.building->HasPartTextures(*part) && hasTextures;
        }

        if (hasTextures) {
            file.state = State::Ready;
        }
    }
}

void FarBuildings::AskLastLevel(File& file) {
    const BuildingRoot& root = *file.building->root;
    file.state = File::State::LastLevel;

    for (uint32_t level = root.levels; level-- > 1;) {
        for (uint32_t group = 0; group < root.groups.size(); group++) {
            if (root.GroupFile(group, level).id) {
                AskPart(file, group, level);
                return;
            }
        }
    }
}

void FarBuildings::AskGroups(File& file) {
    const BuildingRoot& root = *file.building->root;
    file.state = File::State::Parts;
    Parts before = std::move(file.ready.parts);
    const std::vector<Part> placesBefore = std::move(file.places);
    file.ready.parts.clear();
    file.places.clear();

    for (uint32_t group = 0; group < root.groups.size(); group++) {
        const uint32_t flags = root.groups[group].flags;

        if (!(flags & BuildingGroup::F_EXTERIOR) || flags & BuildingGroup::F_ANTIPORTAL) {
            continue;
        }

        // It is the coarsest of its group.
        if (!before.empty() && placesBefore.front().group == group) {
            file.ready.parts.push_back(std::move(before.front()));
            file.places.push_back(placesBefore.front());
            before.clear();
        } else {
            AskPart(file, group, root.levels ? root.levels - 1 : 0);
        }
    }
}

bool FarBuildings::AskPart(File& file, uint32_t group, uint32_t from) {
    for (uint32_t level = from + 1; level-- > 0;) {
        if (std::unique_ptr<CMapObjGroup> part = file.building->ReadPart(group, level)) {
            file.ready.parts.push_back(std::move(part));
            file.places.push_back({ group, level });
            return true;
        }
    }

    return false;
}
