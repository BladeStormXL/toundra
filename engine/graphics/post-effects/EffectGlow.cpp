#include "engine/graphics/post-effects/EffectGlow.h"
#include <cmath>
#include "engine/console/ConsoleVar.h"
#include "engine/console/Types.h"
#include "engine/graphics/post-effects/PassBox4.h"
#include "engine/graphics/post-effects/PassGauss4.h"
#include "engine/graphics/post-effects/PassGlow.h"
#include "engine/graphics/post-effects/PassGlowWave.h"
#include "engine/graphics/device/CGxDevice.h"
#include "engine/storm/storm.h"

bool EffectGlow::Valid() {
    bool valid = this->m_cvar->m_intValue != 0 && !this->LeavesPicture();

    if (this->m_mode) {
        for (uint32_t i = 0; i < this->m_altPasses.Count(); i++) {
            valid &= this->m_altPasses[i]->Valid();
        }
    } else {
        for (uint32_t i = 0; i < this->m_passes.Count(); i++) {
            valid &= this->m_passes[i]->Valid();
        }
    }

    return valid;
}

bool EffectGlow::LeavesPicture() {
    // The waves under water move the picture whatever the colour.
    if (this->m_mode != EffectGlow::PASS_SEQUENCE::STANDARD_PASSES) {
        return false;
    }

    const CImVector& color = static_cast<const PassGlowBase*>(this->m_passes[PASS_STAGE::COMBINE_PASS])->m_color;
    return !color.r && !color.g && !color.b && !color.a;
}

void EffectGlow::Execute() {
    if (this->m_mode) {
        for (uint32_t i = 0; i < this->m_altPasses.Count(); i++) {
            this->m_altPasses[i]->Execute();
        }
    } else {
        this->FFX::Effect::Execute();
    }
}

void EffectGlow::SetParameters(int32_t numParams, const int32_t* params) {
    STORM_ASSERT(numParams == NUM_PARAMS);

    this->m_mode = static_cast<EffectGlow::PASS_SEQUENCE>(params[0]);

    CImVector color;
    color.b = params[2];
    color.g = params[2];
    color.r = params[2];
    color.a = static_cast<uint8_t>(std::lround(params[1] * this->m_userMult->m_floatValue));

    static_cast<PassGlowBase*>(this->m_altPasses[PASS_STAGE::COMBINE_PASS])->m_color = color;
    static_cast<PassGlowBase*>(this->m_passes[PASS_STAGE::COMBINE_PASS])->m_color = color;
}

EffectGlow::EffectGlow() {
    this->m_cvar = CVar::Register("ffxGlow", "full screen glow effect", CVAR_FLAGS::CVAR_ARCHIVE, this->m_defaultEnabled ? "1" : "0", FFX::CVarCallback, 1, false, nullptr, false, CVarLimits::Switch());
    this->m_userMult = CVar::Register("bloomUserMult", "Strength of the glow of ffxGlow (0-1), at once", CVAR_FLAGS::CVAR_ARCHIVE, "1", nullptr, CATEGORY_GRAPHICS, false, nullptr, false, CVarLimits::Between(0.0f, 1.0f));

    FFX::Tex* fullInputs[] = { &FFX::s_full };
    FFX::Tex* quartInputs[] = { &FFX::s_quart[0] };
    FFX::Tex* glowInputs[] = { &FFX::s_full, &FFX::s_quart[0] };
    FFX::Tex* waveInputs[] = { &PassGlowWave::ffxtexWave, &FFX::s_full, &FFX::s_quart[0] };

    FFX::Pass* pass = new (__FILE__, __LINE__) PassBox4(fullInputs, 1, &FFX::s_quart[0], GxBlend_Opaque);
    this->m_passes.New(pass);

    pass = new (__FILE__, __LINE__) PassGauss4(quartInputs, 1, &FFX::s_quart[0], GxBlend_Opaque);
    this->m_passes.New(pass);

    pass = new (__FILE__, __LINE__) PassGlow(glowInputs, 2, &FFX::s_screen, GxBlend_Opaque);
    this->m_passes.New(pass);

    pass = new (__FILE__, __LINE__) PassBox4(fullInputs, 1, &FFX::s_quart[0], GxBlend_Opaque);
    *this->m_altPasses.New() = pass;

    pass = new (__FILE__, __LINE__) PassGauss4(quartInputs, 1, &FFX::s_quart[0], GxBlend_Opaque);
    *this->m_altPasses.New() = pass;

    if (FFX::s_useRECT && g_theGxDevicePtr->Caps().m_texNonPow2) {
        pass = new (__FILE__, __LINE__) PassGlow(glowInputs, 2, &FFX::s_screen, GxBlend_Opaque);
        *this->m_altPasses.New() = pass;
    } else {
        pass = new (__FILE__, __LINE__) PassGlowWave(waveInputs, 3, &FFX::s_screen, GxBlend_Opaque);
        *this->m_altPasses.New() = pass;
    }

    this->m_mode = EffectGlow::PASS_SEQUENCE::STANDARD_PASSES;
}

EffectGlow::~EffectGlow() {
    for (uint32_t i = 0; i < this->m_passes.Count(); i++) {
        delete this->m_passes[i];
    }

    for (uint32_t i = 0; i < this->m_altPasses.Count(); i++) {
        delete this->m_altPasses[i];
    }
}
