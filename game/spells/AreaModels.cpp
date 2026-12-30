#include "game/spells/AreaModels.h"
#include <algorithm>
#include <cmath>
#include <memory>
#include <utility>
#include "engine/console/ConsoleVar.h"
#include "engine/math/C2Vector.h"
#include "engine/math/C44Matrix.h"
#include "engine/math/crandom.h"
#include "engine/math/geometry/CAaBox.h"
#include "engine/math/geometry/CAaSphere.h"
#include "engine/models/M2Model.h"
#include "engine/models/M2Scene.h"
#include "game/entities/movement/Movement_C.h"
#include "game/entities/units/Types.h"
#include "game/sound/SoundInterface2.h"
#include "game/world/World.h"
#include "game/world/map/CMap.h"
#include "game/world/time/FrameTime.h"

namespace {

constexpr float TWO_PI = 6.2831853f;
/// The ground is looked for from this much over the middle, or from under the roof, to as far under it.
constexpr float LOOK_UP = 16.666666f;
constexpr float LOOK_DOWN = 33.333332f;
constexpr float START_UP = 0.16666667f;
/// The points of one rain, and its copies at one time: a row may ask for thousands.
constexpr size_t MOST_COPIES = 256;
/// A frame that took longer brings down no more than this one.
constexpr float LONGEST_FRAME = 0.06666667f;
/// A copy anywhere waits up to this long, so that those of one frame do not move as one.
constexpr float LONGEST_WAIT_MS = 510.0f;
/// A model that is not there by then never comes.
constexpr uint32_t GIVE_UP_MS = 60000;
/// One sound of a copy in so many is heard.
constexpr uint32_t SOUNDS_FOR_ONE = 4;
constexpr size_t NO_POINT = SIZE_MAX;

struct ReleaseModel {
    void operator()(CM2Model* model) const {
        model->Release();
    }
};

/// One copy of the model.
struct Copy {
    enum class Phase { Waits, Opens, Holds, Goes, Over };

    uint32_t id = 0;
    size_t point = NO_POINT;
    C3Vector place;
    std::unique_ptr<CM2Model, ReleaseModel> model;
    uint32_t made = 0;
    uint32_t start = 0;
    Phase phase = Phase::Waits;

    void Play(uint32_t animation, Phase next) {
        this->phase = next;
        this->model->SetBoneSequence(M2_KEY_BONE_NONE, animation, M2_RANDOM_VARIATION, 0, 1.0f, 1, 1);
    }

    void Go() {
        if (this->phase == Phase::Goes || this->phase == Phase::Over) {
            return;
        }

        if (this->phase != Phase::Waits && this->model->IsLoaded(0, 0) && this->model->HasSequence(ANIM_EFFECT_DECAY)) {
            this->Play(ANIM_EFFECT_DECAY, Phase::Goes);
        } else {
            this->phase = Phase::Over;
        }
    }
};

bool IsTime(uint32_t now, uint32_t time) {
    return static_cast<int32_t>(now - time) >= 0;
}

struct Rain {
    uint32_t id = 0;
    AreaModels::Asked asked;
    CMapEntity* entity = nullptr;
    std::vector<C2Vector> points;
    size_t nextPoint = 0;
    float due = 0.0f; // the part of a copy that is still to come
    uint32_t cameDown = 0;
    bool isStopped = false;
    C44Matrix frame; // that of the transport
    std::vector<std::unique_ptr<Copy>> copies;

    ~Rain() {
        if (this->entity) {
            World::ObjectDestroy(this->entity);
        }
    }

    void MakePoints();
    void MoveOnMap();
    void Follow();
    void Place(bool isVisible);
    void Add(size_t point);
    void BringDown();
    bool Update();

    bool StaysUntilTheEnd() const {
        return this->asked.lasts && this->asked.rate <= 0.0f && !this->asked.lifeMs;
    }

    C3Vector OnMap(const C3Vector& place) const {
        return this->asked.transport ? place * this->frame : place;
    }

    Copy* Find(uint32_t copy) {
        const auto found = std::find_if(this->copies.begin(), this->copies.end(), [&](const auto& one) { return one->id == copy; });
        return found != this->copies.end() ? found->get() : nullptr;
    }
};

std::vector<std::unique_ptr<Rain>> s_rains;
uint32_t s_lastRain = 0;
uint32_t s_soundsAsked = 0;

Rain* Find(uint32_t rain) {
    const auto found = std::find_if(s_rains.begin(), s_rains.end(), [&](const auto& one) { return one->id == rain; });
    return found != s_rains.end() ? found->get() : nullptr;
}

/// How much of a rain the player asks for: a tenth at least.
float Thickness() {
    const CVar* const level = CVar::Lookup("spellEffectLevel");
    return level ? static_cast<float>(level->m_intValue) / 9.0f * 0.9f + 0.1f : 1.0f;
}

/// The number of a rain and that of its copy, as the model gives them back.
uint64_t NumberOf(const Rain& rain, const Copy& copy) {
    return static_cast<uint64_t>(rain.id) << 32 | copy.id;
}

void OnEvent(CM2Model*, uint32_t, uint32_t eventId, uint32_t data, const C3Vector* position, uint32_t, uint64_t) {
    if (++s_soundsAsked % SOUNDS_FOR_ONE == 0 && eventId == M2_EVENT_ID::PlaySoundKit_SND) {
        SI2::PlaySoundKit(data, position, nullptr, nullptr, 0, nullptr, 1, 0);
    }
}

/// An animation came to its end.
void OnSequence(CM2Model* model, uint32_t, uint32_t, int32_t interrupted, uint32_t, uint64_t number) {
    Rain* const rain = interrupted ? nullptr : Find(static_cast<uint32_t>(number >> 32));
    Copy* const copy = rain ? rain->Find(static_cast<uint32_t>(number)) : nullptr;

    if (!copy) {
        return;
    }

    if (copy->phase == Copy::Phase::Goes) {
        copy->phase = Copy::Phase::Over; // the next frame takes it: the model is at work
    } else if (rain->asked.lifeMs || (rain->StaysUntilTheEnd() && !rain->isStopped)) {
        const uint32_t held = model->HasSequence(ANIM_EFFECT_HOLD) ? static_cast<uint32_t>(ANIM_EFFECT_HOLD) : static_cast<uint32_t>(ANIM_STAND);
        copy->Play(held, Copy::Phase::Holds);
    } else {
        copy->Go();
    }
}

int32_t OnRender(void* param, uint32_t flags, uint64_t, uintptr_t) {
    static_cast<Rain*>(param)->Place((flags & MAP_OBJECT_FUNC_VISIBLE) != 0);
    return 1;
}

void Rain::MakePoints() {
    const float radius = this->asked.radius;
    const float step = this->asked.spacing;

    if (step > 0.0f && radius > 0.0f) {
        const float turn = CRandom::ufloat_(g_rndSeed) * TWO_PI;
        const C2Vector along(std::cos(turn) * step, std::sin(turn) * step);
        const float first = CRandom::ufloat_(g_rndSeed);
        const float second = CRandom::ufloat_(g_rndSeed);
        // One more on each side for the move; of a very fine grid the middle is enough to choose from.
        const int32_t most = static_cast<int32_t>(std::min(radius / step, 64.0f)) + 2;

        for (int32_t row = -most; row <= most; row++) {
            for (int32_t column = -most; column <= most; column++) {
                const float a = static_cast<float>(row) + first;
                const float b = static_cast<float>(column) + second;
                const C2Vector point(along.x * a - along.y * b, along.y * a + along.x * b);

                if (point.x * point.x + point.y * point.y <= radius * radius) {
                    this->points.push_back(point);
                }
            }
        }
    }

    if (this->points.empty()) {
        this->points.emplace_back(0.0f, 0.0f);
    }

    for (size_t left = this->points.size(); left > 1; left--) {
        std::swap(this->points[left - 1], this->points[CRandom::uint32_(g_rndSeed) % left]);
    }

    const size_t wanted = static_cast<size_t>(std::ceil(static_cast<float>(this->points.size()) * Thickness()));
    this->points.resize(std::clamp<size_t>(wanted, 1, std::min(this->points.size(), MOST_COPIES)));
}

/// Tells the map where the rain is: its models stand high over the ground, and are drawn as long as this ball is in sight.
void Rain::MoveOnMap() {
    const C3Vector middle = this->OnMap(this->asked.place);
    C44Matrix transform;
    transform.d0 = middle.x;
    transform.d1 = middle.y;
    transform.d2 = middle.z;
    CAaSphere sphere;
    sphere.c = C3Vector(0.0f, 0.0f, 0.0f);
    sphere.r = this->asked.radius + LOOK_UP;
    CAaBox box = sphere.Box();
    CMap::ObjectUpdate(this->entity, transform, box, sphere, sphere.c, false, 0xFFFFFFFF);
}

/// Takes the place of the transport. Once it is gone, the rain stays where it was.
void Rain::Follow() {
    C44Matrix now;

    if (!this->asked.transport || !MovementGetTransportMtxSafe(this->asked.transport, &now)) {
        return;
    }

    this->frame = now;

    if (this->entity) {
        this->MoveOnMap();
    }
}

void Rain::Place(bool isVisible) {
    for (const std::unique_ptr<Copy>& copy : this->copies) {
        if (copy->phase == Copy::Phase::Waits) {
            continue;
        }

        CM2Model& model = *copy->model;
        model.SetAnimating(1);
        const uint32_t drawn = M2_FLAGS::M2_DRAW_ENABLED | M2_FLAGS::M2_PARTICLES_ENABLED;
        model.m_runtimeFlags = isVisible ? model.m_runtimeFlags | drawn : model.m_runtimeFlags & ~drawn;
        model.SetWorldTransform(copy->place, this->asked.facing, this->asked.scale);

        if (this->asked.transport) {
            model.m_worldTransform *= this->frame;
        }
    }
}

/// @param point  of the grid; NO_POINT: anywhere
void Rain::Add(size_t point) {
    C2Vector away(0.0f, 0.0f);

    if (point != NO_POINT) {
        away = this->points[point];
    } else {
        const float share = CRandom::ufloat_(g_rndSeed);
        const C2Vector direction = CRandom::C2Vector_(g_rndSeed);
        away = C2Vector(share * direction.x * this->asked.radius, share * direction.y * this->asked.radius);
    }

    // Up from the middle and aside, no further than a wall or a roof, then down.
    constexpr uint32_t SOLID = WORLD_QUERY_COLLISION_MASK | WORLD_QUERY_LIQUID;
    const C3Vector middle = this->OnMap(this->asked.place);
    const C3Vector from(middle.x, middle.y, middle.z + START_UP);
    C3Vector over(middle.x + away.x, middle.y + away.y, middle.z + LOOK_UP);
    C3Vector hit;
    float share = 1.0f;

    if (World::Intersect(from, over, &hit, &share, SOLID, nullptr)) {
        over = from + (over - from) * (share * 0.95f);
    }

    std::unique_ptr<Copy> copy = std::make_unique<Copy>();
    copy->id = ++this->cameDown;
    copy->point = point;
    copy->place = this->asked.place;
    share = 1.0f;

    if (World::Intersect(over, C3Vector(over.x, over.y, over.z - LOOK_DOWN), &hit, &share, SOLID, nullptr)) {
        copy->place = this->asked.transport ? hit * this->frame.AffineInverse() : hit;
    }

    copy->model.reset(World::s_m2Scene->CreateModel(this->asked.file, 0));

    if (!copy->model) {
        return;
    }

    copy->model->SetFadeAlpha(this->asked.seen);
    copy->model->SetEventCallback(&OnEvent, 0);
    copy->model->SetSequenceCallback(&OnSequence, NumberOf(*this, *copy));
    copy->made = FrameTime::s_curTimeMs;
    copy->start = copy->made + (point == NO_POINT ? static_cast<uint32_t>(CRandom::ufloat_(g_rndSeed) * LONGEST_WAIT_MS) : 0);
    this->copies.push_back(std::move(copy));
}

/// The copies this frame has to bring.
void Rain::BringDown() {
    const bool isAnywhere = this->points.empty();

    if (!isAnywhere && this->copies.size() >= this->points.size()) {
        return;
    }

    if (this->asked.rate > 0.0f) {
        this->due += std::min(FrameTime::s_tickTimeSec, LONGEST_FRAME) * this->asked.rate;
    } else {
        this->due = static_cast<float>(this->points.size());
    }

    for (; this->due >= 1.0f; this->due -= 1.0f) {
        if (isAnywhere) {
            if (this->copies.size() < MOST_COPIES) {
                this->Add(NO_POINT);
            }

            continue;
        }

        // The next point where nothing stands. When there is none, what is due is not kept for later.
        size_t tried = 0;

        while (tried < this->points.size() && std::any_of(this->copies.begin(), this->copies.end(), [&](const auto& copy) { return copy->point == this->nextPoint; })) {
            this->nextPoint = (this->nextPoint + 1) % this->points.size();
            tried++;
        }

        if (tried == this->points.size()) {
            this->due = 0.0f;
            break;
        }

        this->Add(this->nextPoint);
        this->nextPoint++;

        if (this->nextPoint == this->points.size()) {
            this->nextPoint = 0;

            if (!this->asked.lasts) {
                this->isStopped = true;
                break;
            }
        }
    }
}

/// @return false once nothing of it is left
bool Rain::Update() {
    const uint32_t now = FrameTime::s_curTimeMs;
    this->Follow();

    if (!this->isStopped) {
        this->BringDown();
    }

    for (const std::unique_ptr<Copy>& copy : this->copies) {
        if (copy->model->IsRefused() || (!copy->model->IsLoaded(0, 0) && IsTime(now, copy->made + GIVE_UP_MS))) {
            copy->phase = Copy::Phase::Over;
        } else if (copy->phase == Copy::Phase::Waits) {
            if (IsTime(now, copy->start)) {
                copy->Play(ANIM_STAND, Copy::Phase::Opens);
            }
        } else if (this->asked.lifeMs ? IsTime(now, copy->start + this->asked.lifeMs) : this->isStopped && this->StaysUntilTheEnd()) {
            copy->Go();
        }
    }

    std::erase_if(this->copies, [](const auto& copy) { return copy->phase == Copy::Phase::Over; });
    return !this->isStopped || !this->copies.empty();
}

} // namespace

bool AreaModels::HasNoEnd(const Asked& asked) {
    return !asked.lasts && asked.rate > 0.0f && asked.spacing <= 0.0f;
}

uint32_t AreaModels::Start(const Asked& asked) {
    if (HasNoEnd(asked)) {
        return 0;
    }

    std::unique_ptr<Rain> rain = std::make_unique<Rain>();
    rain->id = ++s_lastRain;
    rain->asked = asked;
    rain->Follow();

    if (asked.spacing > 0.0f || asked.rate <= 0.0f) {
        rain->MakePoints();
    } else {
        rain->asked.rate *= Thickness();
    }

    rain->entity = CMap::ObjectCreate(nullptr, &OnRender, rain.get(), 0, 0, MAP_OBJECT_CREATE_FLAG_NO_BLOB_SHADOW | MAP_OBJECT_CREATE_FLAG_ALWAYS_ANIMATE | MAP_OBJECT_CREATE_FLAG_LINK_MULTIPLE_WMO_GROUPS);
    rain->MoveOnMap();
    s_rains.push_back(std::move(rain));
    return s_lastRain;
}

void AreaModels::Stop(uint32_t rain) {
    if (Rain* const found = Find(rain)) {
        found->isStopped = true;
    }
}

uint32_t AreaModels::End(WOWGUID holder, const std::function<bool(const Origin&)>& isOver) {
    uint32_t count = 0;

    for (const std::unique_ptr<Rain>& rain : s_rains) {
        if (rain->asked.lasts && !rain->isStopped && rain->asked.origin.event && rain->asked.origin.holder == holder && isOver(rain->asked.origin)) {
            rain->isStopped = true;
            count++;
        }
    }

    return count;
}

void AreaModels::Tick() {
    std::erase_if(s_rains, [](const auto& rain) { return !rain->Update(); });
}

void AreaModels::Clear() {
    s_rains.clear();
}

std::vector<AreaModels::Shown> AreaModels::All() {
    std::vector<Shown> all;

    for (const std::unique_ptr<Rain>& rain : s_rains) {
        Shown shown;
        shown.rain = rain->id;
        shown.file = rain->asked.file;
        shown.spellId = rain->asked.origin.spellId;
        shown.points = rain->points.size();
        shown.cameDown = rain->cameDown;
        shown.there = rain->copies.size();
        shown.isStopped = rain->isStopped;

        for (const std::unique_ptr<Copy>& copy : rain->copies) {
            shown.places.push_back(rain->OnMap(copy->place));
        }

        all.push_back(std::move(shown));
    }

    return all;
}
