#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <windows.h>
#include "engine/ui/frames/CScriptRegion.h"
#include "engine/ui/frames/Types.h"
#include "engine/storm/stpl.h"
#include "engine/math/CImVector.h"

class C2Vector;
class C3Vector;
class CRenderBatch;
class CSimpleAnimGroup;
class CSimpleFrame;

class CSimpleRegion : public CScriptRegion {
    public:
    /** What an extension asked for. */
    enum LookFlags : uint8_t {
        OWN_ALPHA = 0x1, // That of the frame leaves it as it is.
        WHOLE_PIXELS = 0x2, // Its edges are drawn on them.
    };

    uint32_t m_alphaCount;
    uint8_t m_alphas[4];
    uint32_t m_colorCount;
    CImVector m_colors[4];
    TSLink<CSimpleRegion> m_regionLink;
    TSLink<CSimpleRegion> m_layerLink;
    uint8_t m_drawLayer : 4;
    uint8_t m_shown : 1;
    uint8_t m_visible : 1;
    uint8_t m_animating : 1;
    uint8_t m_animAlpha : 1;
    uint8_t m_animSavedAlpha;
    int8_t m_subLevel; // The order within the draw layer, before that of the files.
    uint8_t m_gradientAlpha; // What multiplies the alphas of a gradient: an animation ended there. A new colour takes its place.
    uint8_t m_look; // LookFlags.
    float m_ownScale; // Times that of the frame.

    ~CSimpleRegion() override;
    void SetParent(CSimpleFrame* parent) override;
    void AnimActivated(CSimpleAnimGroup* group, int32_t first, BOOL hasAlpha) override;
    void AnimDeactivated(CSimpleAnimGroup* group, int32_t last) override;
    void AddAnimAlpha(int16_t alpha) override;
    uint8_t OwnAlpha(bool isAnimated) override;
    void KeepAlpha(uint8_t alpha) override;
    BOOL CanBeAnchorFor(CLayoutFrame* frame) override;
    virtual void OnColorChanged(bool changed);
    virtual void OnScreenSizeChanged();
    virtual void Draw(CRenderBatch* batch) = 0;
    virtual void StoreAnimPosition();
    virtual void ResetAnimPosition();

    CSimpleRegion(CSimpleFrame* frame, uint32_t drawlayer, BOOL show);
    /** By corner, with what animations of an extension make of them. Without the alpha of the frame. */
    std::array<CImVector, 4> LookedColors() const;
    /** The same as they are drawn: the alpha of the frame is in them. */
    std::array<CImVector, 4> DrawnColors() const;
    uint8_t GetVertexAlpha();
    void GetVertexColor(CImVector& color);
    void Hide();
    void HideThis();
    void NotifyDelayedLoad();
    void OnRegionChanged();
    void PreLoadXML(XMLNode* node, CStatus* status);
    void SetFrame(CSimpleFrame* frame, uint32_t drawlayer, BOOL show);
    void SetVertexAlpha(uint8_t alpha);
    void SetVertexColor(const CImVector& color);
    void SetVertexColorRGBA(float r, float g, float b, float a);
    void SetVertexGradient(ORIENTATION orientation, const CImVector& minColor, const CImVector& maxColor);
    void SetSubLevel(int32_t subLevel); // -128 to 127.
    /** What its frame makes of its alpha, as it is drawn. */
    uint8_t FrameAlpha() const;
    void SetLook(uint8_t flags); // LookFlags.
    void SetOwnScale(float scale);
    void ShowThis();
};

void ApplyRotationAnim(C3Vector* positions, FRAMEPOINT origin, const C2Vector& offset, float radians);
void ApplyScaleAnim(C3Vector* positions, FRAMEPOINT origin, const C2Vector& offset, const C2Vector& scale);
void ApplyTranslationAnim(C3Vector* positions, const C2Vector& translation);
C3Vector& ApplyTranslationAnim(C3Vector& position, const C2Vector& translation);
