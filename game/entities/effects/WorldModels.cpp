#include "game/entities/effects/WorldModels.h"
#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>
#include "engine/math/geometry/CAaBox.h"
#include "engine/math/geometry/CAaSphere.h"
#include "engine/models/M2Model.h"
#include "engine/models/M2Scene.h"
#include "engine/models/M2Shared.h"
#include "engine/models/PlayedAnimation.h"
#include "engine/models/data/ModelData.h"
#include "game/data/db2/CreatureLooks.h"
#include "game/entities/appearance/CharacterComponent.h"
#include "game/entities/appearance/CharacterOutfit.h"
#include "game/entities/objects/Object_C.h"
#include "game/entities/units/Types.h"
#include "game/entities/units/UnitFrame.h"
#include "game/entities/units/UnitLook.h"
#include "game/world/World.h"
#include "game/world/map/CMap.h"
#include "game/world/map/MapEntity.h"
#include "game/world/map/MapLoad.h"

namespace WorldModels {

namespace {

/// What is in sight is chosen before the place of this picture is known, by that of the last one: a model is looked for this much around it.
constexpr float SIGHT_MARGIN = 3.0f;
/// Under it, as a sine, the front points straight up or down, and says nothing of the way it looks.
constexpr float LEAST_SLOPE = 0.0001f;
constexpr uint32_t DRAWN = M2_FLAGS::M2_DRAW_ENABLED | M2_FLAGS::M2_PARTICLES_ENABLED;

/// The poses of this picture are about to be made: no model may be made or released.
bool s_isPosing = false;
void (*s_beforeDrawn)() = nullptr;

/// A row of a matrix without its length; `other` for one that has none.
C3Vector Direction(float x, float y, float z, const C3Vector& other) {
    if (!std::isnormal(x * x + y * y + z * z)) {
        return other;
    }

    C3Vector direction(x, y, z);
    direction.Normalize();
    return direction;
}

const CM2Model& RootOf(const CM2Model& model) {
    const CM2Model* root = &model;

    while (root->m_attachParent) {
        root = root->m_attachParent;
    }

    return *root;
}

/// Its bones are where this picture has them, or can be put there now.
bool HasPose(const CM2Model& model) {
    return model.m_frameStamp == model.m_scene->m_frameStamp || (s_isPosing && RootOf(model).m_animatePrev);
}

bool IsLoaded(CM2Model* model) {
    return model && model->IsLoaded(0, 0);
}

/// The world has the unit within the edges of the picture, and has told its models then whether they are drawn.
bool IsInView(const Unit& unit) {
    return unit->m_worldObject && unit->m_worldObject->culled == CMapStaticEntity::CULL_VISIBLE;
}

/// Of a unit that is in view: whether this model, its body or what that sits on, is drawn.
bool IsDrawnInView(const Unit& unit, const CM2Model& model) {
    if (model.m_attachParent) {
        return (model.m_runtimeFlags & M2_FLAGS::M2_ATTACHED_DRAW_ENABLED) != 0;
    }

    if (s_isPosing) {
        return (model.m_runtimeFlags & M2_FLAGS::M2_DRAW_ENABLED) != 0;
    }

    // The scene takes the flag back once it has drawn. What another one brought is the matter of that one.
    return unit->m_worldObject->isShown || unit->m_worldObject->model != &model;
}

float OpacityOf(const Unit& unit) {
    if (!IsLoaded(unit->m_worldModel) || Units::IsBodyKeptHidden(unit)) {
        return 0.0f;
    }

    const bool isInView = IsInView(unit);
    float opacity = 1.0f;

    // With what it sits on.
    for (const CM2Model* model = unit->m_worldModel; model; model = model->m_attachParent) {
        if (isInView && !IsDrawnInView(unit, *model)) {
            return 0.0f;
        }

        opacity *= model->m_fadeAlpha * model->m_baseAlpha;
    }

    return std::clamp(opacity, 0.0f, 1.0f);
}

/// One model, from the moment it is asked for.
class Shown {
    public:
    Shown(uint64_t number, WOWGUID unit, uint32_t display, float scale) : m_number(number), m_unit(unit), m_display(display), m_scale(scale) {
    }

    Shown(const Shown&) = delete;
    Shown& operator=(const Shown&) = delete;

    ~Shown() {
        if (m_component) {
            CCharacterComponent::FreeComponent(m_component);
        }

        if (m_entity) {
            World::ObjectDestroy(m_entity);
        }

        if (m_model) {
            m_model->Release();
        }
    }

    bool IsRead() const {
        return m_step == Step::Read || m_step == Step::Ready;
    }

    void Give(const ModelAnimation& animation) {
        m_animation = animation;
        m_course = PlayedAnimation::Course::Goes;
        m_isAsked = true;

        if (this->IsRead()) {
            this->StartAnimation();
        }
    }

    void Update();
    void Follow();
    void Settle();
    static int32_t OnMap(void* param, uint32_t flags, uint64_t, uintptr_t);

    enum class Step { New, Coming, Read, Ready, Never };

    const uint64_t m_number;
    const WOWGUID m_unit;
    const uint32_t m_display;
    const float m_scale;
    Step m_step = Step::New;
    CM2Model* m_model = nullptr;
    /// What dresses it, if anything does.
    CCharacterComponent* m_component = nullptr;
    CMapEntity* m_entity = nullptr;
    /// Its number is good for nothing any more: it is released at the next Tick.
    bool m_isGone = false;
    bool m_isSeated = false;
    uint32_t m_point = 0;
    C3Vector m_away{ 0.0f, 0.0f, 0.0f };
    /// Where it was put: none before the first Put.
    std::optional<Place> m_place;
    float m_opacity = 1.0f;
    /// That of its look.
    float m_lookOpacity = 1.0f;
    PlayedAnimation m_animation{ ModelAnimation() };
    PlayedAnimation::Course m_course = PlayedAnimation::Course::Quiet;
    /// It was given an animation: until then it stands.
    bool m_isAsked = false;
    bool m_isInSight = false;
    /// In the last picture.
    bool m_isDrawn = false;
    /// In one picture at least.
    bool m_isSeen = false;
    /// The last picture found the point it is seated on, and the model is there.
    bool m_isOnPoint = false;

    private:
    void Make();
    void Dress(const CreatureDisplayRow& row, const CreatureModelRow& body);
    void MoveOnMap();
    void Hide();

    void StartAnimation() {
        m_animation.Start(*m_model, m_isSeen);
        m_isStarted = true;
    }

    /// It was started since the last Follow.
    bool m_isStarted = false;
};

std::vector<std::unique_ptr<Shown>> s_models;

Shown* Find(uint64_t number) {
    const auto found = std::ranges::find_if(s_models, [&](const auto& shown) { return shown->m_number == number && !shown->m_isGone; });
    return found != s_models.end() ? found->get() : nullptr;
}

int32_t Shown::OnMap(void* param, uint32_t flags, uint64_t, uintptr_t) {
    static_cast<Shown*>(param)->m_isInSight = (flags & MAP_OBJECT_FUNC_VISIBLE) != 0;
    return 1;
}

void Shown::Dress(const CreatureDisplayRow& row, const CreatureModelRow& body) {
    CCharacterComponent::ApplyMonsterGeosets(m_model, &row);
    CCharacterComponent::ReplaceMonsterSkin(m_model, &row, &body);
    m_component = CharacterOutfits::DressDisplay(*m_model, row, body, nullptr);
}

void Shown::Make() {
    const CreatureDisplayRow* const row = CreatureLooks::FindDisplay(static_cast<int32_t>(m_display));
    const CreatureModelRow* const body = row ? CreatureLooks::ModelOf(*row) : nullptr;
    m_model = body ? World::s_m2Scene->CreateModelIfThere(body->File()) : nullptr;
    m_step = m_model ? Step::Coming : Step::Never;

    if (m_model) {
        m_lookOpacity = static_cast<float>(row->modelAlpha) / 255.0f;
        this->Dress(*row, *body);
    }
}

/// Between two pictures: takes the model as far as its files are there.
void Shown::Update() {
    // Told again by the map, for one that is too far not at all.
    m_isInSight = false;

    if (m_step == Step::New) {
        this->Make();
    }

    if (m_step == Step::Coming) {
        if (m_model->IsRefused()) {
            m_step = Step::Never;
        } else if (m_model->IsLoaded(0, 0)) {
            m_step = Step::Read;
            this->StartAnimation();
        }
    }

    if (m_step == Step::Read && m_model->IsDrawable(0, 1) && (!m_component || m_component->RenderPrep(0))) {
        m_step = Step::Ready;
    }

    if (m_step == Step::Ready && (m_isSeated || m_place)) {
        this->MoveOnMap();
    }
}

/// Tells the map where the model is looked for in the next picture.
void Shown::MoveOnMap() {
    const Unit unit = m_unit ? Unit::Find(m_unit) : Unit();
    const float scale = unit ? m_scale * Units::GetOwnBodyScale(unit) : m_scale;
    float margin = SIGHT_MARGIN;
    C44Matrix matrix;

    if (!m_isSeated) {
        matrix = m_place->Matrix(scale);
    } else if (m_isOnPoint) {
        matrix = m_model->m_worldTransform;
    } else if (unit) {
        // Somewhere on its unit.
        const UnitLook look = LookOf(unit);
        Place place;
        place.position = look.feet;
        matrix = place.Matrix(scale);
        margin += look.height;
    }

    if (!std::isnormal(scale)) {
        return;
    }

    if (!m_entity) {
        m_entity = CMap::ObjectCreate(m_model, &Shown::OnMap, this, 0, 0, MAP_OBJECT_CREATE_FLAG_NO_BLOB_SHADOW | MAP_OBJECT_CREATE_FLAG_ALWAYS_ANIMATE);
        m_model->SetWorldTransform(matrix);
    }

    // Settle took it out of the shadows for one picture.
    m_entity->staticFlags &= ~MAP_STATIC_FLAGS::MAP_STATIC_FLAG_HIDDEN;
    CAaBox box = m_model->GetBoundingBox();
    CAaSphere sphere = m_model->GetBoundingSphere();
    sphere.r += margin / scale;

    if (box.IsValid()) {
        box.Expand(margin / scale);
    }

    // The light is that of the floor under this point: a yard over its place, not in the middle of its bounds, which may be beside it.
    C3Vector light(0.0f, 0.0f, 1.0f / scale);
    CMap::ObjectUpdate(m_entity, matrix, box, sphere, light, false, 0xFFFFFFFF);
    World::TickObject(m_entity);
}

/// The time of the scene has moved.
void Shown::Follow() {
    if (this->IsRead() && m_course == PlayedAnimation::Course::Goes) {
        m_course = m_animation.Follow(*m_model, m_isSeen);
    }

    m_isStarted = false;
}

void Shown::Hide() {
    m_isDrawn = false;
    m_isOnPoint = false;

    if (m_entity) {
        m_model->m_runtimeFlags &= ~DRAWN;
        m_entity->isShown = false;
        m_entity->staticFlags |= MAP_STATIC_FLAGS::MAP_STATIC_FLAG_HIDDEN;
    }
}

/// Its last place in this picture, and whether it is drawn there.
void Shown::Settle() {
    if (m_isStarted) {
        this->Follow();
    }

    if (!m_entity || m_isGone) {
        this->Hide();
        return;
    }

    std::optional<Place> place = m_place;
    float scale = m_scale;
    float opacity = m_opacity * m_lookOpacity;

    if (m_unit) {
        const Unit unit = Unit::Find(m_unit);

        if (!unit) {
            m_isGone = true;
            this->Hide();
            return;
        }

        // Neither asks for the pose of the unit.
        const float unitScale = Units::GetOwnBodyScale(unit);
        scale *= unitScale;
        opacity *= OpacityOf(unit);

        if (m_isSeated && opacity > 0.0f) {
            Place point;
            place.reset();

            if (FindPoint(unit, m_point, point) == PointAnswer::Found) {
                point.position = m_away * point.Matrix(unitScale);
                place = point;
            }
        }
    }

    if (!place || opacity <= 0.0f || !std::isnormal(scale)) {
        this->Hide();
        return;
    }

    m_isOnPoint = m_isSeated;
    m_model->SetWorldTransform(place->Matrix(scale));
    m_model->SetFadeAlpha(opacity);
    m_isDrawn = m_isInSight;
    m_isSeen = m_isSeen || m_isDrawn;
    m_model->m_runtimeFlags = m_isDrawn ? m_model->m_runtimeFlags | DRAWN : m_model->m_runtimeFlags & ~DRAWN;
    // Out of the view of the screen a reflection may still show it.
    m_entity->isShown = true;
}

void BeforePoses(CM2Scene&) {
    s_isPosing = true;

    for (const std::unique_ptr<Shown>& shown : s_models) {
        shown->Follow();
    }

    if (s_beforeDrawn) {
        s_beforeDrawn();
    }

    for (const std::unique_ptr<Shown>& shown : s_models) {
        shown->Settle();
    }

    s_isPosing = false;
}

} // namespace

C44Matrix Place::Matrix(float scale) const {
    C44Matrix matrix;
    matrix.RotateAroundZ(this->yaw);
    matrix.RotateAroundY(this->pitch);
    matrix.RotateAroundX(this->roll);
    matrix.Scale(scale);
    matrix.d0 = this->position.x;
    matrix.d1 = this->position.y;
    matrix.d2 = this->position.z;
    return matrix;
}

Place Place::Of(const C44Matrix& matrix) {
    const C3Vector front = Direction(matrix.a0, matrix.a1, matrix.a2, C3Vector(1.0f, 0.0f, 0.0f));
    const C3Vector left = Direction(matrix.b0, matrix.b1, matrix.b2, C3Vector(0.0f, 1.0f, 0.0f));
    const C3Vector up = Direction(matrix.c0, matrix.c1, matrix.c2, C3Vector(0.0f, 0.0f, 1.0f));
    Place place;
    place.position = C3Vector(matrix.d0, matrix.d1, matrix.d2);
    place.pitch = std::asin(std::clamp(-front.z, -1.0f, 1.0f));

    if (std::hypot(front.x, front.y) > LEAST_SLOPE) {
        place.yaw = std::atan2(front.y, front.x);
        place.roll = std::atan2(left.z, up.z);
    } else {
        place.yaw = std::atan2(-left.x, left.y);
    }

    return place;
}

size_t Count() {
    return static_cast<size_t>(std::ranges::count_if(s_models, [](const auto& shown) { return !shown->m_isGone; }));
}

size_t CountOf(WOWGUID unit) {
    return static_cast<size_t>(std::ranges::count_if(s_models, [&](const auto& shown) { return !shown->m_isGone && shown->m_unit == unit; }));
}

bool Has(uint64_t number) {
    return Find(number) != nullptr;
}

WOWGUID UnitOf(uint64_t number) {
    return Find(number)->m_unit;
}

bool HasLook(uint32_t display) {
    const CreatureDisplayRow* const row = CreatureLooks::FindDisplay(static_cast<int32_t>(display));
    return row && CreatureLooks::ModelOf(*row);
}

void Add(uint64_t number, WOWGUID unit, uint32_t display, float scale) {
    s_models.push_back(std::make_unique<Shown>(number, unit, display, scale));
}

void Remove(uint64_t number) {
    Find(number)->m_isGone = true;
}

void Seat(uint64_t number, uint32_t point, const C3Vector& away) {
    Shown& shown = *Find(number);
    // Known again by the next picture.
    shown.m_isOnPoint = shown.m_isOnPoint && shown.m_point == point;
    shown.m_isSeated = true;
    shown.m_point = point;
    shown.m_away = away;
}

void Put(uint64_t number, const Place& place) {
    Shown& shown = *Find(number);
    shown.m_isSeated = false;
    shown.m_place = place;
}

void SetOpacity(uint64_t number, float opacity) {
    Find(number)->m_opacity = opacity;
}

void Animate(uint64_t number, const ModelAnimation& animation) {
    Find(number)->Give(animation);
}

Length LengthOf(uint64_t number, uint16_t animation, uint32_t variation) {
    const Shown& shown = *Find(number);

    if (!shown.IsRead()) {
        return { .answer = shown.m_step == Shown::Step::Never ? PointAnswer::Missing : PointAnswer::NotLoaded };
    }

    const uint16_t index = shown.m_model->FindSequenceIndex(animation, variation == M2_RANDOM_VARIATION ? 0 : static_cast<int32_t>(variation));

    if (index == SkeletonData::NONE) {
        return { .answer = PointAnswer::Missing };
    }

    return { .answer = PointAnswer::Found, .ms = shown.m_model->m_shared->Model().skeleton->sequences[index].duration };
}

State StateOf(uint64_t number) {
    const Shown& shown = *Find(number);
    State state;

    if (shown.m_step == Shown::Step::Ready) {
        state.what = State::What::Ready;
    } else if (shown.m_step == Shown::Step::Never) {
        state.what = State::What::Never;
    }

    if (shown.m_isSeated) {
        const Unit unit = Unit::Find(shown.m_unit);
        state.isSeated = true;
        state.hasNoSeat = unit && IsLoaded(unit->m_worldModel) && !unit->m_worldModel->HasAttachment(shown.m_point);
    }

    if (shown.m_isAsked) {
        state.isEnded = shown.m_course == PlayedAnimation::Course::Ended;
        state.animation = shown.m_animation.Get().id;
    }

    state.isDrawn = shown.m_isDrawn;
    return state;
}

PointAnswer FindPoint(const Unit& unit, uint32_t point, Place& place) {
    CM2Model* const body = unit->m_worldModel;

    if (!IsLoaded(body)) {
        return PointAnswer::NotLoaded;
    }

    if (!body->HasAttachment(point)) {
        return PointAnswer::Missing;
    }

    if (!HasPose(*body)) {
        return PointAnswer::Unseen;
    }

    place = Place::Of(body->GetAttachmentWorldTransform(point));
    return PointAnswer::Found;
}

UnitLook LookOf(const Unit& unit) {
    CM2Model* const body = unit->m_worldModel;
    UnitLook look;
    look.scale = Units::GetOwnBodyScale(unit);
    look.feet = unit->GetPosition();
    look.yaw = unit->GetRenderFacing();

    if (!IsLoaded(body)) {
        return look;
    }

    const CAaBox box = Units::GetOwnBodyBox(unit);
    look.height = box.IsValid() ? (box.t.z - box.b.z) * look.scale : 0.0f;
    look.opacity = OpacityOf(unit);

    if (HasPose(*body)) {
        const Place place = Place::Of(body->GetAnimatedWorldTransform());
        look.feet = place.position;
        look.yaw = place.yaw;
    }

    return look;
}

void SetBeforeDrawn(void (*fn)()) {
    s_beforeDrawn = fn;
}

void Tick() {
    for (const std::unique_ptr<Shown>& shown : s_models) {
        shown->m_isGone = shown->m_isGone || (shown->m_unit && !Unit::Find(shown->m_unit));
    }

    std::erase_if(s_models, [](const auto& shown) { return shown->m_isGone; });

    for (const std::unique_ptr<Shown>& shown : s_models) {
        shown->Update();
    }

    World::s_m2Scene->m_beforePoses = s_beforeDrawn || !s_models.empty() ? &BeforePoses : nullptr;
}

void UnitLeft(WOWGUID unit) {
    for (const std::unique_ptr<Shown>& shown : s_models) {
        shown->m_isGone = shown->m_isGone || shown->m_unit == unit;
    }
}

void Clear() {
    if (s_isPosing) {
        for (const std::unique_ptr<Shown>& shown : s_models) {
            shown->m_isGone = true;
        }

        return;
    }

    s_models.clear();
}

} // namespace WorldModels
