#pragma once

#include <cstddef>
#include <cstdint>
#include "engine/graphics/post-effects/FFX.h"

class CGxShader;

class PassGauss4 : public FFX::Pass {
    public:
    /// Where the program reads along the way it blurs, in texels from the place of the pixel, and how much of each it takes.
    static constexpr float READS[4] = { -2.5f, -0.5f, 0.5f, 2.5f };
    static constexpr float WEIGHTS[4] = { 0.125f, 0.375f, 0.375f, 0.125f };

    FFX::SHADER_TEXCOORD m_shaderIndex;
    CGxShader* m_shaders[FFX::SHADER_TEXCOORD::TEXCOORD_COUNT];

    ~PassGauss4() override;
    bool Valid() override;
    void Execute() override;
    CGxShader* Shader() const { return this->m_shaders[this->m_shaderIndex]; }

    PassGauss4(FFX::Tex** inputs, uint32_t count, FFX::Tex* output, EGxBlend blend);
};
