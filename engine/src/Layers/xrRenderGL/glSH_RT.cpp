#include "stdafx.h"
#include "glTextureBindings.h"
#pragma hdrstop

#include "../xrRender/ResourceManager.h"
#include "glTextureUtils.h"

namespace xray::render::RENDER_NAMESPACE
{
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

    // Check width-and-height of render target surface
    // XXX: While seemingly silly, assert w/h are positive?
    if (w > u32(max_width)) return;
    if (h > u32(max_height)) return;

    RImplementation.Resources->Evict();

    target = (SampleCount > 1) ? GL_TEXTURE_2D_MULTISAMPLE : GL_TEXTURE_2D;
    glGenTextures(1, &pRT);
    GLTextureBindings::Bind(target, pRT);
    if (SampleCount > 1)
        CHK_GL(glTexImage2DMultisample(GL_TEXTURE_2D_MULTISAMPLE, SampleCount, glTextureUtils::ConvertTextureFormat(fmt), w,
        h, GL_FALSE));
    else
        CHK_GL(glTexStorage2D(GL_TEXTURE_2D, 1, glTextureUtils::ConvertTextureFormat(fmt), w, h));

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
