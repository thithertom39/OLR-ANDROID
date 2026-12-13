#include "stdafx.h"
#include "glTextureBindings.h"
#pragma hdrstop

#include "../xrRender/ResourceManager.h"
#include "glTextureUtils.h"

namespace xray::render::RENDER_NAMESPACE
{
#if defined(XR_PLATFORM_ANDROID) || defined(XRAY_USE_GLES)
namespace
{
GLenum ReadRenderTargetError()
{
    GLenum result = GL_NO_ERROR;
    for (unsigned i = 0; i < 16; ++i)
    {
        const GLenum error = glGetError();
        if (error == GL_NO_ERROR)
            break;
        if (result == GL_NO_ERROR || error == GL_OUT_OF_MEMORY)
            result = error;
    }
    return result;
}
} // namespace
#endif

CRT::~CRT()
{
    destroy();

    // release external reference
    RImplementation.Resources->_DeleteRT(this);
}

void CRT::set_slice_read(int slice) {}
void CRT::set_slice_write(u32 context_id, int slice) {}

void CRT::create(LPCSTR Name, u32 w, u32 h, D3DFORMAT f, u32 SampleCount /*= 1*/, u32 slices_num /*=1*/, Flags32 /*flags = {}*/)
{
    if (pRT) return;

    R_ASSERT(Name && Name[0] && w && h);
    _order = CPU::QPC(); //Device.GetTimerGlobal()->GetElapsed_clk();

    //HRESULT		_hr;

    dwWidth = w;
    dwHeight = h;
    fmt = f;
    sampleCount = SampleCount;

    // Get caps
    GLint max_width = 0, max_height = 0;
#if defined(XR_PLATFORM_ANDROID) || defined(XRAY_USE_GLES)
    const bool has_framebuffer_limits = GLAD_GL_ES_VERSION_3_1;
#elif defined(XR_PLATFORM_APPLE)
    constexpr bool has_framebuffer_limits = false;
#else
    constexpr bool has_framebuffer_limits = true;
#endif
    if (has_framebuffer_limits)
    {
        CHK_GL(glGetIntegerv(GL_MAX_FRAMEBUFFER_WIDTH, &max_width));
        CHK_GL(glGetIntegerv(GL_MAX_FRAMEBUFFER_HEIGHT, &max_height));
    }
    else
    {
        CHK_GL(glGetIntegerv(GL_MAX_TEXTURE_SIZE, &max_width));
        max_height = max_width;
    }

    RImplementation.Resources->Evict();

    target = (SampleCount > 1) ? GL_TEXTURE_2D_MULTISAMPLE : GL_TEXTURE_2D;
    const auto format = glTextureUtils::ConvertTextureFormat(fmt);
#if defined(XR_PLATFORM_ANDROID) || defined(XRAY_USE_GLES)
    const auto failAllocation = [&](pcstr stage, GLenum error) {
        if (pRT)
            GLTextureBindings::DeleteTextures(1, &pRT);
        string256 message;
        xr_sprintf(message, "GLES render target '%s': %s failed (error=0x%x, %ux%u, format=0x%x, samples=%u)",
            Name, stage, error, w, h, format.internal, SampleCount);
        xrDebug::DoExit(message);
    };
    if (!w || !h || w > u32(max_width) || h > u32(max_height))
        failAllocation("size validation", GL_INVALID_VALUE);
    if (format.internal == GL_NONE)
        failAllocation("format validation", GL_INVALID_ENUM);
    if (SampleCount > 1 && !glTexStorage2DMultisample)
        failAllocation("multisample support check", GL_INVALID_OPERATION);

    const GLenum precedingError = ReadRenderTargetError();
    if (precedingError == GL_OUT_OF_MEMORY)
        failAllocation("preceding GL commands", precedingError);
    if (precedingError != GL_NO_ERROR)
        Msg("! GLES error 0x%x before render target creation for '%s'", precedingError, Name);

    const auto bindNewTexture = [&]() {
        glGenTextures(1, &pRT);
        if (!pRT)
            failAllocation("texture creation", ReadRenderTargetError());
        GLTextureBindings::Bind(target, pRT);
        const GLenum error = ReadRenderTargetError();
        if (error != GL_NO_ERROR)
            failAllocation("texture binding", error);
    };
    bindNewTexture();

    if (SampleCount > 1)
    {
        glTexStorage2DMultisample(target, SampleCount, format.internal, w, h, GL_FALSE);
        const GLenum error = ReadRenderTargetError();
        if (error != GL_NO_ERROR)
            failAllocation("multisample texture storage", error);
    }
    else
    {
        glTexStorage2D(target, 1, format.internal, w, h);
        const GLenum error = ReadRenderTargetError();
        const bool canRetry = error == GL_INVALID_ENUM || error == GL_INVALID_VALUE || error == GL_INVALID_OPERATION;
        if (canRetry)
        {
            Msg("! GLES immutable storage rejected for render target '%s' (0x%x), retrying with the same format",
                Name, error);
            GLTextureBindings::DeleteTextures(1, &pRT);
            pRT = 0;
            bindNewTexture();

            GLint unpackBuffer = 0;
            glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING, &unpackBuffer);
            if (unpackBuffer)
                glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
            glTexImage2D(target, 0, format.internal, w, h, 0, format.external, format.type, nullptr);
            if (unpackBuffer)
                glBindBuffer(GL_PIXEL_UNPACK_BUFFER, unpackBuffer);
            glTexParameteri(target, GL_TEXTURE_MAX_LEVEL, 0);
            const GLenum retryError = ReadRenderTargetError();
            if (retryError != GL_NO_ERROR)
                failAllocation("mutable texture storage", retryError);
        }
        else if (error != GL_NO_ERROR)
            failAllocation("immutable texture storage", error);
    }
#else
    if (w > u32(max_width) || h > u32(max_height)) return;

    glGenTextures(1, &pRT);
    GLTextureBindings::Bind(target, pRT);
    if (SampleCount > 1)
        CHK_GL(glTexImage2DMultisample(target, SampleCount, format.internal, w, h, GL_FALSE));
    else
        CHK_GL(glTexStorage2D(target, 1, format.internal, w, h));
#endif

    pTexture = RImplementation.Resources->_CreateTexture(Name);
    pTexture->surface_set(target, pRT, w, h);

    // OpenGL doesn't differentiate between color and depth targets
    pZRT = pRT;
}

void CRT::destroy()
{
    if (pTexture._get())
    {
        pTexture->surface_set(target, 0);
        pTexture = nullptr;
    }
    GLTextureBindings::DeleteTextures(1, &pRT);
    pRT = 0;
    pZRT = 0;
}

void CRT::reset_begin()
{
    destroy();
}

void CRT::reset_end()
{
    // CRT::create() has no slices/flags concept, so pass the defaults rather
    // than accidentally feeding dwFlags into the slices_num slot.
    create(cName.c_str(), dwWidth, dwHeight, fmt, sampleCount);
}

void CRT::resolve_into(CRT& destination) const
{
    glReadBuffer(GL_COLOR_ATTACHMENT0);
    GLHardwareState::InvalidateDrawBuffers();
    glDrawBuffer(GL_COLOR_ATTACHMENT1);

    constexpr GLenum buffers[] = { GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1 };
    RCache.set_RT(pRT, 0);
    RCache.set_RT(destination.pRT, 1);

    XR_GL_CHECK_FBO();
    GLHardwareState::SetDrawBuffers(GLsizei(std::size(buffers)), buffers, CBackend::gles_state_rebind_enabled());

    CHK_GL(glBlitFramebuffer(0, 0, dwWidth, dwHeight, 0, 0, destination.dwWidth, destination.dwHeight,
        GL_COLOR_BUFFER_BIT, GL_NEAREST));
}

void resptrcode_crt::create(LPCSTR Name, u32 w, u32 h, D3DFORMAT f, u32 SampleCount /*= 1*/, u32 slices_num /*=1*/, Flags32 flags /*= {}*/)
{
    _set(RImplementation.Resources->_CreateRT(Name, w, h, f, SampleCount, 1, flags));
}
} // namespace xray::render::RENDER_NAMESPACE
