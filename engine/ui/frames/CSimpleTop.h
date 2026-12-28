#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>
#include <windows.h>
#include "engine/graphics/screen/Types.h"
#include "engine/event/Types.h"
#include "engine/ui/frames/CLayoutFrame.h"
#include "engine/ui/frames/CSimpleFrame.h"
#include "engine/ui/frames/Types.h"
#include "engine/math/C2Vector.h"
#include "engine/storm/stpl.h"

class CFrameStrataNode;
class CKeyEvent;
class CMouseEvent;
class CScriptRegion;
class CSimpleFrame;
class CSizeEvent;
class CFocusEvent;
struct MipBits;

class CFrameStrata {
    public:
    int32_t batchDirty;
    int32_t levelsDirty;
    uint32_t topLevel;

    CFrameStrata();
    ~CFrameStrata();
    void AddFrame(CSimpleFrame* frame);
    int32_t BuildBatches(int32_t noMouseCapture);
    void CheckOcclusion();
    CFrameStrataNode* FindLevel(uint32_t level); // Null for a level no frame was shown at.
    int32_t FrameOccluded(CSimpleFrame* thisFrame);
    CSimpleFrame* GetHitFrame(const C2Vector& pt);
    void OnLayerUpdate(float elapsedSec);
    void RenderBatches();

    private:
    struct Level {
        uint32_t number;
        std::unique_ptr<CFrameStrataNode> node;
    };

    void DropEmptyLevels();
    std::size_t IndexFrom(uint32_t level) const; // The first one at this level or above.
    template <class Visit>
    void ForEachLevel(Visit visit);

    std::vector<Level> m_levels; // Only those a frame was shown at, from the lowest.
    int32_t m_walks; // The walks that run: no level goes while one does.
};

class FRAMEPRIORITY {
    public:
    CSimpleFrame* frame;
    uint32_t priority;
};

template <class T>
class CSimpleSortedArray {
    public:
    TSGrowableArray<T> m_array;
    uint32_t m_count;
    uint32_t m_maxcount;
    uint32_t m_iterator;

    CSimpleSortedArray();
    uint32_t Insert(T element);
    void Remove(uint32_t index);
};

class CSimpleTop : public CLayoutFrame {
    public:
    static CSimpleTop* s_instance;

    static CSimpleTop* GetInstance();
    static uint32_t GetEventTime() { return s_eventTime; } // (inferred)
    static int32_t OnFocusChanged(const void* data, void* param);
    static float RoundToPixelHeight(float ddcHeight);
    static float RoundToPixelWidth(float ddcWidth);

    /**
     * Told of each press and release of a mouse button before a frame gets it; null when nobody asked. `receiver`: the frame
     * about to get it, null for none; the world does in place of it when IsMouseOfWorld says so. False: nobody gets it, that
     * frame being gone, or this very object.
     */
    static bool (*s_mouseButtonNotice)(CSimpleTop* top, CSimpleFrame* receiver, const CMouseEvent& evt);

    /** Run at each frame after the scripts of the frames, just before the frames are drawn; null when nobody asked. */
    static void (*s_beforeDrawing)();

    HLAYER m_screenLayer;
    CSimpleFrame* m_mouseFocus;
    CSimpleFrame* m_mouseCapture;
    CSimpleFrame* m_keydownCapture [787];
    TSExplicitList<CSimpleFrame, offsetof(CSimpleFrame, m_framesLink)> m_frames;
    TSExplicitList<CSimpleFrame, offsetof(CSimpleFrame, m_destroyedLink)> m_destroyed;
    CFrameStrata* m_strata [NUM_FRAME_STRATA];
    int32_t m_moveResizeEnabled;
    CSimpleFrame* m_moveResizeFrame;
    MOVERESIZE_REASON m_moveResizeReason;
    FRAMEPOINT m_moveResizePoint;
    C2Vector m_moveResizeLast;
    CSimpleSortedArray<FRAMEPRIORITY*> m_eventqueue [NUM_SIMPLE_EVENTS][FRAME_STRATA_TOOLTIP + 1];
    int32_t m_checkFocus;
    EVENT_DATA_MOUSE m_mousePosition;
    const char* m_mouseButtonName;
    int32_t (*m_mouseButtonCallback)(CMouseEvent* evt, bool emptiesCursor); // emptiesCursor: the answer of the next one.
    bool (*m_emptiesCursorCallback)(const CMouseEvent& evt); // Whether a press empties the cursor and does nothing else.
    int32_t (*m_mouseMoveCallback)(CMouseEvent* evt);
    void (*m_displaySizeCallback)(const CSizeEvent& evt);
    void (*m_focusChangedCallback)(const CFocusEvent& evt);
    void (*m_keyDownCallback)(const CKeyEvent& evt);
    BOOL m_allowProtectedActions;
    uint32_t unused_1250;
    void (*m_actionBlockedCallback)(CScriptRegion* region);

    ~CSimpleTop() override;

    CSimpleTop();
    // INLINED: reports a protected action that ProtectedFunctionsAllowed refused (name inferred).
    void NotifyActionBlocked(CScriptRegion* region) {
        if (this->m_actionBlockedCallback) {
            this->m_actionBlockedCallback(region);
        }
    }

    bool CompressStrata(int32_t strata); // True when a frame of it has a fixed level.
    uint32_t LevelAboveOthers(const CSimpleFrame* frame);
    void NotifyFrameOrderChanged(CSimpleFrame* frame); // It is a piece of another flat frame now, or of none.
    void GetCursorPosition(C2Vector& position);
    void HideFrame(CSimpleFrame* frame, BOOL reregister);
    int32_t LowerFrame(CSimpleFrame* frame);
    void MoveOrResizeFrame(const CMouseEvent& evt);
    void NotifyFrameDelayedLoad(CSimpleFrame* frame);
    void NotifyFrameLayerChanged(CSimpleFrame* frame, uint32_t layer);
    void NotifyFrameMovedOrResized(CSimpleFrame* frame);
    void OnLayerRender();
    void OnLayerUpdate(float elapsedSec);
    int32_t RaiseFrame(CSimpleFrame* frame, int32_t checkOcclusion);
    void RegisterForCleanup(CSimpleFrame* frame);
    void RegisterForEvent(CSimpleFrame* frame, CSimpleEventType event, BOOL reregister, int32_t priority);
    void RegisterFrame(CSimpleFrame* frame);
    void SetCursor(MipBits* image);
    void SetMouseFocus(CSimpleFrame* frame);
    void ShowFrame(CSimpleFrame* frame, BOOL reregister);
    int32_t StartMoveOrResizeFrame(const CMouseEvent& evt, MOVERESIZE_REASON reason, int32_t resize);
    int32_t StartMoveOrResizeFrame(CSimpleFrame* frame, MOVERESIZE_REASON reason, float x, float y, FRAMEPOINT point);
    int32_t StartMoveOrResizeFrame(CSimpleFrame* frame, MOVERESIZE_REASON reason, float x, float y, int32_t resize);
    void StopMoveOrResizeFrame();
    /** Whether the frame is one of those the mouse is given to: on the screen, and with the mouse enabled. */
    bool TakesMouse(const CSimpleFrame* frame) const;
    /**
     * The frame a press is for when none holds the mouse, null for none: the one with the movement, or the first that takes this
     * button once some frame lets a part of the mouse past it.
     */
    CSimpleFrame* FindPressed(const CMouseEvent& evt) const;
    /** The mouse is hidden, and no frame got an earlier press: the callback of the game gives the buttons to the world. */
    bool IsMouseOfWorld(const CMouseEvent& evt) const;
    void UnregisterForEvent(CSimpleFrame* frame, CSimpleEventType event, BOOL reregister);
    void UnregisterFrame(CSimpleFrame* frame);
    void ValidateDeletedFrame(CSimpleFrame* frame);

    private:
    static uint32_t s_eventTime;
    static int32_t OnChar(const void* data, void* param);
    static int32_t OnDisplaySizeChanged(const void* data, void* param);
    static int32_t OnIme(const void* data, void* param);
    static int32_t OnKeyDown(const void* data, void* param);
    static int32_t OnKeyDownRepeat(const void* data, void* param);
    static int32_t OnKeyUp(const void* data, void* param);
    static int32_t OnMouseDown(const void* data, void* param);
    static int32_t OnMouseMove(const void* data, void* param);
    static int32_t OnMouseMoveRelative(const void* data, void* param);
    static int32_t OnMouseUp(const void* data, void* param);
    static int32_t OnMouseWheel(const void* data, void* param);
    void DisableEvents();
    void EnableEvents();
    bool TellMouseButton(CSimpleFrame* receiver, const CMouseEvent& evt);
    bool NotifyFlatRoot(CSimpleFrame* frame); // Its flat frame is built again. False when it is a piece of none.
};

template <class T>
CSimpleSortedArray<T>::CSimpleSortedArray() {
    this->m_count = 0;
    this->m_maxcount = 0;
    this->m_iterator = 0;
}

template <class T>
uint32_t CSimpleSortedArray<T>::Insert(T element) {
    uint32_t priority = element->priority;

    if (this->m_count == this->m_maxcount) {
        this->m_maxcount += 8;
        this->m_array.SetCount(this->m_maxcount);
    }

    uint32_t index;

    for (index = 0; index < this->m_count; index++) {
        if (priority > this->m_array[index]->priority) {
            for (uint32_t i = this->m_count; i > index; i--) {
                this->m_array[i] = this->m_array[i - 1];
            }

            this->m_array[index] = element;
            break;
        }
    }

    if (index == this->m_count) {
        this->m_array[index] = element;
    }

    if (index < this->m_iterator) {
        this->m_iterator++;
    }

    this->m_count++;

    return index;
}

template <class T>
void CSimpleSortedArray<T>::Remove(uint32_t index) {
    for (uint32_t i = index; i < this->m_count - 1; i++) {
        this->m_array[i] = this->m_array[i + 1];
    }

    if (index < this->m_iterator) {
        this->m_iterator--;
    }

    this->m_count--;

    if (this->m_maxcount - this->m_count > 8) {
        this->m_maxcount -= 8;
        this->m_array.SetCount(this->m_maxcount);
    }
}
