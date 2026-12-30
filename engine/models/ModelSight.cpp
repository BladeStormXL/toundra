#include "engine/models/ModelSight.h"
#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <vector>
#include "engine/base/Jobs.h"
#include "engine/math/C44Matrix.h"
#include "engine/math/cmath.h"
#include "engine/math/geometry/CAaBox.h"
#include "engine/models/M2Model.h"
#include "engine/models/M2Shared.h"
#include "engine/models/ModelDraws.h"
#include "engine/models/ModelFilePrograms.h"
#include "engine/models/ModelGeometry.h"
#include "engine/models/data/ModelData.h"
#include "engine/storm/storm.h"

// See ModelSight.h.

namespace {

/// The vertices looked at in a frame: past them the other models wait for the next one. One model is always tested, whatever it has.
constexpr size_t VERTICES_A_FRAME = 12000;

/// A model near the lines, or one that comes back.
struct Watched {
    CM2Model* model;
    /// Since a line crossed it, in seconds.
    float sinceCrossed;
    bool isCrossed;
    /// The view showed it near the lines since the last Look.
    bool isNear;
};

/**
 * The lines as they are tested: in a space whose origin is the eye and whose third axis goes to the first point. What is off that axis by more
 * than the points are is thrown away by three comparisons.
 */
struct Lines {
    std::array<C3Vector, ModelSight::MOST_POINTS> ends;
    uint32_t count = 0;
    C44Matrix fromWorld;
    C3Vector least;
    C3Vector most;
};

/// As many as there are near the lines: they are tested in turn, so that many of them cost no more in a frame, but wait longer.
std::vector<Watched> s_watched;
/// The one the next frame begins with.
size_t s_next = 0;
/// The square of a distance from the eye: what fades is sorted nearer.
float s_sortedBefore = FLT_MAX;

/// Where Consider takes models: around the way from the eye to the first point, as wide as the points stand apart.
struct Reach {
    bool isOn = false;
    C3Vector eye;
    C3Vector way;
    float lengthSquared = 0.0f;
    float radius = 0.0f;
} s_reach;

/// Kept for their memory.
std::vector<C44Matrix> s_bones;
std::vector<C3Vector> s_vertices;

float Dot(const C3Vector& a, const C3Vector& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

C3Vector Cross(const C3Vector& a, const C3Vector& b) {
    return C3Vector(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
}

Lines MakeLines(const C3Vector& eye, std::span<const C3Vector> points) {
    Lines lines;
    C3Vector forward = points.front() - eye;
    forward = forward * (1.0f / std::sqrt(forward.SquaredMag()));
    // Any axis that is not the first one.
    C3Vector side = Cross(std::fabs(forward.z) < 0.9f ? C3Vector(0.0f, 0.0f, 1.0f) : C3Vector(1.0f, 0.0f, 0.0f), forward);
    side = side * (1.0f / std::sqrt(side.SquaredMag()));
    const C3Vector up = Cross(forward, side);
    lines.fromWorld = C44Matrix(side.x, up.x, forward.x, 0.0f, side.y, up.y, forward.y, 0.0f, side.z, up.z, forward.z, 0.0f, -Dot(eye, side), -Dot(eye, up), -Dot(eye, forward), 1.0f);

    for (const C3Vector& point : points.first(std::min<size_t>(points.size(), ModelSight::MOST_POINTS))) {
        const C3Vector end = point * lines.fromWorld;

        // Beside the eye or behind it: nothing to look past.
        if (end.z < 0.01f) {
            continue;
        }

        lines.ends[lines.count++] = end;
        lines.least = C3Vector(std::min(lines.least.x, end.x), std::min(lines.least.y, end.y), 0.0f);
        lines.most = C3Vector(std::max(lines.most.x, end.x), std::max(lines.most.y, end.y), std::max(lines.most.z, end.z));
    }

    return lines;
}

/// Whether a box is all on one side of the lines. In the space of the lines.
bool IsBeside(const CAaBox& box, const C44Matrix& toLines, const Lines& lines) {
    const C3Vector centre = (box.b + box.t) * 0.5f * toLines;
    const C3Vector half = (box.t - box.b) * 0.5f;
    const C3Vector reach(std::fabs(toLines.a0) * half.x + std::fabs(toLines.b0) * half.y + std::fabs(toLines.c0) * half.z,
        std::fabs(toLines.a1) * half.x + std::fabs(toLines.b1) * half.y + std::fabs(toLines.c1) * half.z,
        std::fabs(toLines.a2) * half.x + std::fabs(toLines.b2) * half.y + std::fabs(toLines.c2) * half.z);
    return centre.x - reach.x > lines.most.x || centre.x + reach.x < lines.least.x || centre.y - reach.y > lines.most.y || centre.y + reach.y < lines.least.y
        || centre.z - reach.z > lines.most.z || centre.z + reach.z < lines.least.z;
}

bool AreBeside(float a, float b, float c, float least, float most) {
    return (a < least && b < least && c < least) || (a > most && b > most && c > most);
}

bool IsCrossed(const C3Vector& a, const C3Vector& b, const C3Vector& c, const Lines& lines) {
    if (AreBeside(a.x, b.x, c.x, lines.least.x, lines.most.x) || AreBeside(a.y, b.y, c.y, lines.least.y, lines.most.y) || AreBeside(a.z, b.z, c.z, lines.least.z, lines.most.z)) {
        return false;
    }

    for (uint32_t i = 0; i < lines.count; i++) {
        // Leant so that this line is the axis: the triangle is then flat, and the line a point.
        const C3Vector& end = lines.ends[i];
        const float leanX = end.x / end.z;
        const float leanY = end.y / end.z;
        const float ax = a.x - a.z * leanX;
        const float ay = a.y - a.z * leanY;
        const float bx = b.x - b.z * leanX;
        const float by = b.y - b.z * leanY;
        const float cx = c.x - c.z * leanX;
        const float cy = c.y - c.z * leanY;
        const float ofA = bx * cy - by * cx;
        const float ofB = cx * ay - cy * ax;
        const float ofC = ax * by - ay * bx;
        const float sum = ofA + ofB + ofC;

        if ((ofA < 0.0f || ofB < 0.0f || ofC < 0.0f) && (ofA > 0.0f || ofB > 0.0f || ofC > 0.0f)) {
            continue;
        }

        if (std::fabs(sum) < 1e-9f) {
            continue;
        }

        const float depth = (ofA * a.z + ofB * b.z + ofC * c.z) / sum;

        if (depth >= 0.0f && depth <= end.z) {
            return true;
        }
    }

    return false;
}

/**
 * Whether a line crosses what the model shows, as it was drawn last.
 *
 * @param vertices  counts those it looked at
 */
bool IsCrossed(const CM2Model& model, const Lines& lines, size_t& vertices) {
    const CM2Shared& shared = *model.m_shared;
    const ModelData& data = shared.Model();
    C44Matrix toLines = model.m_worldTransform * lines.fromWorld;

    // The box of the file itself: CM2Shared::m_boundingBox is known for the models of the stock list alone, and empty for all the others.
    // A file that says none is looked at triangle by triangle.
    if (data.bounds.b.x < data.bounds.t.x && IsBeside(data.bounds, toLines, lines)) {
        return false;
    }

    // The bones are in the space of the view that saw them last, and m_matrixF4 is the model in that same view.
    const bool isStill = model.HasStillBones();

    if (!isStill) {
        toLines = model.m_matrixF4.Inverse(model.m_matrixF4.Determinant()) * toLines;
        s_bones.resize(model.GetBoneCount());

        for (size_t i = 0; i < s_bones.size(); i++) {
            s_bones[i] = model.m_boneMatrices[i] * toLines;
        }
    }

    const ModelSkin& skin = *shared.GetSkin();
    const ModelGeometryStore& geometry = *shared.GetGeometry();
    const ModelDraws& draws = shared.GetDraws();
    const bool byFile = ModelFilePrograms::WasTaken(model);

    for (const ModelBatch& batch : skin.batches) {
        // What is blended is seen through already.
        if (batch.layer || data.materials[batch.material].blend > M2BLEND_ALPHA_KEY || !model.m_skinSections[batch.section] || model.GetFileBatchAlpha(batch) <= 0.0f) {
            continue;
        }

        const uint32_t drawn = draws.numbers[&batch - skin.batches.data()];

        if (!byFile && drawn != ModelDraws::NONE && draws.leftOut[drawn]) {
            continue;
        }

        const ModelSection& section = skin.sections[batch.section];
        const std::span<const ModelVertex> from = geometry.Vertices().subspan(section.firstVertex, section.vertexCount);
        s_vertices.resize(std::max(s_vertices.size(), from.size()));
        vertices += from.size();

        // The first bone of a vertex alone, the heaviest: the others move it by less than what matters here.
        for (size_t i = 0; i < from.size(); i++) {
            s_vertices[i] = from[i].position * (isStill ? toLines : s_bones[section.boneInfluences ? from[i].bones[0] : section.bone]);
        }

        const std::span<const uint16_t> indices = geometry.Indices().subspan(section.firstIndex, section.indexCount);

        for (size_t i = 0; i + 2 < indices.size(); i += 3) {
            if (IsCrossed(s_vertices[indices[i] - section.firstVertex], s_vertices[indices[i + 1] - section.firstVertex], s_vertices[indices[i + 2] - section.firstVertex], lines)) {
                return true;
            }
        }
    }

    return false;
}

bool CanTest(const CM2Model& model) {
    return model.m_runtimeFlags & M2_FLAGS::M2_INITIALIZED && model.m_frameStamp != 0xFFFFFFFF;
}

void TestSome(const Lines& lines) {
    size_t vertices = 0;

    for (size_t i = 0; i < s_watched.size() && vertices < VERTICES_A_FRAME; i++) {
        s_next = s_next + 1 < s_watched.size() ? s_next + 1 : 0;
        Watched& watched = s_watched[s_next];

        if (watched.isNear && CanTest(*watched.model)) {
            watched.isCrossed = IsCrossed(*watched.model, lines, vertices);
        }
    }
}

void Drop(size_t place) {
    s_watched[place] = s_watched.back();
    s_watched.pop_back();
}

/// The square of the distance what fades is sorted before.
float NearestOf(const C3Vector& eye, std::span<const C3Vector> points, const C3Vector& place) {
    /// The camera follows a little behind, and what is blended may be sorted by its own middle.
    constexpr float ROOM = 0.5f;
    float nearest = (place - eye).SquaredMag();

    for (const C3Vector& point : points) {
        nearest = std::min(nearest, (point - eye).SquaredMag());
    }

    const float distance = std::max(std::sqrt(nearest) - ROOM, 0.0f);
    return distance * distance;
}

} // namespace

void ModelSight::Look(const C3Vector& eye, std::span<const C3Vector> points, const C3Vector& place, const Settings& settings, float elapsed) {
    JOBS_ASSERT_SERIAL();
    s_reach.isOn = !points.empty() && settings.opacity < 1.0f && (points.front() - eye).SquaredMag() > 0.01f;

    if (s_reach.isOn) {
        const Lines lines = MakeLines(eye, points);
        s_reach.eye = eye;
        s_reach.way = points.front() - eye;
        s_reach.lengthSquared = s_reach.way.SquaredMag();
        s_reach.radius = 0.0f;

        for (const C3Vector& point : points) {
            s_reach.radius = std::max(s_reach.radius, (point - points.front()).SquaredMag());
        }

        s_reach.radius = std::sqrt(s_reach.radius);
        // Without points it stays, for what comes back.
        s_sortedBefore = NearestOf(eye, points, place);
        TestSome(lines);
    }

    const float opacity = std::clamp(settings.opacity, 0.0f, 1.0f);
    const float step = settings.seconds > 0.0f ? (1.0f - opacity) * elapsed / settings.seconds : 1.0f;

    for (size_t i = s_watched.size(); i--;) {
        Watched& watched = s_watched[i];
        float& share = watched.model->m_sightShare;
        watched.isCrossed = watched.isCrossed && watched.isNear && s_reach.isOn;
        watched.sinceCrossed = watched.isCrossed ? 0.0f : watched.sinceCrossed + elapsed;

        if (watched.isCrossed) {
            // Down to the opacity, or up to it when the player has just chosen a higher one.
            share = share > opacity ? std::max(share - step, opacity) : std::min(share + step, opacity);
        } else if (watched.sinceCrossed >= settings.seconds || !s_reach.isOn) {
            // At an opacity of 1 there is no step left.
            share = settings.opacity < 1.0f ? std::min(share + step, 1.0f) : 1.0f;
        }

        if (!watched.isNear && share >= 1.0f) {
            Drop(i);
        } else {
            watched.isNear = false;
        }
    }
}

void ModelSight::Consider(CM2Model& model, const CAaSphere& bounds) {
    if (!s_reach.isOn) {
        return;
    }

    JOBS_ASSERT_SERIAL();
    const C3Vector to = bounds.c - s_reach.eye;
    const float along = std::clamp(Dot(to, s_reach.way) / s_reach.lengthSquared, 0.0f, 1.0f);
    const float reach = bounds.r + s_reach.radius;

    if ((to - s_reach.way * along).SquaredMag() > reach * reach) {
        return;
    }

    const auto known = std::ranges::find(s_watched, &model, &Watched::model);

    if (known != s_watched.end()) {
        known->isNear = true;
    } else {
        s_watched.push_back({ &model, 0.0f, false, true });
    }
}

float ModelSight::SortDepth(float depth) {
    /// Nearer than this part of the limit nothing changes. What is farther is drawn together into the rest.
    constexpr float KEPT = 0.9f;
    const float kept = s_sortedBefore * KEPT;
    return depth <= kept ? depth : s_sortedBefore - (s_sortedBefore - kept) * (kept / depth);
}

void ModelSight::Forget(const CM2Model& model) {
    const auto known = std::ranges::find(s_watched, &model, &Watched::model);

    if (known != s_watched.end()) {
        Drop(static_cast<size_t>(known - s_watched.begin()));
    }
}
