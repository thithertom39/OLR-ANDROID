#include "stdafx.h"
#pragma hdrstop

#include "../xrRender/ResourceManager.h"
#include "glTextureBindings.h"

#ifdef XR_PLATFORM_WINDOWS // TODO
#include "xrEngine/tntQAVI.h"
#endif
#include "xrEngine/xrTheora_Surface.h"

#define PRIORITY_HIGH   12
#define PRIORITY_NORMAL 8
#define PRIORITY_LOW    4

namespace xray::render::RENDER_NAMESPACE
{
namespace
{
void ClearGLErrors()
{
    while (glGetError() != GL_NO_ERROR)
    {
    }
}
} // namespace

void resptrcode_texture::create(LPCSTR _name)
{
    _set(RImplementation.Resources->_CreateTexture(_name));
}

//////////////////////////////////////////////////////////////////////
// Construction/Destruction
//////////////////////////////////////////////////////////////////////
CTexture::CTexture()
{
    pSurface = 0;
    pBuffer = 0;
    pAVI = nullptr;
    pTheora = nullptr;
    desc = GL_TEXTURE_2D;
    desc_cache = 0;
    m_width = 0;
    m_height = 0;
    seqMSPF = 0;
    flags.MemoryUsage = 0;
    flags.bLoaded = false;
    flags.bUser = false;
    flags.seqCycles = FALSE;
    m_material = 1.0f;
    bind = fastdelegate::FastDelegate2<CBackend&,u32>(this, &CTexture::apply_load);
}

CTexture::~CTexture()
{
    Unload();
    // release external reference
    RImplementation.Resources->_DeleteTexture(this);
}

void CTexture::surface_set(GLenum target, GLuint surf, u32 width, u32 height)
{
    desc = target;
    pSurface = surf;
    m_width = surf ? static_cast<GLint>(width) : 0;
    m_height = surf ? static_cast<GLint>(height) : 0;
    desc_cache = m_width && m_height ? surf : 0;
}

GLuint CTexture::surface_get() const
{
    return pSurface;
}

void CTexture::PostLoad()
{
    if (pTheora) bind = fastdelegate::FastDelegate2<CBackend&,u32>(this, &CTexture::apply_theora);
    else if (pAVI) bind = fastdelegate::FastDelegate2<CBackend&,u32>(this, &CTexture::apply_avi);
    else if (!seqDATA.empty()) bind = fastdelegate::FastDelegate2<CBackend&,u32>(this, &CTexture::apply_seq);
    else bind = fastdelegate::FastDelegate2<CBackend&,u32>(this, &CTexture::apply_normal);
}

void CTexture::apply_load(CBackend& cmd_list, u32 dwStage)
{
    GLTextureBindings::Activate(dwStage, CBackend::gles_state_rebind_enabled());
    if (!flags.bLoaded) Load();
    else PostLoad();
    bind(cmd_list, dwStage);
};

void CTexture::apply_theora(CBackend& cmd_list, u32 dwStage)
{
    GLTextureBindings::Activate(dwStage, CBackend::gles_state_rebind_enabled());
    GLTextureBindings::Bind(desc, pSurface, CBackend::gles_state_rebind_enabled());

    if (pTheora->Update(m_play_time != 0xFFFFFFFF ? m_play_time : Device.dwTimeContinual))
    {
        u32 _w = pTheora->Width(true);
        u32 _h = pTheora->Height(true);
        int _pos = 0;

#if defined(XR_PLATFORM_ANDROID) || defined(XRAY_USE_GLES)
        // Direct CPU upload avoiding Adreno driver logcat spam ("CPU path taken to copy PBO ...") and extra copies
        thread_local xr_vector<u32> s_theora_cpu_buffer;
        if (s_theora_cpu_buffer.size() < _w * _h)
            s_theora_cpu_buffer.resize(_w * _h);

        pTheora->DecompressFrame(s_theora_cpu_buffer.data(), 0, _pos);
        CHK_GL(glTexSubImage2D(desc, 0, 0, 0, _w, _h, GL_RGBA, GL_UNSIGNED_BYTE, s_theora_cpu_buffer.data()));
#else
        u32* pBits;

        // Clear and map buffer for writing
        glBindBuffer(GL_PIXEL_UNPACK_BUFFER, pBuffer);
        CHK_GL(glBufferData(GL_PIXEL_UNPACK_BUFFER, _w * _h * 4, nullptr, GL_STREAM_DRAW)); // Invalidate buffer
        CHK_GL(pBits = (u32*)glMapBuffer(GL_PIXEL_UNPACK_BUFFER, GL_WRITE_ONLY));

        // Write to the buffer and copy it to the texture
        if (pBits)
        {
            pTheora->DecompressFrame(pBits, 0, _pos);
            CHK_GL(glUnmapBuffer(GL_PIXEL_UNPACK_BUFFER));
            CHK_GL(glTexSubImage2D(desc, 0, 0, 0, _w, _h, GL_BGRA, GL_UNSIGNED_BYTE, nullptr));
        }

        // Unmap the buffer to restore normal texture functionality
        glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
#endif
    }
};

void CTexture::apply_avi(CBackend& cmd_list, u32 dwStage) const
{
    GLTextureBindings::Activate(dwStage, CBackend::gles_state_rebind_enabled());
    GLTextureBindings::Bind(desc, pSurface, CBackend::gles_state_rebind_enabled());

#ifdef XR_PLATFORM_WINDOWS // TODO
    if (pAVI->NeedUpdate())
    {
        // AVI
        u8* ptr{};
        pAVI->GetFrame(&ptr);
        CHK_GL(glTexSubImage2D(desc, 0, 0, 0, m_width, m_height,
            GL_RGBA, GL_UNSIGNED_BYTE, ptr));
    }
#endif
};

void CTexture::apply_seq(CBackend& cmd_list, u32 dwStage)
{
    // SEQ
    u32 frame = Device.dwTimeContinual / seqMSPF; //Device.dwTimeGlobal
    u32 frame_data = seqDATA.size();
    u32 frame_id = frame % (flags.seqCycles ? frame_data * 2 : frame_data);
    if (frame_id >= frame_data)
        frame_id = frame_data * 2 - 1 - frame_id;
    pSurface = seqDATA[frame_id];
    m_width = seqDimensions[frame_id].first;
    m_height = seqDimensions[frame_id].second;
    desc_cache = m_width && m_height ? pSurface : 0;

    GLTextureBindings::Activate(dwStage, CBackend::gles_state_rebind_enabled());
    GLTextureBindings::Bind(desc, pSurface, CBackend::gles_state_rebind_enabled());
};

void CTexture::apply_normal(CBackend& cmd_list, u32 dwStage) const
{
    GLTextureBindings::BindAtUnit(dwStage, desc, pSurface, CBackend::gles_state_rebind_enabled());
};

void CTexture::Preload()
{
    m_bumpmap = RImplementation.Resources->m_textures_description.GetBumpName(cName);
    m_material = RImplementation.Resources->m_textures_description.GetMaterial(cName);
}

void CTexture::Load(bool* outOfMemory)
{
    if (outOfMemory)
        *outOfMemory = false;
    flags.bLoaded = true;
    // A loaded sequence has no current surface until its first bind.
    if (pSurface || !seqDATA.empty())
        return;
    desc_cache = 0;
    m_width = 0;
    m_height = 0;

    flags.bUser = false;
    flags.MemoryUsage = 0;
    if (nullptr == cName.c_str())
        return;
    if (0 == xr_stricmp(cName.c_str(), "$null")) return;
    // we need to check only the beginning of the string,
    // so let's use strncmp instead of strstr.
    if (0 == strncmp(cName.c_str(), "$user$", sizeof("$user$") - 1))
    {
        flags.bUser = true;
        return;
    }

    ZoneScoped;

    Preload();

    // Check for OGM
    string_path fn;
    if (FS.exist(fn, "$game_textures$", cName.c_str(), ".ogm"))
    {
        // AVI
        pTheora = xr_new<CTheoraSurface>();
        m_play_time = 0xFFFFFFFF;

        if (!pTheora->Load(fn))
        {
            Msg("! Can't open video stream [%s]", fn);
            xr_delete(pTheora);
            return;
        }
        else
        {
            flags.MemoryUsage = pTheora->Width(true) * pTheora->Height(true) * 4;
            pTheora->Play(TRUE, Device.dwTimeContinual);

            // Now create texture
            GLuint pTexture = 0;
            u32 _w = pTheora->Width(true);
            u32 _h = pTheora->Height(true);

            ClearGLErrors();

#if !defined(XR_PLATFORM_ANDROID) && !defined(XRAY_USE_GLES)
            glGenBuffers(1, &pBuffer);
            glBindBuffer(GL_PIXEL_UNPACK_BUFFER, pBuffer);
            CHK_GL(glBufferData(GL_PIXEL_UNPACK_BUFFER, flags.MemoryUsage, nullptr, GL_STREAM_DRAW));
            glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
#endif

            glGenTextures(1, &pTexture);
            GLTextureBindings::Bind(GL_TEXTURE_2D, pTexture);
            CHK_GL(glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, 0));
            CHK_GL(glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0));
            CHK_GL(glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR));
            CHK_GL(glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR));
            CHK_GL(glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE));
            CHK_GL(glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE));
#if defined(XR_PLATFORM_ANDROID) || defined(XRAY_USE_GLES)
            CHK_GL(glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, _w, _h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr));
            CHK_GL(glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_R, GL_BLUE));
            CHK_GL(glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_B, GL_RED));
#else
            CHK_GL(glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, _w, _h, 0, GL_BGRA, GL_UNSIGNED_BYTE, nullptr));
#endif

            pSurface = pTexture;
            desc = GL_TEXTURE_2D;
            GLenum err = glGetError();
            if (err != GL_NO_ERROR)
            {
                Msg("Invalid video stream: 0x%x", err);
                if (outOfMemory)
                    *outOfMemory = err == GL_OUT_OF_MEMORY;
                xr_delete(pTheora);
                GLTextureBindings::DeleteTextures(1, &pSurface);
                pSurface = 0;
                flags.MemoryUsage = 0;
            }
            else
                surface_set(GL_TEXTURE_2D, pTexture, _w, _h);
        }
    }
    else if (FS.exist(fn, "$game_textures$", cName.c_str(), ".avi"))
    {
#ifdef XR_PLATFORM_WINDOWS // TODO
        // AVI
        pAVI = xr_new<CAviPlayerCustom>();

        if (!pAVI->Load(fn))
        {
            xr_delete(pAVI);
            FATAL("Can't open video stream");
        }
        else
        {
            flags.MemoryUsage = pAVI->m_dwWidth * pAVI->m_dwHeight * 4;

            // Create pixel buffer object
            glGenBuffers(1, &pBuffer);
            glBindBuffer(GL_PIXEL_UNPACK_BUFFER, pBuffer);
            CHK_GL(glBufferData(GL_PIXEL_UNPACK_BUFFER, flags.MemoryUsage, nullptr, GL_STREAM_DRAW));

            // Now create texture to copy PBO into
            GLuint pTexture = 0;
            glGenTextures(1, &pTexture);
            GLTextureBindings::Bind(GL_TEXTURE_2D, pTexture);
            CHK_GL(glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, pAVI->m_dwWidth, pAVI->m_dwHeight));

            pSurface = pTexture;
            desc = GL_TEXTURE_2D;
            if (glGetError() != GL_NO_ERROR)
            {
                FATAL("Invalid video stream");
                xr_delete(pAVI);
                pSurface = 0;
            }
            else
                surface_set(GL_TEXTURE_2D, pTexture, pAVI->m_dwWidth, pAVI->m_dwHeight);
        }
#endif
    }
    else if (FS.exist(fn, "$game_textures$", cName.c_str(), ".seq"))
    {
        string256 buffer;
        IReader* _fs = FS.r_open(fn);
        if (!_fs)
        {
            Msg("! Can't open texture sequence [%s]", fn);
            return;
        }

        if (_fs->eof() || !_fs->try_r_string(buffer, sizeof buffer))
        {
            Msg("! Invalid texture sequence header in [%s]", fn);
            FS.r_close(_fs);
            return;
        }
        flags.seqCycles = xr_stricmp(buffer, "cycled") == 0;
        if (flags.seqCycles && (_fs->eof() || !_fs->try_r_string(buffer, sizeof buffer)))
        {
            Msg("! Missing or oversized texture sequence FPS in [%s]", fn);
            FS.r_close(_fs);
            return;
        }
        const long fps = strtol(buffer, nullptr, 10);
        if (fps < 1 || fps > 1000)
        {
            Msg("! Invalid texture sequence FPS in [%s]: [%s] (expected 1..1000)", fn, buffer);
            FS.r_close(_fs);
            return;
        }
        seqMSPF = 1000 / fps;

        while (!_fs->eof())
        {
            if (!_fs->try_r_string(buffer, sizeof buffer))
            {
                Msg("! Ignoring oversized frame name in texture sequence [%s]", fn);
                continue;
            }
            _Trim(buffer);
            if (!buffer[0])
                continue;

            u64 mem = 0;
            GLenum target = GL_TEXTURE_2D;
            GLint width = 0, height = 0;
            bool exhausted = false;
            const GLuint frame = RImplementation.texture_load(buffer, mem, target, width, height, exhausted);
            if (exhausted)
            {
                FS.r_close(_fs);
                if (seqDATA.empty())
                    desc = target;
                Unload();
                flags.bLoaded = true;
                if (outOfMemory)
                    *outOfMemory = true;
                PostLoad();
                return;
            }
            if (!frame)
                continue;

            if (!seqDATA.empty() && target != desc)
            {
                Msg("! Ignoring frame [%s] in texture sequence [%s]: expected target 0x%x, got 0x%x",
                    buffer, fn, desc, target);
                GLTextureBindings::DeleteTextures(1, &frame);
                continue;
            }
            desc = target;
            seqDATA.push_back(frame);
            seqDimensions.emplace_back(width, height);
            flags.MemoryUsage += mem;
        }
        if (!seqDimensions.empty())
        {
            m_width = seqDimensions.front().first;
            m_height = seqDimensions.front().second;
        }
        FS.r_close(_fs);
    }
    else
    {
        // Normal texture
        u64 mem = 0;
        bool exhausted = false;
        pSurface = RImplementation.texture_load(cName.c_str(), mem, desc, m_width, m_height, exhausted);
        if (outOfMemory)
            *outOfMemory = exhausted;

        // Calc memory usage and preload into vid-mem
        if (pSurface)
        {
            // pSurface->SetPriority	(PRIORITY_NORMAL);
            flags.MemoryUsage = mem;
            if (m_width && m_height)
                desc_cache = pSurface;
        }
    }

    PostLoad();
}

void CTexture::Unload()
{
    ZoneScoped;
#ifdef DEBUG
    string_path				msg_buff;
    sprintf_s(msg_buff, sizeof(msg_buff), "* Unloading texture [%s] pSurface ID=%d", cName.c_str(), pSurface);
#endif // DEBUG

    //.	if (flags.bLoaded)		Msg		("* Unloaded: %s",cName.c_str());

    flags.bLoaded = FALSE;
    flags.MemoryUsage = 0;
    if (!seqDATA.empty())
    {
        GLTextureBindings::DeleteTextures(static_cast<GLsizei>(seqDATA.size()), seqDATA.data());
        seqDATA.clear();
        seqDimensions.clear();
        pSurface = 0;
    }

    GLTextureBindings::DeleteTextures(1, &pSurface);
    pSurface = 0;
    desc_cache = 0;
    m_width = 0;
    m_height = 0;
    if (pBuffer)
    {
        CHK_GL(glDeleteBuffers(1, &pBuffer));
        GLHardwareState::InvalidateGeometry();
        pBuffer = 0;
    }

#ifdef XR_PLATFORM_WINDOWS
    xr_delete(pAVI);
#endif
    xr_delete(pTheora);

    bind = fastdelegate::FastDelegate2<CBackend&,u32>(this, &CTexture::apply_load);
}

void CTexture::desc_update()
{
    desc_cache = pSurface;
#if defined(XR_PLATFORM_ANDROID) || defined(XRAY_USE_GLES)
    if (!GLAD_GL_ES_VERSION_3_1)
        return;
#endif
    if (!glGetTexLevelParameteriv)
        return;
    if (pSurface && (GL_TEXTURE_2D == desc || GL_TEXTURE_2D_MULTISAMPLE == desc))
    {
        // Size queries can run after set_Element and before its draw. Preserve
        // that pass's binding independently of which unit was last activated.
        GLint previous = 0;
        CHK_GL(glGetIntegerv(desc == GL_TEXTURE_2D ? GL_TEXTURE_BINDING_2D :
            GL_TEXTURE_BINDING_2D_MULTISAMPLE, &previous));
        GLTextureBindings::Bind(desc, pSurface);
        CHK_GL(glGetTexLevelParameteriv(desc, 0, GL_TEXTURE_WIDTH, &m_width));
        CHK_GL(glGetTexLevelParameteriv(desc, 0, GL_TEXTURE_HEIGHT, &m_height));
        GLTextureBindings::Bind(desc, static_cast<GLuint>(previous));
    }
}

void CTexture::video_Play(BOOL looped, u32 _time)
{
    if (pTheora) pTheora->Play(looped, _time != 0xFFFFFFFF ? (m_play_time = _time) : Device.dwTimeContinual);
}

void CTexture::video_Pause(BOOL state) const
{
    if (pTheora) pTheora->Pause(state);
}

void CTexture::video_Stop() const
{
    if (pTheora) pTheora->Stop();
}

BOOL CTexture::video_IsPlaying() const
{
    return pTheora ? pTheora->IsPlaying() : FALSE;
}
} // namespace xray::render::RENDER_NAMESPACE
