#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <windows.h>
#include "engine/ui/animations/AnimatedLook.h"
#include "engine/ui/frames/CLayoutFrame.h"
#include "engine/ui/frames/CScriptObject.h"
#include "engine/ui/animations/CSimpleAnimGroup.h"
#include "engine/ui/frames/Types.h"
#include "engine/storm/stpl.h"

class C2Vector;
class CSimpleFrame;
class CStatus;
class XMLNode;

class CScriptRegion : public CScriptObject, public CLayoutFrame {
    public:
    static int32_t s_objectType;
    static const char* s_objectTypeName;

    static int32_t GetObjectType();
    static void RegisterScriptMethods(lua_State* L);

    CSimpleFrame* m_parent;
    TSExplicitList<CSimpleAnimGroup, &CSimpleAnimGroup::m_regionLink>* m_animGroups;
    TSExplicitList<CSimpleAnimGroup, &CSimpleAnimGroup::m_playingLink>* m_playingAnimGroups;
    std::unique_ptr<AnimatedTarget> m_animated; // Only while an animation of an extension names this region.

    ~CScriptRegion() override;
    bool IsA(int32_t type) override;
    CScriptObject* GetScriptObjectParent() override;
    bool IsA(const char* typeName) override;
    const char* GetObjectTypeName() override;
    virtual void SetParent(CSimpleFrame* parent);
    virtual bool IsDragging();
    virtual void PreOnAnimUpdate();
    virtual void OnAnimUpdate(float elapsedSec);
    virtual void NotifyAnimBegin(CSimpleAnimGroup* group);
    virtual void NotifyAnimEnd(CSimpleAnimGroup* group);
    virtual void StopAnimating();
    virtual void AnimActivated(CSimpleAnimGroup* group, int32_t first, BOOL hasAlpha);
    virtual void AnimDeactivated(CSimpleAnimGroup* group, int32_t last);
    virtual void AddAnimTranslation(const C2Vector& translation);
    virtual void AddAnimRotation(FRAMEPOINT origin, const C2Vector& offset, float radians);
    virtual void AddAnimScale(FRAMEPOINT origin, const C2Vector& offset, const C2Vector& scale);
    virtual void AddAnimAlpha(int16_t alpha);
    /** After the update of all frames, while the animations of an extension change how it is drawn, and once when they stop to. */
    virtual void OnAnimatedLook(bool isChanged);
    /** The alpha that the scripts gave. @p isAnimated: that of now, with what the animations of the client added. */
    virtual uint8_t OwnAlpha(bool isAnimated);
    /** As a script gives it, also below animations that play. */
    virtual void KeepAlpha(uint8_t alpha);
    void LoadXML(XMLNode* node, CStatus* status) override;
    CLayoutFrame* GetLayoutParent() override;
    CLayoutFrame* GetLayoutFrameByName(const char* name) override;

    CScriptRegion();
    /** What animations of an extension make of it now, or null. */
    void DropKeptCell(); // The picture is another one than that a group of animations left.
    const AnimatedLook* GetAnimatedLook() const { return this->m_animated && this->m_animated->isActive ? &this->m_animated->look : nullptr; }
    void GetActiveAnimInfo(int32_t type, int32_t& active, int32_t& activeOfType);
    BOOL HasActiveAnimGroup();
    BOOL HasActiveAnimOfType(int32_t type);
    bool IsMouseOver(float top, float bottom, float left, float right);
    void LoadXML_Animations(XMLNode* node, CStatus* status);
    bool ProtectedFunctionsAllowed();
    void RegisterAnimGroup(CSimpleAnimGroup* group);
};
