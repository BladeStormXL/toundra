#include <cfloat>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <new>
#include <span>
#include "engine/models/M2Scene.h"
#include "engine/base/ObjectAlloc.h"
#include "engine/graphics/particles/GfxSingletonManager.h"
#include "engine/math/C33Matrix.h"
#include "engine/math/NTempest.h"
#include "engine/math/cmath.h"
#include "engine/math/geometry/C3Ray.h"
#include "engine/models/M2Cache.h"
#include "engine/models/M2Light.h"
#include "engine/models/M2Model.h"
#include "engine/models/M2Shared.h"
#include "engine/models/ModelDraws.h"
#include "engine/models/ModelFilePrograms.h"
#include "engine/models/ModelGeometry.h"
#include "engine/models/data/ModelData.h"
#include "engine/storm/storm.h"

// The models of a scene: made and dropped, their time and what is told of it, which one a ray meets. M2Scene.cpp draws them.

void CM2Scene::SetTime(uint32_t time) {
    this->m_time = time;
    this->m_cache->UpdateShared();
    this->m_cache->GarbageCollect(0);
}

void CM2Scene::AdvanceTime(uint32_t delta) {
    this->m_time += delta;
    this->m_cache->UpdateShared();
    this->m_cache->GarbageCollect(0);
    this->m_flags |= CM2Scene::SCENE_FLAGS::PROCESSING_CALLBACKS;
    this->m_timeDelta = delta;

    if (delta) {
        CM2Model* model = this->m_animateList;

        while (model) {
            CM2Model* next = model->m_animateNext;

            // What a callback runs may let go of the next one.
            if (next) {
                next->m_refCount++;
            }

            model->ProcessCallbacksRecursive();
            model = next;

            // Nobody else has that one any more: it goes, and those after it still have their turn.
            while (model && model->m_refCount == 1) {
                CM2Model* after = model->m_animateNext;

                if (after) {
                    after->m_refCount++;
                }

                model->Release();
                model = after;
            }

            if (model) {
                model->Release();
            }
        }
    }

    this->m_flags &= ~CM2Scene::SCENE_FLAGS::PROCESSING_CALLBACKS;
}

void CM2Scene::SetFloat18(float value) {
    this->m_float18 = value;
}

void CM2Scene::PurgeModelCache() {
    if (this->m_cache) {
        this->m_cache->GarbageCollect(1);
    }
}

void CM2Scene::BeginHitTest() {
    STORM_ASSERT(!IsHitTesting());
    STORM_ASSERT(!m_hitList);

    this->m_flags |= CM2Scene::SCENE_FLAGS::HIT_TEST_ACTIVE;
}

void CM2Scene::AllocateSpaceForHitList() {
    uint32_t count = 0;

    for (CM2Model* model = this->m_hitList; model; model = model->m_hitTestNext) {
        count++;
    }

    if (count <= this->m_hitCapacity) {
        return;
    }

    delete[] this->m_hitRecs;
    delete[] this->m_hitOrder;

    if (!this->m_hitCapacity) {
        this->m_hitCapacity = 1;
    }

    while (this->m_hitCapacity < count) {
        this->m_hitCapacity *= 2;
    }

    this->m_hitRecs = new (__FILE__, __LINE__) M2HitRec[this->m_hitCapacity];
    this->m_hitOrder = new (__FILE__, __LINE__) uint32_t[this->m_hitCapacity];
}

int32_t CM2Scene::SortHitNear(uint32_t a, uint32_t b, const void* param) {
    const M2HitRec* recs = static_cast<const M2HitRec*>(param);
    const M2HitRec* recA = &recs[a];
    const M2HitRec* recB = &recs[b];

    if (recB->m_interval.l > recA->m_interval.l) {
        return -1;
    }

    if (recB->m_interval.l < recA->m_interval.l) {
        return 1;
    }

    if (recB->m_interval.h > recA->m_interval.h) {
        return -1;
    }

    if (recB->m_interval.h < recA->m_interval.h) {
        return 1;
    }

    if (b > a) {
        return -1;
    }

    return b < a;
}

void CM2Scene::SetProjectTextureCallback(void (*callback)(const CAaBox&, const CImVector&, int32_t, void*, int32_t), void* param) {
    this->m_projectTextureCallback = callback;
    this->m_projectTextureParam = param;
}

CM2Model* CM2ModelHeap::New() {
    uint32_t handle;
    void* memory = nullptr;

    if (!ObjectAlloc(this->m_heapId, &handle, &memory, false)) {
        return nullptr;
    }

    CM2Model* model = memory ? new (memory) CM2Model() : nullptr;
    model->m_handle = handle;
    model->m_number = ++this->m_created;

    return model;
}

int32_t CM2Scene::ComputeRayDirAndLen(const C3Vector& start, const C3Vector& end, float t, float* length, C3Vector* dir) {
    if (t >= 0.0000099999997f) {
        float dx = end.x - start.x;
        float dy = end.y - start.y;
        float dz = end.z - start.z;
        float len = CMath::sqrt_(dx * dx + dz * dz + dy * dy);
        *length = len;

        if (len >= 0.0000099999997f) {
            float inv = 1.0f / len;
            dir->x = dx * inv;
            dir->y = dy * inv;
            dir->z = inv * dz;
            return 1;
        }
    }

    for (CM2Model* model = this->m_hitList; model; model = model->m_hitTestNext) {
        *model->m_hitTestPrev = nullptr;
        model->m_hitTestPrev = nullptr;
    }

    STORM_ASSERT(!m_hitList);
    this->m_flags &= ~CM2Scene::SCENE_FLAGS::HIT_TEST_ACTIVE;

    return 0;
}

uint32_t CM2Scene::SphereTestModels(const C3Vector& start, const C3Vector& dir, float length, int32_t frameCheck) {
    uint32_t count = 0;

    for (CM2Model* model = this->m_hitList; model; model = model->m_hitTestNext) {
        *model->m_hitTestPrev = nullptr;
        model->m_hitTestPrev = nullptr;

        if (!(model->m_runtimeFlags & M2_FLAGS::M2_INITIALIZED) || model->m_frameStamp == 0xFFFFFFFF) {
            continue;
        }

        if (frameCheck && model->m_frameStamp != this->m_frameStamp) {
            if (model->m_hitTestMode != CM2Model::HIT_TEST_COLLISION || model->m_attachParent) {
                continue;
            }

            model->m_matrixF4 = model->m_worldTransform * this->m_view;
        }

        // The file of an extra model has the bounds of one pose alone.
        const CM2Model& bounded = model->IsExtraModel() ? *model->m_attachParent : *model;
        const ModelData& data = bounded.m_shared->Model();
        const std::span<const ModelSequence> sequences = data.skeleton->sequences;
        const uint32_t sequence = bounded.m_bones->sequence.m_sequenceIndex;
        const CAaBox* bounds = &data.bounds;
        float boundsRadius = data.radius;

        if (model->m_hitTestMode == CM2Model::HIT_TEST_COLLISION) {
            bounds = &data.collisionBounds;
            boundsRadius = data.collisionRadius;
        } else if (sequence < sequences.size()) {
            bounds = &data.SequenceBounds(sequence);
            boundsRadius = sequences[sequence].radius;
        }

        if (fabsf(boundsRadius) < 0.00000023841858f) {
            continue;
        }

        const C44Matrix& matrix = model->m_matrixF4;
        C3Vector center((bounds->t.x + bounds->b.x) * 0.5f, (bounds->t.y + bounds->b.y) * 0.5f, 0.5f * (bounds->t.z + bounds->b.z));
        C3Vector position = center * matrix;
        float vx = position.x - start.x;
        float vy = position.y - start.y;
        float vz = position.z - start.z;
        float proj = dir.x * vx + dir.z * vz + dir.y * vy;
        float px = dir.x * proj - vx;
        float py = dir.y * proj - vy;
        float pz = dir.z * proj - vz;
        float radiusSq = boundsRadius * ((matrix.a2 * matrix.a2 + matrix.a1 * matrix.a1 + matrix.a0 * matrix.a0) * boundsRadius);
        float distSq = px * px + py * py + pz * pz;

        if (distSq > radiusSq) {
            continue;
        }

        float halfSq = radiusSq - distSq;

        if (proj < 0.0f && proj * proj > halfSq) {
            continue;
        }

        float over = proj - length;

        if (over > 0.0f && over * over > halfSq) {
            continue;
        }

        float half = CMath::sqrt_(halfSq);
        float tNear = proj - half;

        if ((tNear >= 0.0f ? tNear : 0.0f) > length) {
            tNear = length;
        } else if (tNear < 0.0f) {
            tNear = 0.0f;
        }

        float tFar = proj + half;

        if ((tFar >= 0.0f ? tFar : 0.0f) > length) {
            tFar = length;
        } else if (tFar < 0.0f) {
            tFar = 0.0f;
        }

        M2HitRec* rec = &this->m_hitRecs[count];
        rec->m_interval.l = tNear;
        rec->m_model = model;
        rec->m_interval.h = tFar;
        rec->m_priority = model->m_hitTestGroup;
        this->m_hitOrder[count] = count;
        count++;
    }

    return count;
}

M2HitRec* CM2Scene::IntersectHitTestTriangles(const uint16_t* indices, const uint16_t* end, uint32_t vertexStart, const C3Vector& start, uint32_t pass, M2HitRec* rec, float& t, M2HitRec* best) {
    for (; indices < end; indices += 3) {
        const C3Vector& v0 = this->m_hitVerts[indices[0] - vertexStart];
        const C3Vector& v1 = this->m_hitVerts[indices[1] - vertexStart];
        const C3Vector& v2 = this->m_hitVerts[indices[2] - vertexStart];
        float det = (v2.y - v0.y) * (v1.x - v0.x) - (v2.x - v0.x) * (v1.y - v0.y);

        if (fabsf(det) < 0.0000099999997f) {
            continue;
        }

        float inv = 1.0f / det;
        float ax = v1.x - start.x;
        float ay = v1.y - start.y;
        float bx = v2.x - start.x;
        float by = v2.y - start.y;
        float w0 = (by * ax - bx * ay) * inv;

        if (w0 < 0.0f) {
            continue;
        }

        float cy = v0.y - start.y;
        float cx = v0.x - start.x;
        float w1 = (bx * cy - by * cx) * inv;

        if (w1 < 0.0f) {
            continue;
        }

        float w2 = inv * (ay * cx - ax * cy);

        if (w2 < 0.0f) {
            continue;
        }

        float z = w1 * v1.z + w2 * v2.z + v0.z * w0;

        if (z >= 0.0f && ((pass && (!best || best->m_priority != rec->m_priority)) || z <= t)) {
            t = z;
            best = rec;
        }
    }

    return best;
}

void CM2Scene::TransformHitTestVerticesBlend(const CM2Model* model, std::span<const ModelVertex> vertices, int32_t normals, const C3Vector& dir, float d) {
    C3Vector* out = this->m_hitVerts;
    C44Matrix matrix;
    const ModelVertex* last = nullptr;

    for (const ModelVertex& vertex : vertices) {
        if (!last || !M2SameBones(vertex, *last)) {
            M2BlendBoneMatrices(model->m_boneMatrices, vertex, &matrix);
        }

        last = &vertex;
        C3Vector p = vertex.position * matrix;

        if (normals) {
            p.x = vertex.normal.z * matrix.c0 + vertex.normal.y * matrix.b0 + vertex.normal.x * matrix.a0 + p.x;
            p.y = vertex.normal.z * matrix.c1 + vertex.normal.y * matrix.b1 + vertex.normal.x * matrix.a1 + p.y;
            p.z = vertex.normal.z * matrix.c2 + vertex.normal.y * matrix.b2 + vertex.normal.x * matrix.a2 + p.z;
        }

        float dist = dir.z * p.z + dir.y * p.y + dir.x * p.x - d;
        out->x = p.x - dir.x * dist;
        out->y = p.y - dir.y * dist;
        out->z = dist;
        out++;
    }
}

void CM2Scene::TransformHitTestVertices(const CM2Model* model, std::span<const ModelVertex> vertices, const ModelSection& section, int32_t normals, const C3Vector& dir, float d) {
    C3Vector* out = this->m_hitVerts;

    for (const ModelVertex& vertex : vertices) {
        const C44Matrix& matrix = model->m_boneMatrices[section.boneInfluences ? vertex.bones[0] : section.bone];
        C3Vector p = vertex.position * matrix;

        if (normals) {
            p.x = matrix.c0 * vertex.normal.z + matrix.b0 * vertex.normal.y + vertex.normal.x * matrix.a0 + p.x;
            p.y = matrix.c1 * vertex.normal.z + matrix.b1 * vertex.normal.y + matrix.a1 * vertex.normal.x + p.y;
            p.z = matrix.c2 * vertex.normal.z + matrix.b2 * vertex.normal.y + matrix.a2 * vertex.normal.x + p.z;
        }

        float dist = dir.z * p.z + dir.y * p.y + dir.x * p.x - d;
        out->x = p.x - dir.x * dist;
        out->y = p.y - dir.y * dist;
        out->z = dist;
        out++;
    }
}

M2HitRec* CM2Scene::HitTestGeometry(const CM2Model* model, uint32_t pass, const C3Vector& dir, float d, const C3Vector& start, M2HitRec* rec, float& t, M2HitRec* best) {
    const ModelData& data = model->m_shared->Model();
    const ModelSkin& skin = *model->m_shared->GetSkin();
    const ModelGeometryStore& geometry = *model->m_shared->GetGeometry();
    const ModelDraws& draws = model->m_shared->GetDraws();
    const bool byFile = ModelFilePrograms::WasTaken(*model);

    // The batches as the file has them: those the drawing merges into another are among them, and count.
    for (const ModelBatch& batch : skin.batches) {
        if (batch.layer || (batch.flags & ModelBatch::F_NO_HIT_TEST)) {
            continue;
        }

        // What nothing draws is not hit: a click would land on a surface the player does not see. Asked of the batch that draws
        // it; one drawn as a part of another has no answer of its own and is hit.
        const uint32_t drawn = draws.numbers[&batch - skin.batches.data()];

        if (!byFile && drawn != ModelDraws::NONE && draws.leftOut[drawn]) {
            continue;
        }

        const ModelFileMaterial& material = data.materials[batch.material];

        if (model->m_hitTestMode == CM2Model::HIT_TEST_NON_OPAQUE && material.blend == M2BLEND_OPAQUE) {
            continue;
        }

        if (model->m_hitTestMode == CM2Model::HIT_TEST_OPAQUE && material.blend != M2BLEND_OPAQUE && !(material.flags & ModelFileMaterial::F_HIT_TEST_BLENDED)) {
            continue;
        }

        if (!model->m_skinSections[batch.section] || model->GetFileBatchAlpha(batch) <= 0.0f) {
            continue;
        }

        const ModelSection& section = skin.sections[batch.section];

        if (section.vertexCount > this->m_hitVertCapacity) {
            delete[] this->m_hitVerts;

            if (!this->m_hitVertCapacity) {
                this->m_hitVertCapacity = 1;
            }

            while (this->m_hitVertCapacity < section.vertexCount) {
                this->m_hitVertCapacity *= 2;
            }

            this->m_hitVerts = new (__FILE__, __LINE__) C3Vector[this->m_hitVertCapacity];
        }

        const std::span<const ModelVertex> vertices = geometry.Vertices().subspan(section.firstVertex, section.vertexCount);

        if (section.boneInfluences <= 1) {
            this->TransformHitTestVertices(model, vertices, section, pass, dir, d);
        } else {
            this->TransformHitTestVerticesBlend(model, vertices, pass, dir, d);
        }

        const std::span<const uint16_t> indices = geometry.Indices().subspan(section.firstIndex, section.indexCount);
        best = this->IntersectHitTestTriangles(indices.data(), indices.data() + indices.size(), section.firstVertex, start, pass, rec, t, best);
    }

    return best;
}

M2HitRec* CM2Scene::HitTestCollision(const CM2Model* model, uint32_t pass, const C3Vector& dir, float d, const C3Vector& start, M2HitRec* rec, float& t, M2HitRec* best) {
    const ModelData& data = model->m_shared->Model();
    const std::span<const C3Vector> positions = data.collisionPositions;
    const std::span<const uint16_t> indices = data.collisionIndices;

    if (positions.size() > this->m_hitVertCapacity) {
        delete[] this->m_hitVerts;

        if (!this->m_hitVertCapacity) {
            this->m_hitVertCapacity = 1;
        }

        while (this->m_hitVertCapacity < positions.size()) {
            this->m_hitVertCapacity *= 2;
        }

        this->m_hitVerts = new (__FILE__, __LINE__) C3Vector[this->m_hitVertCapacity];
    }

    for (size_t i = 0; i < positions.size(); i++) {
        C3Vector p = positions[i] * model->m_matrixF4;
        C3Vector* out = &this->m_hitVerts[i];
        float dist = dir.y * p.y + dir.x * p.x + dir.z * p.z - d;
        out->x = p.x - dir.x * dist;
        out->y = p.y - dir.y * dist;
        out->z = dist;
    }

    return this->IntersectHitTestTriangles(indices.data(), indices.data() + indices.size(), 0, start, pass, rec, t, best);
}

void* CM2Scene::EndHitTest(const C3Vector& start, const C3Vector& end, float& t, int32_t twoPass) {
    STORM_ASSERT(IsHitTesting());

    C3Vector dir(0.0f, 0.0f, 0.0f);
    float length;

    if (!this->ComputeRayDirAndLen(start, end, t, &length, &dir)) {
        return nullptr;
    }

    this->AllocateSpaceForHitList();

    uint32_t count = this->SphereTestModels(start, dir, length, 1);
    M2HeapSort(&CM2Scene::SortHitNear, this->m_hitOrder, count, this->m_hitRecs);

    M2HitRec* best = nullptr;
    float d = start.z * dir.z + start.y * dir.y + start.x * dir.x;
    float tMax = length;

    if (t < 1.0f) {
        tMax = t * length;
    }

    for (uint32_t pass = 0; ;) {
        for (uint32_t i = 0; i < count; i++) {
            M2HitRec* rec = &this->m_hitRecs[this->m_hitOrder[i]];

            if (pass) {
                if (best && (best->m_priority > rec->m_priority || (best->m_priority == rec->m_priority && tMax <= rec->m_interval.l))) {
                    continue;
                }
            } else if (tMax <= rec->m_interval.l) {
                break;
            }

            if (rec->m_model->m_hitTestMode == CM2Model::HIT_TEST_COLLISION) {
                best = this->HitTestCollision(rec->m_model, pass, dir, d, start, rec, tMax, best);
            } else {
                best = this->HitTestGeometry(rec->m_model, pass, dir, d, start, rec, tMax, best);
            }
        }

        if (best || !twoPass || ++pass >= 2) {
            break;
        }

        tMax = length;
    }

    STORM_ASSERT(!m_hitList);
    this->m_flags &= ~CM2Scene::SCENE_FLAGS::HIT_TEST_ACTIVE;

    if (!best) {
        return nullptr;
    }

    t = tMax / length;

    void* owner = nullptr;

    for (CM2Model* model = best->m_model; model; model = model->m_attachParent) {
        if (model->m_hitTestOwner != reinterpret_cast<void*>(static_cast<intptr_t>(-1))) {
            owner = model->m_hitTestOwner;
            break;
        }
    }

    this->m_lastHit = *best;
    this->m_lastHitOwner = owner;

    return owner;
}

void* CM2Scene::EndHitTestCollisionWorld(const C3Vector& start, const C3Vector& end, float& t) {
    STORM_ASSERT(IsHitTesting());

    C3Vector dir(0.0f, 0.0f, 0.0f);
    float length;

    if (!this->ComputeRayDirAndLen(start, end, t, &length, &dir)) {
        return nullptr;
    }

    this->AllocateSpaceForHitList();

    C3Vector viewStart = start * this->m_view;
    C33Matrix rotation(this->m_view);
    C3Vector viewDir(rotation.a0 * dir.x + rotation.b0 * dir.y + rotation.c0 * dir.z, rotation.c1 * dir.z + rotation.b1 * dir.y + rotation.a1 * dir.x, dir.y * rotation.b2 + dir.z * rotation.c2 + dir.x * rotation.a2);
    float viewLength = CMath::sqrt_(this->m_view.a2 * this->m_view.a2 + this->m_view.a1 * this->m_view.a1 + this->m_view.a0 * this->m_view.a0) * length;

    uint32_t count = this->SphereTestModels(viewStart, viewDir, viewLength, 0);
    M2HeapSort(&CM2Scene::SortHitNear, this->m_hitOrder, count, this->m_hitRecs);

    float tMax = length;

    if (t < 1.0f) {
        tMax = length * t;
    }

    M2HitRec* best = nullptr;

    for (uint32_t i = 0; i < count; i++) {
        M2HitRec* rec = &this->m_hitRecs[this->m_hitOrder[i]];

        if (tMax <= rec->m_interval.l) {
            break;
        }

        CM2Model* model = rec->m_model;
        const ModelData& data = model->m_shared->Model();

        if (model->m_hitTestMode != CM2Model::HIT_TEST_COLLISION) {
            continue;
        }

        C44Matrix inverse = model->m_worldTransform.Inverse(model->m_worldTransform.Determinant());
        C3Vector localStart = start * inverse;
        C3Vector localEnd = end * inverse;

        C3Ray ray;
        float dx = localEnd.x - localStart.x;
        float dy = localEnd.y - localStart.y;
        float dz = localEnd.z - localStart.z;
        float invLength = 1.0f / CMath::sqrt_(dy * dy + dz * dz + dx * dx);
        ray.origin = localStart;
        ray.dir.x = dx * invLength;
        ray.dir.y = dy * invLength;
        ray.dir.z = invLength * dz;

        const uint16_t* indices = data.collisionIndices.data();
        const uint16_t* const indicesEnd = indices + data.collisionIndices.size();

        for (; indices < indicesEnd; indices += 3) {
            float hitT;

            if (NTempest::Intersect(ray, data.collisionPositions.data(), indices, &hitT, nullptr, 0.000001f) && hitT >= 0.0f) {
                float dist = hitT * invLength * length;

                if (tMax >= dist) {
                    tMax = dist;
                    best = rec;
                }
            }
        }
    }

    STORM_ASSERT(!m_hitList);
    this->m_flags &= ~CM2Scene::SCENE_FLAGS::HIT_TEST_ACTIVE;

    if (!best) {
        return nullptr;
    }

    t = tMax / length;

    return best->m_model->m_hitTestOwner;
}

void CM2Scene::SetProjectPositionCallback(int32_t (*callback)(const C3Vector&, float&, void*), void* param) {
    this->m_projectPositionCallback = callback;
    this->m_projectPositionParam = param;
    ParticleSystemManager::SetProjectCallback(callback, param);
}

void CM2ModelHeap::Delete(CM2Model* model) {
    model->~CM2Model();
    ObjectFree(this->m_heapId, model->m_handle);
}

CM2Model* CM2Scene::CreateModelIfThere(FileKey file) {
    CM2Shared* const shared = this->m_cache->CreateShared(file, 0);

    if (!shared) {
        return nullptr;
    }

    CM2Model* const model = this->CreateModel(file, 0);
    shared->Release();
    return model;
}

CM2Model* CM2Scene::CreateModel(FileKey file, uint32_t flags) {
    if (!file.IsNumber() && !file.GetName()) {
        return nullptr;
    }

    CM2Shared* shared = this->m_cache->CreateShared(file, flags);

    // For an empty name too: most callers use what they are given without a look.
    if (!shared) {
        shared = this->m_cache->CreateShared("Spells\\ErrorCube.mdx", 0);
    }

    CM2Model* model = nullptr;

    if (shared) {
        STORM_ASSERT(g_modelPool);
        model = g_modelPool->New();

        if (model && !model->Initialize(this, shared, nullptr, flags)) {
            g_modelPool->Delete(model);
            model = nullptr;
        }

        shared->Release();
    }

    return model;
}

CM2Model* CM2Scene::DuplicateModel(CM2Model* source, uint32_t flags) {
    if (!source) {
        return nullptr;
    }

    STORM_ASSERT(g_modelPool);
    CM2Model* model = g_modelPool->New();

    if (model && !model->Initialize(this, &source->m_shared->Whole(), source, flags)) {
        CM2ModelHeap* heap = g_modelPool;
        model->~CM2Model();
        ObjectFree(heap->m_heapId, model->m_handle);
        return nullptr;
    }

    return model;
}

CM2Scene::CM2Scene(CM2Cache* cache) {
    this->m_float18 = 0.0f;
    this->m_refCount = 1;
    this->m_cache = cache;
    this->m_modelList = nullptr;
    this->m_time = 0;
    this->m_frameStamp = 0;
    this->m_flags = CM2Scene::SCENE_FLAGS::NONE;
    this->m_lightList = nullptr;
    this->m_lightGrid = nullptr;
    this->m_animateList = nullptr;
    this->m_drawList = nullptr;
    this->m_particleList = nullptr;
    this->m_projectTextureCallback = nullptr;
    this->m_projectPositionCallback = nullptr;
    this->m_hitList = nullptr;
    this->m_hitRecs = nullptr;
    this->m_hitOrder = nullptr;
    this->m_hitCapacity = 0;
    this->m_hitVerts = nullptr;
    this->m_hitVertCapacity = 0;
    this->m_liquidTypeId = 0;
    CM2Scene::s_optFlags = 0;
    this->m_passMask = 0xFFFFFFFF;
}

CM2Scene::~CM2Scene() {
    for (CM2Model* model = this->m_modelList; model; model = this->m_modelList) {
        while (model->Release()) {
        }
    }

    delete[] this->m_lightGrid;
    delete[] this->m_hitRecs;
    delete[] this->m_hitOrder;
    delete[] this->m_hitVerts;
}

void CM2Scene::Release() {
    STORM_ASSERT((int) m_refCount > 0);

    if (this->m_refCount-- == 1) {
        delete this;
    }
}
