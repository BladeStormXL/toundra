#include "game/world/map/MapBaseObj.h"
#include "engine/base/HookPoint.h"

CMapBaseObj::~CMapBaseObj() {
    STORM_ASSERT(this->m_parentLinkList.Head() == nullptr);
}

CMapBaseObj::CMapBaseObj() {
    this->type = CMapBaseObj::Type_BaseObj;
    this->m_refCount = 0;
    this->flags = MAPOBJ_FLAG_NONE;
}

HOOK_KEPT // the lights of a draw
void CMapBaseObj::SelectLights(CM2Lighting* lighting) {
}

HOOK_KEPT // the lights of a draw
void CMapBaseObj::SelectUnderwater(CM2Lighting* lighting) {
}
