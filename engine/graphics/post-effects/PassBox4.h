#pragma once

#include <cstddef>
#include <cstdint>
#include "engine/graphics/post-effects/FFX.h"

class CGxShader;

class PassBox4 : public FFX::Pass {
    public:
    FFX::SHADER_TEXCOORD m_shaderIndex;
    CGxShader* m_shaders[FFX::SHADER_TEXCOORD::TEXCOORD_COUNT];

    ~PassBox4() override;
    bool Valid() override;
    void Execute() override;
    CGxShader* Shader() const { return this->m_shaders[this->m_shaderIndex]; }

    PassBox4(FFX::Tex** inputs, uint32_t count, FFX::Tex* output, EGxBlend blend);
};
