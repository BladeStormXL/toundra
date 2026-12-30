#include "game/world/far-objects/FarObjectTiles.h"
#include <algorithm>
#include <cfloat>
#include <utility>

bool FarObjectTiles::List::Has(uint32_t place) const {
    return this->others.empty() || !std::ranges::binary_search(this->others, place);
}

size_t FarObjectTiles::Owners::Find(uint32_t object) const {
    const size_t last = this->m_places.size() - 1;
    size_t place = (object * 0x9E3779B1u) & last;

    while (this->m_places[place].tile != NOBODY && this->m_places[place].object != object) {
        place = (place + 1) & last;
    }

    return place;
}

void FarObjectTiles::Owners::Grow() {
    std::vector<Place> before(std::max<size_t>(this->m_places.size() * 2, 1024));
    before.swap(this->m_places);

    for (const Place& place : before) {
        if (place.tile != NOBODY) {
            this->m_places[this->Find(place.object)] = place;
        }
    }
}

bool FarObjectTiles::Owners::Take(uint32_t object, uint32_t tile) {
    if ((this->m_count + 1) * 2 > this->m_places.size()) {
        this->Grow();
    }

    Place& place = this->m_places[this->Find(object)];

    if (place.tile != NOBODY) {
        return false;
    }

    place = { object, tile };
    this->m_count++;
    return true;
}

void FarObjectTiles::Owners::Leave(uint32_t object) {
    if (this->m_places.empty()) {
        return;
    }

    const size_t last = this->m_places.size() - 1;
    size_t free = this->Find(object);

    if (this->m_places[free].tile == NOBODY) {
        return;
    }

    this->m_places[free] = {};
    this->m_count--;

    // Those behind it are found by walking from their own place: none may have a free one on its way.
    for (size_t next = (free + 1) & last; this->m_places[next].tile != NOBODY; next = (next + 1) & last) {
        const Place moved = std::exchange(this->m_places[next], {});
        this->m_places[this->Find(moved.object)] = moved;
    }
}

void FarObjectTiles::Owners::Clear() {
    std::vector<Place>().swap(this->m_places);
    this->m_count = 0;
}

void FarObjectTiles::Take(Owners& owners, uint32_t tile, List& list) {
    for (uint32_t i = 0; i < list.objects.size(); i++) {
        if (!owners.Take(list.objects[i].uniqueId, tile)) {
            list.others.push_back(i);
        }
    }
}

void FarObjectTiles::Leave(Owners& owners, const List& list) {
    for (uint32_t i = 0; i < list.objects.size(); i++) {
        if (list.Has(i)) {
            owners.Leave(list.objects[i].uniqueId);
        }
    }
}

void FarObjectTiles::TakeLeft(Owners& owners, uint32_t tile, List& list) {
    std::erase_if(list.others, [&](uint32_t place) { return owners.Take(list.objects[place].uniqueId, tile); });
}

void FarObjectTiles::Add(uint32_t number, std::unique_ptr<FarObjects> objects) {
    Tile& tile = this->m_tiles.emplace_back();
    tile.number = number;
    tile.objects = std::move(objects);
    tile.models.objects = tile.objects->models;
    tile.buildings.objects = tile.objects->buildings;
    Take(this->m_models, number, tile.models);
    Take(this->m_buildings, number, tile.buildings);
    tile.highest = -FLT_MAX;

    for (const std::span<const FarObject> objects : { tile.models.objects, tile.buildings.objects }) {
        for (const FarObject& object : objects) {
            tile.highest = std::max(tile.highest, object.Box().t.z);
        }
    }
}

void FarObjectTiles::Remove(uint32_t number) {
    const auto found = std::ranges::find(this->m_tiles, number, &Tile::number);

    if (found == this->m_tiles.end()) {
        return;
    }

    const Tile gone = std::move(*found);
    this->m_tiles.erase(found);
    Leave(this->m_models, gone.models);
    Leave(this->m_buildings, gone.buildings);

    for (Tile& tile : this->m_tiles) {
        TakeLeft(this->m_models, tile.number, tile.models);
        TakeLeft(this->m_buildings, tile.number, tile.buildings);
    }
}

void FarObjectTiles::Clear() {
    this->m_tiles.clear();
    this->m_models.Clear();
    this->m_buildings.Clear();
}

const FarObject* FarObjectTiles::FindBuilding(uint32_t uniqueId) const {
    const uint32_t number = this->m_buildings.TileOf(uniqueId);
    const auto tile = std::ranges::find(this->m_tiles, number, &Tile::number);

    if (number == Owners::NOBODY || tile == this->m_tiles.end()) {
        return nullptr;
    }

    const auto found = std::ranges::find(tile->buildings.objects, uniqueId, &FarObject::uniqueId);
    return found == tile->buildings.objects.end() ? nullptr : &*found;
}

size_t FarObjectTiles::MemorySize() const {
    size_t size = this->m_models.MemorySize() + this->m_buildings.MemorySize();

    for (const Tile& tile : this->m_tiles) {
        size += tile.objects->MemorySize() + (tile.models.others.capacity() + tile.buildings.others.capacity()) * sizeof(uint32_t);
    }

    return size;
}
