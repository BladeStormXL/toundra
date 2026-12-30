#include "game/world/far-objects/FarObjects.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <optional>
#include <type_traits>
#include "engine/formats/layouts/TerrainChunks.h"
#include "engine/math/C4Quaternion.h"
#include "engine/math/cmath.h"
#include "game/world/buildings/BuildingChunks.h"

namespace {

constexpr uint32_t MVER = ChunkTag("MVER");
constexpr uint32_t MLDD = ChunkTag("MLDD");
constexpr uint32_t MLDX = ChunkTag("MLDX");
constexpr uint32_t MLMD = ChunkTag("MLMD");
constexpr uint32_t MLMX = ChunkTag("MLMX");
constexpr uint32_t MLFD = ChunkTag("MLFD");

constexpr uint32_t FILE_VERSION = 18;
constexpr size_t MODEL_SIZE = 36;
constexpr size_t BUILDING_SIZE = 40;
constexpr size_t BOX_SIZE = 28;
constexpr uint32_t BANDS = 3;
constexpr size_t BANDS_SIZE = BANDS * 4 * sizeof(uint32_t);

constexpr uint16_t MODEL_BY_NUMBER = 0x40;
constexpr uint16_t BUILDING_DESTROYABLE = 0x1;
constexpr uint16_t BUILDING_SCALED = 0x4;
constexpr uint16_t BUILDING_BY_NUMBER = 0x8;

/// The files count from a corner of the map, y up; the world from its middle, z up.
constexpr float MAP_CORNER = 17066.666f;
/// What is farther than this from the middle of the map is on no map.
constexpr float FARTHEST = 100000.0f;

struct Fault {
    uint32_t chunk;
    const char* reason;
};

constexpr Fault NO_FAULT = { 0, nullptr };

template <class T>
T Load(Bytes bytes, size_t offset) {
    static_assert(std::is_trivially_copyable_v<T>);
    T value;
    memcpy(std::as_writable_bytes(std::span(&value, 1)).data(), bytes.data() + offset, sizeof(T));
    return value;
}

C4Quaternion MakeTurn(float x, float y, float z, float w) {
    C4Quaternion turn;
    turn.x = x;
    turn.y = y;
    turn.z = z;
    turn.w = w;
    return turn;
}

struct Parts {
    std::optional<Bytes> version;
    std::optional<Bytes> models;
    std::optional<Bytes> modelBoxes;
    std::optional<Bytes> buildings;
    std::optional<Bytes> buildingBoxes;
    std::optional<Bytes> bands;
};

Fault FindParts(Bytes file, Parts& parts, ReadReport& report) {
    Fault fault = NO_FAULT;

    const auto keep = [&](uint32_t tag, Bytes bytes, std::optional<Bytes>& part) {
        if (part) {
            fault = { tag, "the same chunk twice" };
        }

        part = bytes;
    };

    const bool whole = WalkChunks(file, [&](uint32_t tag, Bytes bytes) {
        if (fault.reason) {
            return;
        }

        switch (tag) {
            case MVER: keep(tag, bytes, parts.version); break;
            case MLDD: keep(tag, bytes, parts.models); break;
            case MLDX: keep(tag, bytes, parts.modelBoxes); break;
            case MLMD: keep(tag, bytes, parts.buildings); break;
            case MLMX: keep(tag, bytes, parts.buildingBoxes); break;
            case MLFD: keep(tag, bytes, parts.bands); break;

            default: {
                const Formats::ChunkRule* const rule = Formats::Terrain::FAR_OBJECTS.Find(tag);

                if (!rule) {
                    report.unknownChunk = report.unknownChunk ? report.unknownChunk : tag;
                } else if (rule->mark == Formats::ChunkMark::NotReadYet && !bytes.empty()) {
                    report.unreadChunk = report.unreadChunk ? report.unreadChunk : tag;
                }

                break;
            }
        }
    });

    return fault.reason || whole ? fault : Fault{ 0, "a chunk that goes on past the end of the file" };
}

bool IsOnMap(const C3Vector& place) {
    return std::abs(place.x) <= FARTHEST && std::abs(place.y) <= FARTHEST && std::abs(place.z) <= FARTHEST;
}

/// @return  false when it is no place or no size
bool SetPlace(FarObject& object, Bytes placement, size_t at, uint16_t scale, Bytes boxes, size_t boxAt) {
    const C3Vector position = Load<C3Vector>(placement, at + 8);
    const C3Vector degrees = Load<C3Vector>(placement, at + 20);
    const CAaBox box = Load<CAaBox>(boxes, boxAt);

    // What is no number is on no map either.
    if (!IsOnMap(position) || !IsOnMap(degrees) || !IsOnMap(box.b) || !IsOnMap(box.t) || box.b.x > box.t.x || box.b.y > box.t.y || box.b.z > box.t.z) {
        return false;
    }

    object.file = Load<uint32_t>(placement, at);
    object.uniqueId = Load<uint32_t>(placement, at + 4);
    object.position = { MAP_CORNER - position.z, MAP_CORNER - position.x, position.y };
    object.scale = scale ? scale : FarObject::SCALE_ONE;
    object.centre = { (box.b.x + box.t.x) * 0.5f, (box.b.y + box.t.y) * 0.5f, (box.b.z + box.t.z) * 0.5f };
    const auto steps = [](float low, float high, float centre) {
        return static_cast<uint16_t>(std::min(std::ceil(std::max(high - centre, centre - low) / FarObject::BOX_STEP), 65535.0f));
    };
    object.half = { steps(box.b.x, box.t.x, object.centre.x), steps(box.b.y, box.t.y, object.centre.y), steps(box.b.z, box.t.z, object.centre.z) };

    // As the full tile turns what it is furnished with.
    const auto about = [](float angle, float x, float y, float z) {
        const float sine = std::sin(angle * 0.5f);
        return MakeTurn(x * sine, y * sine, z * sine, std::cos(angle * 0.5f));
    };
    const C4Quaternion turn = about(degrees.y * DEG_TO_RAD + PI, 0.0f, 0.0f, 1.0f) * about(degrees.x * DEG_TO_RAD, 0.0f, 1.0f, 0.0f) * about(degrees.z * DEG_TO_RAD, 1.0f, 0.0f, 0.0f);
    const auto packed = [](float value) { return static_cast<int16_t>(std::lround(std::clamp(value, -1.0f, 1.0f) * 32767.0f)); };
    object.turn = { packed(turn.x), packed(turn.y), packed(turn.z), packed(turn.w) };
    return true;
}

struct ListRule {
    uint32_t tag;
    uint32_t boxesTag;
    size_t size;
};

/**
 * @param keeps  (placement, offset) -> the scale of the object, none for one that is left out
 */
template <class Keeps>
Fault FillList(const std::optional<Bytes>& placed, const std::optional<Bytes>& boxed, const ListRule& rule, float leastSide, Keeps&& keeps, std::vector<FarObject>& list) {
    const Bytes placements = placed.value_or(Bytes());
    const Bytes boxes = boxed.value_or(Bytes());

    if (placements.size() % rule.size) {
        return { rule.tag, "a size that is no whole number of objects" };
    }

    if (boxes.size() % BOX_SIZE || boxes.size() / BOX_SIZE != placements.size() / rule.size) {
        return { rule.boxesTag, "not one box for each object" };
    }

    for (size_t at = 0, boxAt = 0; at < placements.size(); at += rule.size, boxAt += BOX_SIZE) {
        const std::optional<uint16_t> scale = keeps(placements, at);

        if (!scale) {
            continue;
        }

        FarObject object;

        if (!SetPlace(object, placements, at, *scale, boxes, boxAt)) {
            return { rule.tag, "an object that is on no map" };
        }

        if (static_cast<float>(*std::ranges::max_element(object.half)) * 2.0f * FarObject::BOX_STEP > leastSide) {
            list.push_back(object);
        }
    }

    // Of one size, the first of the file first: the order is the same each time.
    std::ranges::stable_sort(list, std::ranges::greater(), &FarObject::Size);
    list.shrink_to_fit();
    return NO_FAULT;
}

/// Where the parts for each distance begin in the two lists, and how long they are: three of each, for the models, then the buildings. The size of an
/// object says from where it is seen, so they are not kept.
Fault CheckBands(const Parts& parts) {
    if (!parts.bands) {
        return NO_FAULT;
    }

    if (parts.bands->size() != BANDS_SIZE) {
        return { MLFD, "a header of another size" };
    }

    const size_t counts[2] = { parts.models.value_or(Bytes()).size() / MODEL_SIZE, parts.buildings.value_or(Bytes()).size() / BUILDING_SIZE };

    for (uint32_t list = 0; list < 2; list++) {
        for (uint32_t band = 0; band < BANDS; band++) {
            const uint64_t first = Load<uint32_t>(*parts.bands, (list * 2 * BANDS + band) * sizeof(uint32_t));
            const uint64_t count = Load<uint32_t>(*parts.bands, ((list * 2 + 1) * BANDS + band) * sizeof(uint32_t));

            if (count && first + count > counts[list]) {
                return { MLFD, "a part that goes past the end of its list" };
            }
        }
    }

    return NO_FAULT;
}

Fault Fill(Bytes file, FarObjects& objects, ReadReport& report) {
    Parts parts;

    if (const Fault fault = FindParts(file, parts, report); fault.reason) {
        return fault;
    }

    if (!parts.version || parts.version->size() < sizeof(uint32_t) || Load<uint32_t>(*parts.version, 0) != FILE_VERSION) {
        return { MVER, "not a tile of this version" };
    }

    if (const Fault fault = CheckBands(parts); fault.reason) {
        return fault;
    }

    const auto model = [](Bytes placement, size_t at) -> std::optional<uint16_t> {
        const bool byNumber = Load<uint16_t>(placement, at + 34) & MODEL_BY_NUMBER && Load<uint32_t>(placement, at);
        return byNumber ? std::optional(Load<uint16_t>(placement, at + 32)) : std::nullopt;
    };

    if (const Fault fault = FillList(parts.models, parts.modelBoxes, { MLDD, MLDX, MODEL_SIZE }, FarObject::LEAST_SIDE, model, objects.models); fault.reason) {
        return fault;
    }

    const auto building = [](Bytes placement, size_t at) -> std::optional<uint16_t> {
        const uint16_t flags = Load<uint16_t>(placement, at + 32);

        if (!(flags & BUILDING_BY_NUMBER) || flags & BUILDING_DESTROYABLE || !Load<uint32_t>(placement, at)) {
            return std::nullopt;
        }

        return flags & BUILDING_SCALED ? Load<uint16_t>(placement, at + 38) : FarObject::SCALE_ONE;
    };

    return FillList(parts.buildings, parts.buildingBoxes, { MLMD, MLMX, BUILDING_SIZE }, 0.0f, building, objects.buildings);
}

} // namespace

CAaBox FarObject::Box() const {
    const C3Vector reach = { static_cast<float>(this->half[0]) * BOX_STEP, static_cast<float>(this->half[1]) * BOX_STEP, static_cast<float>(this->half[2]) * BOX_STEP };
    CAaBox box;
    box.b = { this->centre.x - reach.x, this->centre.y - reach.y, this->centre.z - reach.z };
    box.t = { this->centre.x + reach.x, this->centre.y + reach.y, this->centre.z + reach.z };
    return box;
}

float FarObject::Size() const {
    const float x = this->half[0];
    const float y = this->half[1];
    const float z = this->half[2];
    return 2.0f * BOX_STEP * std::sqrt(x * x + y * y + z * z);
}

C44Matrix FarObject::Placement() const {
    constexpr float STEP = 1.0f / 32767.0f;
    C44Matrix placement;
    C44Matrix::FromQuaternion(MakeTurn(this->turn[0] * STEP, this->turn[1] * STEP, this->turn[2] * STEP, this->turn[3] * STEP), placement);
    placement.Scale(this->Scale());
    placement.d0 = this->position.x;
    placement.d1 = this->position.y;
    placement.d2 = this->position.z;
    return placement;
}

std::unique_ptr<FarObjects> ReadFarObjects(Bytes file, ReadReport& report) {
    auto objects = std::make_unique<FarObjects>();
    const Fault fault = Fill(file, *objects, report);
    report.chunk = fault.chunk;
    report.reason = fault.reason;
    return fault.reason ? nullptr : std::move(objects);
}
