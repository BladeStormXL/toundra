#include "game/world/lighting/MapFogs.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include "game/world/buildings/BuildingChunks.h"

namespace {

constexpr uint32_t MVER = ChunkTag("MVER");
/// The records of the bodies, one after the other.
constexpr uint32_t VFOG = ChunkTag("VFOG");
/// More of one body, and the second part of that.
constexpr uint32_t VFEX = ChunkTag("VFEX");
constexpr uint32_t VFE2 = ChunkTag("VFE2");

/// Where the record of a body holds how far it is seen: the distance, and behind it the length of the fade.
constexpr size_t RECORD_SEEN_TO = 60;

/// From a place to the box of a body: 0 inside.
float DistanceToBox(const ModernPrograms::FogBody& body, const ModernPrograms::Vector3& place) {
    const float x = place.x - body.place.x;
    const float y = place.y - body.place.y;
    const float z = place.z - body.place.z;
    // Turned back into the axes of the box: v + 2 * cross(u, cross(u, v) + w * v), with u the vector of the turn the other way.
    const auto [turnX, turnY, turnZ, w] = body.turn;
    const float u[3] = { -turnX, -turnY, -turnZ };
    const float a[3] = { u[1] * z - u[2] * y + w * x, u[2] * x - u[0] * z + w * y, u[0] * y - u[1] * x + w * z };
    const float along[3] = { x + 2.0f * (u[1] * a[2] - u[2] * a[1]), y + 2.0f * (u[2] * a[0] - u[0] * a[2]), z + 2.0f * (u[0] * a[1] - u[1] * a[0]) };
    const auto outside = [](float at, float size) { return std::max(std::abs(at) - 0.5f * size, 0.0f); };
    return std::hypot(outside(along[0], body.size.x), outside(along[1], body.size.y), outside(along[2], body.size.z));
}

/// The part of a body with this number.
Bytes PartOf(uint32_t number, const std::vector<Bytes>& parts, bool (*numberOf)(Bytes, uint32_t&)) {
    for (const Bytes& part : parts) {
        uint32_t of = 0;

        if (numberOf(part, of) && of == number) {
            return part;
        }
    }

    return {};
}

} // namespace

float MapFogs::ShareAt(const Body& body, const ModernPrograms::Vector3& eye) {
    const float distance = DistanceToBox(body.fog, eye);

    // The other way round, a number that is none would pass.
    if (!(distance < body.seenTo)) {
        return 0.0f;
    }

    return body.fadeLength > 0.0f ? std::min((body.seenTo - distance) / body.fadeLength, 1.0f) : 1.0f;
}

std::vector<MapFogs::Body> MapFogs::Read(Bytes file, ReadReport& report) {
    report = {};
    Bytes records;
    std::vector<Bytes> more;
    std::vector<Bytes> second;
    bool hasVersion = false;

    const bool whole = WalkChunks(file, [&](uint32_t tag, Bytes bytes) {
        switch (tag) {
            case MVER: hasVersion = true; break;
            case VFOG: records = bytes; break;
            case VFEX: more.push_back(bytes); break;
            case VFE2: second.push_back(bytes); break;

            default:
                if (!report.unknownChunk) {
                    report.unknownChunk = tag;
                }

                break;
        }
    });

    if (!whole) {
        report.reason = "a chunk that goes on past the end of the file";
        return {};
    }

    if (!hasVersion) {
        report.chunk = MVER;
        report.reason = "not a file of fogs";
        return {};
    }

    if (records.size() % ModernPrograms::FOG_FILE_BODY_BYTES) {
        report.chunk = VFOG;
        report.reason = "bodies of another size";
        return {};
    }

    std::vector<Body> bodies;

    for (size_t at = 0; at < records.size(); at += ModernPrograms::FOG_FILE_BODY_BYTES) {
        const Bytes first = records.subspan(at, ModernPrograms::FOG_FILE_BODY_BYTES);
        uint32_t number = 0;
        Body body;

        if (!ModernPrograms::FogBodyNumber(first, number)
            || !ModernPrograms::ReadFogBody(first, PartOf(number, more, ModernPrograms::FogMoreNumber), PartOf(number, second, ModernPrograms::FogSecondNumber), {}, body.fog)) {
            report.chunk = VFOG;
            report.reason = "a body that is not whole";
            return {};
        }

        std::memcpy(&body.seenTo, first.data() + RECORD_SEEN_TO, sizeof(float));
        std::memcpy(&body.fadeLength, first.data() + RECORD_SEEN_TO + sizeof(float), sizeof(float));

        // With both endless what is left of the body would be no number.
        if (!std::isfinite(body.seenTo) || !std::isfinite(body.fadeLength)) {
            report.chunk = VFOG;
            report.reason = "a body whose reach or fade is no number";
            return {};
        }

        bodies.push_back(body);
    }

    return bodies;
}
