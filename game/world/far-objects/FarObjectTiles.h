#pragma once

#include <cstdint>
#include <memory>
#include <span>
#include <vector>
#include "game/world/far-objects/FarObjects.h"

/**
 * The far objects of the tiles that are kept. An object that reaches over several tiles stands in the list of each: one of them has it, the
 * others leave it out, and when that one goes another takes it. So each object that a kept tile lists is there once.
 */
class FarObjectTiles {
    public:
    /** One list of a tile, and which of its objects another tile has. */
    struct List {
        std::span<const FarObject> objects;
        /// Their places, in order; a few of many.
        std::vector<uint32_t> others;

        bool Has(uint32_t place) const;
    };

    struct Tile {
        uint32_t number = 0;
        std::unique_ptr<FarObjects> objects;
        List models;
        List buildings;
        /// The top of the highest object.
        float highest = 0.0f;
    };

    /// A tile that is not there yet.
    void Add(uint32_t number, std::unique_ptr<FarObjects> objects);
    /// Nothing for a tile that is not there.
    void Remove(uint32_t number);
    void Clear();

    std::span<const Tile> Tiles() const { return this->m_tiles; }
    /// Whether a tile that is there lists a model with this number.
    bool HasModel(uint32_t uniqueId) const { return this->m_models.Has(uniqueId); }
    /// The building with a number, null when no tile that is there lists it. It walks the list of one tile.
    const FarObject* FindBuilding(uint32_t uniqueId) const;
    size_t MemorySize() const;

    private:
    /** Which tile has an object, by its number. One flat table: there may be tens of thousands. */
    class Owners {
        public:
        /// @return  false when a tile has it already
        bool Take(uint32_t object, uint32_t tile);
        void Leave(uint32_t object);
        bool Has(uint32_t object) const { return this->TileOf(object) != NOBODY; }
        /// NOBODY when none has it.
        uint32_t TileOf(uint32_t object) const { return this->m_count ? this->m_places[this->Find(object)].tile : NOBODY; }
        void Clear();
        size_t MemorySize() const { return this->m_places.capacity() * sizeof(Place); }

        static constexpr uint32_t NOBODY = 0xFFFFFFFF;

        private:
        struct Place {
            uint32_t object = 0;
            uint32_t tile = NOBODY;
        };

        /// Where it is, or the free place it would have.
        size_t Find(uint32_t object) const;
        void Grow();

        /// A power of two of them, half of them free at least.
        std::vector<Place> m_places;
        size_t m_count = 0;
    };

    static void Take(Owners& owners, uint32_t tile, List& list);
    static void Leave(Owners& owners, const List& list);
    /// What a tile left aside and nobody has any more.
    static void TakeLeft(Owners& owners, uint32_t tile, List& list);

    std::vector<Tile> m_tiles;
    Owners m_models;
    Owners m_buildings;
};
