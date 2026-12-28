#pragma once

#include <cstddef>
#include <cstdint>
#include <forward_list>
#include <windows.h>
#include "engine/memory/CDataAllocator.h"
#include "engine/ui/frames/CScriptRegion.h"
#include "engine/ui/frames/CRenderBatch.h"
#include "engine/ui/frames/DrawnPlace.h"
#include "engine/ui/regions/CSimpleRegion.h"
#include "engine/ui/animations/CSimpleAnim.h"
#include "engine/ui/frames/Types.h"
#include "engine/ui/script/FrameScript.h"
#include "engine/storm/storm.h"
#include "third-party/lua-5.1/src/lua.h"
#include "engine/ui/xml/XMLTree.h"
#include "engine/math/C2Vector.h"
#include "engine/storm/stpl.h"
#include "engine/math/geometry/CRect.h"

class CBackdropGenerator;
class CCharEvent;
class CImeEvent;
class CKeyEvent;
class CMouseEvent;
class CSimpleFrame;
class CStatus;
class CSimpleTop;
class CSimpleTitleRegion;
struct SIMPLEFRAMENODE;
struct lua_State;

struct FRAMEATTR : public TSHashObject<FRAMEATTR, HASHKEY_STRI> {
    int32_t m_luaRef;
};

class FrameScriptFunctionRef : public XMLNodeData {
    public:
    int32_t m_function;

    ~FrameScriptFunctionRef() override;
    void Release() override;

    FrameScriptFunctionRef(int32_t function);
};

class CSimpleFrame : public CScriptRegion {
    public:
    /** What a frame runs for a script type that is not the client's. */
    struct DeclaredScript {
        const char* type; // The one text of its name, whatever case it was asked in.
        FrameScript_Object::ScriptIx script;
    };

    enum FrameFlags : uint32_t {
        // Current client roles; original enum names are unavailable.
        FRAME_TOPLEVEL = 0x1,
        FRAME_OCCLUDED = 0x10,
        FRAME_MOVABLE = 0x100,
        FRAME_RESIZABLE = 0x200,
        FRAME_DISABLED = 0x400,
        FRAME_DEFER_PROTECTION_QUERY = 0x800,
        FRAME_USER_PLACED = 0x1000,
        FRAME_BEING_SCROLLED = 0x2000,
        FRAME_SCROLL_CHILD = 0x4000,
        FRAME_ALLOW_ATTRIBUTE_CHANGES = 0x8000,
        // Set by button construction; no broader purpose is claimed.
        FRAME_BUTTON_CONSTRUCTION_TAG = 0x10000,
        FRAME_HIDE_SCRIPT_DEPTH = 0x40000,
        FRAME_DONT_SAVE_POSITION = 0x80000,
        FRAME_MOVABLE_OR_RESIZABLE_MASK = 0x300,
    };

    enum INITIALIZED_STATE : uint32_t {
        // STATE_UNKNOWN = 0,
        STATE_INITIALIZED = 1,
        STATE_DELETED = 3,
    };

    /** What an extension asked for: which part of the frame cuts what it holds, and what follows the parent no more. */
    enum DrawingFlags : uint32_t {
        CLIP_CHILDREN = 0x1, // The frames below it, at any depth.
        CLIP_OWN = 0x2, // Its own textures and texts.
        CLIP_MOUSE = 0x4, // What is cut takes no mouse either.
        CLIP_SHAPES = CLIP_CHILDREN | CLIP_OWN,
        CLIP_ALL = CLIP_SHAPES | CLIP_MOUSE,
        LEVEL_FIXED = 0x8, // A change of the parent's level, or of the parent, does not move it.
        STRATA_FIXED = 0x10,
        OWN_DRAWING_OFF = 0x20, // What its class draws beside the textures and texts it was given is left out.
        OWN_ALPHA = 0x40, // The alphas of the frames above leave it as it is.
        FLAT = 0x80, // It is drawn as one piece with the frames below it.
    };

    /** What an extension asked for: which part of the mouse goes past the frame, to those below. */
    enum MouseFlags : uint32_t {
        NO_MOTION = 0x1,
        NO_CLICKS = 0x2,
    };

    private:
    static int32_t s_frameCount;
    static int32_t s_metatable;
    static const char* const s_objectTypeName;
    static CDataAllocator s_simpleFrameHeap;
    static void* Alloc(size_t bytes); // (inferred)
    friend CSimpleFrame* Create_SimpleFrame(CSimpleFrame* parent);

    public:
    static int32_t s_objectType;
    static int32_t s_clippingFrames; // Those that cut something. Nothing about clips is looked at while there is none.
    static int32_t s_placedFrames; // The same for those that animations of an extension grow, turn or move.
    static int32_t s_flatFrames; // The same for the flat ones.
    static int32_t s_ownAlphaFrames; // The same for those that the alphas above leave as they are.
    static int32_t s_mouseApartFrames; // The same for those that let a part of the mouse past them.
    /** Finds the script of a type an extension declared, as GetScriptByName those of the client. Null while there is no such type. */
    static FrameScript_Object::ScriptIx* (*s_findDeclaredScript)(CSimpleFrame* frame, const char* name, FrameScript_Object::ScriptData& data);

    static void operator delete(void* ptr);
    static void CreateScriptMetaTable();
    static void DestroyScriptMetaTable();
    static int32_t GetObjectType();
    static void RegisterScriptMethods(lua_State* L);

    bool IsInitialized() const { return m_initialized_state == INITIALIZED_STATE::STATE_INITIALIZED; }
    bool IsVisible() const { return m_isVisible != 0; }
    bool IsDeleted() const { return m_initialized_state == INITIALIZED_STATE::STATE_DELETED; } // (inferred)

    CSimpleTop* m_simpleTop;
    CSimpleFrame* m_hoverFrame;
    CSimpleTitleRegion* m_titleRegion;
    protected:
    INITIALIZED_STATE m_initialized_state;
    public:
    int32_t m_id;
    uint32_t m_frameFlags;
    float m_frameScale;
    uint8_t m_alpha;
    uint8_t m_parentAlpha;
    uint8_t m_animSavedAlpha;
    uint8_t m_animating : 1;
    uint8_t m_animAlpha : 1;
    uint8_t m_isPlaced : 1; // Its look says where it is drawn, with all it holds.
    uint8_t m_drawnParentAlpha; // As m_parentAlpha, with what animations of an extension make of the frames above.
    uint32_t m_drawingFlags;
    uint32_t m_mouseFlags;
    uint32_t m_passedButtons; // The buttons of the mouse (MOUSEBUTTON) that go past it.
    float m_depth;
    float m_parentDepth;
    uint32_t m_ignoreDepth;
    uint32_t m_strata;
    int32_t m_level;
    uint32_t m_eventmask;
    uint32_t m_isShown;
    private:
    uint32_t m_isVisible;
    public:
    CRect m_hitRect;
    CRect m_hitRectInsets;
    CRect m_clampRectInsets;
    uint32_t m_highlightLocked;
    uint32_t m_dragButtons;
    uint32_t m_isMouseDown;
    uint32_t m_isMouseDragging;
    uint32_t m_mouseDragButton;
    C2Vector m_mousePosition;
    private:
    uint32_t m_loading;

    public:
    FrameScript_Object::ScriptIx m_onLoad;
    FrameScript_Object::ScriptIx m_onSizeChanged;
    FrameScript_Object::ScriptIx m_onUpdate;
    FrameScript_Object::ScriptIx m_onShow;
    FrameScript_Object::ScriptIx m_onHide;
    FrameScript_Object::ScriptIx m_onCursorEnter;
    FrameScript_Object::ScriptIx m_onCursorExit;
    FrameScript_Object::ScriptIx m_onMouseDown;
    FrameScript_Object::ScriptIx m_onMouseUp;
    FrameScript_Object::ScriptIx m_onMouseWheel;
    FrameScript_Object::ScriptIx m_onDragStart;
    FrameScript_Object::ScriptIx m_onDragStop;
    FrameScript_Object::ScriptIx m_onReceiveDrag;
    FrameScript_Object::ScriptIx m_onChar;
    FrameScript_Object::ScriptIx m_onKeyDown;
    FrameScript_Object::ScriptIx m_onKeyUp;
    FrameScript_Object::ScriptIx m_onAttributeChanged;
    FrameScript_Object::ScriptIx m_onEnable;
    FrameScript_Object::ScriptIx m_onDisable;
    /** In a list, so that each stays where it is while a script adds another. */
    std::forward_list<DeclaredScript> m_declaredScripts;
    TSHashTable<FRAMEATTR, HASHKEY_STRI> m_attributes;
    uint32_t m_drawLayerEnabled [NUM_SIMPLEFRAME_DRAWLAYERS];
    CBackdropGenerator* m_backdropGenerator;
    TSExplicitList<CSimpleRegion, offsetof(CSimpleRegion, m_regionLink)> m_regions;
    TSExplicitList<CSimpleRegion, offsetof(CSimpleRegion, m_layerLink)> m_drawLayers [NUM_SIMPLEFRAME_DRAWLAYERS];
    uint32_t m_batchDirty;
    CRenderBatch* m_renderBatch [NUM_SIMPLEFRAME_DRAWLAYERS];
    TSExplicitList<CRenderBatch, offsetof(CRenderBatch, m_renderLink)> m_renderList;
    TSList<SIMPLEFRAMENODE> m_children;
    TSLink<CSimpleFrame> m_framesLink;
    TSLink<CSimpleFrame> m_destroyedLink;
    TSLink<CSimpleFrame> m_strataLink;

    /** The nearest frame that cuts what this one draws, itself included. Its rectangle holds those of the frames above it. */
    CSimpleFrame* GetClipper();
    /** What is left of the frame's rectangle within the frames that cut it. False when nothing is. */
    bool GetClipRect(CRect& rect) const;
    bool IsInMouseClip(const C2Vector& pt) const;
    /** The nearest frame with a drawn place of its own, itself included. Null when it is drawn where the layout has it. */
    CSimpleFrame* GetPlacer();
    /** Where animations of an extension have it drawn, with those of the frames above it. */
    DrawnPlace GetDrawnPlace() const;
    /** The same for what cannot be drawn turned, as all that a callback draws. */
    DrawnPlace GetUprightPlace() const { return this->GetDrawnPlace().Upright(this->m_rect); }
    /** The frames below draw again: what cuts them, or places them, is not the same. */
    void NotifyClipChanged();
    void SetClip(uint32_t flags); // DrawingFlags of CLIP_ALL.
    /** The outermost flat frame this one is a piece of, itself included. Null for one that is drawn at its own level. */
    CSimpleFrame* GetFlatRoot();
    void SetFlat(bool isFlat);
    void SetOwnAlpha(bool isOwn);
    void SetOwnDrawing(bool isOn);
    void SetMouseApart(uint32_t flags, uint32_t passedButtons); // MouseFlags, MOUSEBUTTON.
    bool TakesMotion() const { return !(this->m_mouseFlags & NO_MOTION); }
    bool TakesButton(uint32_t button) const { return !(this->m_mouseFlags & NO_CLICKS) && !(this->m_passedButtons & button); }

    private:
    /** The batches of this frame and of those below are made again, wherever they were and are drawn. */
    void NotifyFlatChanged();

    public:
    bool IsLoading() const { // (inferred)
        return this->m_loading != 0;
    }

    ~CSimpleFrame() override;
    int32_t GetScriptMetaTable() override;
    FrameScript_Object::ScriptIx* GetScriptByName(const char* name, FrameScript_Object::ScriptData& data) override;
    bool IsA(int32_t type) override;
    bool IsA(const char* typeName) override;
    const char* GetObjectTypeName() override;
    void SetParent(CSimpleFrame* parent) override;
    bool IsDragging() override;
    void PreOnAnimUpdate() override;
    void StopAnimating() override;
    void AnimActivated(CSimpleAnimGroup* group, int32_t first, BOOL hasAlpha) override;
    void AnimDeactivated(CSimpleAnimGroup* group, int32_t last) override;
    void AddAnimTranslation(const C2Vector& translation) override;
    void AddAnimRotation(FRAMEPOINT origin, const C2Vector& offset, float radians) override;
    void AddAnimScale(FRAMEPOINT origin, const C2Vector& offset, const C2Vector& scale) override;
    void AddAnimAlpha(int16_t alpha) override;
    void OnAnimatedLook(bool isChanged) override;
    uint8_t OwnAlpha(bool isAnimated) override;
    void KeepAlpha(uint8_t alpha) override;
    virtual void PreLoadXML(XMLNode* node, CStatus* status);
    virtual void GetScriptTime(lua_State* L, double* time, uint32_t* count, int32_t recurse);
    virtual void PostLoadXML(XMLNode* node, CStatus* status);
    virtual void UnregisterRegion(CSimpleRegion* region);
    virtual bool GetBoundsRect(CRect& rect);
    virtual void StoreAnimPosition();
    virtual void ResetAnimPosition();
    virtual void OnLayerShow();
    virtual void OnLayerHide();
    virtual void OnLayerUpdate(float elapsedSec);
    virtual int32_t OnLayerTrackUpdate(const CMouseEvent& evt);
    virtual void OnFrameRender(CRenderBatch* batch, uint32_t layer);
    virtual void OnFrameRender();
    virtual bool IsOwnRegion(const CSimpleRegion* region) const; // Its class draws with it, as a status bar with its bar.
    virtual void OnScreenSizeChanged();
    virtual void OnFrameSizeChanged(float w, float h);
    virtual void OnLayerCursorEnter(int32_t motion);
    virtual void OnLayerCursorExit(int32_t motion, BOOL releaseMouse);
    virtual int32_t OnLayerIme(const CImeEvent& evt);
    virtual int32_t OnLayerKeyDownRepeat(const CKeyEvent& evt);
    virtual int32_t OnLayerChar(const CCharEvent& evt);
    virtual int32_t OnLayerKeyDown(const CKeyEvent& evt);
    virtual int32_t OnLayerKeyUp(const CKeyEvent& evt);
    virtual int32_t OnLayerMouseDown(const CMouseEvent& evt, const char* btn);
    virtual int32_t OnLayerMouseUp(const CMouseEvent& evt, const char* btn);
    virtual int32_t OnLayerMouseWheel(const CMouseEvent& evt);
    virtual void OnDragStart(const CMouseEvent& evt);
    virtual void OnDragStop(const CMouseEvent& evt);
    virtual void OnReceiveDrag(const CMouseEvent& evt);
    virtual void LockHighlight(int32_t lock);
    protected:
    virtual int32_t HideThis();
    virtual int32_t ShowThis();
    public:
    virtual bool UpdateScale(bool force);
    virtual void UpdateAlpha();
    virtual bool UpdateDepth(bool force);
    protected:
    virtual void ParentFrame(CSimpleFrame* child);
    virtual void UnparentFrame(CSimpleFrame* child);
    public:
    void LoadXML(XMLNode* node, CStatus* status) override;
    void PropagateProtectFlagToParent(uint32_t flag) override;
    int32_t AreChildrenProtected(int32_t& deferred) override;
    void GetClampRectInsets(float& left, float& right, float& top, float& bottom) override;
    void OnFrameSizeChanged(const CRect& rect) override;

    CSimpleFrame(CSimpleFrame* parent);
    /** The script of this name, one of the client's first. Null for a name the frame does not have. */
    FrameScript_Object::ScriptIx* FindScript(const char* name, FrameScript_Object::ScriptData& data);
    void AddFrameRegion(CSimpleRegion* region, uint32_t drawlayer);
    void AllowAttributeChanges(BOOL allow);
    int32_t AttributeChangesAllowed();
    void DisableDrawLayer(uint32_t drawLayer);
    void DisableEvent(CSimpleEventType event);
    int32_t DragBy(float offsetX, float offsetY, FRAMEPOINT point);
    void EnableDrawLayer(uint32_t drawlayer);
    void EnableEvent(CSimpleEventType eventType, int32_t priority);
    bool GetAttribute(const char* name, int32_t& luaRef);
    /** What multiplies all it draws. The scripts and the animations of the client go by GetEffectiveAlpha. */
    uint8_t DrawnAlpha() const;
    /**
     * The same without what animations of an extension make of it, or of the frames above. The alpha animations of the client
     * start from it.
     */
    uint8_t DrawnAlphaAtRest() const;
    uint8_t GetEffectiveAlpha();
    int32_t GetHitRect(CRect& rect);
    void GetHitRectInsets(float& left, float& right, float& top, float& bottom);
    int32_t Hide();
    protected:
    void RunOnCharScript(const char* text); // (inferred)

    public:
    void LoadXML_Attributes(XMLNode* node, CStatus* status);
    void LoadXML_Layers(XMLNode* node, CStatus* status);
    void LoadXML_Scripts(XMLNode* node, CStatus* status);
    void LoadXMLInheritance(XMLNode* node, CStatus* status);
    int32_t Lower();
    void NotifyDelayedLoad();
    void NotifyDrawLayerChanged(uint32_t drawlayer);
    void NotifyScrollParent();
    void Raise();
    void RegisterForEvents(BOOL reregister);
    void RegisterRegion(CSimpleRegion* region);
    void RemoveFrameRegion(CSimpleRegion* region, uint32_t drawlayer);
    void RunOnAttributeChangedScript(const char* name, int32_t luaRef);
    void RunOnEnterScript(int32_t motion);
    void RunOnKeyUpScript(const char* key);
    void RunOnLeaveScript(int32_t motion);
    void RunOnMouseWheelScript(int32_t delta);
    void RunOnSizeChangedScript(float width, float height);
    void SetAttribute(const char* name, int32_t luaRef);
    void SetBackdrop(CBackdropGenerator* backdrop);
    void SetBeingScrolled(int32_t scrolled, int32_t scrollChild);
    void SetClampRectInsets(float left, float right, float top, float bottom);
    void SetFrameAlpha(uint8_t alpha);
    bool SetFrameDepth(float depth, bool force);
    void SetFrameFlag(uint32_t flag, int32_t on);
    void SetFrameLevel(int32_t level, int32_t shiftChildren, bool isRiseCut = true); // Cut: by 128 at most in one call.
    bool IsRiseCut() const; // Not under a parent as high as that: cut, the frame would stay below it.
    bool SetFrameScale(float scale, bool force);
    void SetFrameStrata(FRAME_STRATA strata);
    void SetHitRectInsets(float left, float right, float top, float bottom);
    int32_t Show();
    int32_t TestHitRect(const C2Vector& pt);
    void UnregisterForEvents(BOOL reregister);
};

inline void CSimpleFrame::RunOnCharScript(const char* text) {
    STORM_ASSERT(!m_loading);

    if (this->m_onChar.m_luaRef) {
        lua_State* L = FrameScript_GetContext();
        lua_pushstring(L, text);
        this->RunScript(this->m_onChar, 1, nullptr);
    }
}
