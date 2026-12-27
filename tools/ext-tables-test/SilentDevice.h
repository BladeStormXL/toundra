#pragma once

#include "engine/graphics/device/CGxDevice.h"

/// A graphics device that draws nothing, for the interface of the client without its window.
struct SilentDevice : CGxDevice {
    // Every device makes plain textures: the client counts on having one of each it asks for.
    SilentDevice() {
        this->m_caps.m_texTarget[GxTex_2d] = 1;
        this->m_caps.m_texMaxSize[GxTex_2d] = 1024;
    }

    void IRsSendToHw(EGxRenderState) override {}
    void* DeviceWindow() override { return nullptr; }
    void DeviceReadPixels(CiRect&, TSGrowableArray<CImVector>&) override {}
    void DeviceReadDepths(CiRect&, TSGrowableArray<float>&) override {}
    int32_t DeviceWM(EGxWM, uintptr_t, uintptr_t) override { return 0; }
    void CapsWindowSize(CRect& rect) override { rect = { 0.0f, 0.0f, 768.0f, 1024.0f }; }
    void CapsWindowSizeInScreenCoords(CRect& rect) override { this->CapsWindowSize(rect); }
    void PoolSizeSet(CGxPool*, uint32_t) override {}
    int32_t TexCopy(CGxTex*, const C2iVector&, const C2iVector&, const C2iVector&, uint32_t, uint32_t) override { return 0; }
    int32_t TexStretch(CGxTex*, const CiRect*, const CiRect*, uint32_t, uint32_t) override { return 0; }
    bool QueryBegin(CGxQuery*) override { return false; }
    bool QueryEnd(CGxQuery*) override { return false; }
    bool QueryGetParam(CGxQuery*, EGxQueryParam, uint32_t&) override { return false; }
    bool QueryGetData(CGxQuery*, uint32_t&) override { return false; }
    void ShaderCreate(CGxShader**, EGxShTarget, const char*, const char*, uint32_t) override {}
    void IShaderReload(CGxShader*, const char*, const char*) override {}
    void IShaderCreate(CGxShader*) override {}
};
