#include "stdafx.h"

//#include "xr_effgamma.h"
#include "xrCore/Media/Image.hpp"
#include "xrEngine/xrImage_Resampler.h"

#include <gli/gli.hpp>

namespace xray::render::RENDER_NAMESPACE
{
using namespace XRay::Media;

#define GAMESAVE_SIZE 128

#define SM_FOR_SEND_WIDTH 640
#define SM_FOR_SEND_HEIGHT 480

namespace
{
bool ReadScreenshotPixels(void* pixels)
{
    for (unsigned i = 0; i < 8; ++i)
    {
        const GLenum error = glGetError();
        if (error == GL_NO_ERROR)
            break;
        Msg("! OpenGL: 0x%x before screenshot readback", error);
    }

    constexpr GLenum packSettings[] = {
        GL_PACK_ALIGNMENT, GL_PACK_ROW_LENGTH, GL_PACK_SKIP_ROWS, GL_PACK_SKIP_PIXELS
    };
    constexpr GLint tightPack[] = {1, 0, 0, 0};
    GLint previousPack[std::size(packSettings)]{};
    GLint previousBuffer = 0;
    glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING, &previousBuffer);
    glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    for (size_t i = 0; i < std::size(packSettings); ++i)
    {
        glGetIntegerv(packSettings[i], &previousPack[i]);
        glPixelStorei(packSettings[i], tightPack[i]);
    }

    glReadPixels(0, 0, Device.dwWidth, Device.dwHeight, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    const GLenum error = glGetError();

    for (size_t i = 0; i < std::size(packSettings); ++i)
        glPixelStorei(packSettings[i], previousPack[i]);
    glBindBuffer(GL_PIXEL_PACK_BUFFER, static_cast<GLuint>(previousBuffer));

    if (error != GL_NO_ERROR)
        Msg("! OpenGL: 0x%x reading screenshot of %ux%u", error, Device.dwWidth, Device.dwHeight);
    return error == GL_NO_ERROR;
}
} // namespace

void CRender::Screenshot(ScreenshotMode mode /*= SM_NORMAL*/, pcstr name /*= nullptr*/)
{
    switch (mode)
    {
    case SM_NORMAL:
    {
        pcstr extension = "jpg";

        string64 time;
        string_path buf;
        xr_sprintf(buf, sizeof(buf), "ss_%s_%s_(%s).%s", Core.UserName, timestamp(time),
            g_pGameLevel ? g_pGameLevel->name().c_str() : "mainmenu", extension);

        const size_t pixelCount = size_t(Device.dwWidth) * Device.dwHeight;
        xr_vector<u8> pixels(pixelCount * 4);
        if (!ReadScreenshotPixels(pixels.data()))
            break;

        // Keep RGB input for JPEG libraries without RGBA extensions.
        for (size_t pixel = 0; pixel < pixelCount; ++pixel)
            std::memmove(pixels.data() + pixel * 3, pixels.data() + pixel * 4, 3);

        IWriter* fs = FS.w_open("$screenshots$", buf);
        if (!fs)
        {
            Msg("! Failed to open the screenshot file: %s", buf);
            break;
        }

        Image img{ Device.dwWidth, Device.dwHeight, pixels.data(), ImageDataFormat::RGB8 };
        if (!img.SaveJPEG(*fs, 100, true))
            Log("! Failed to make a screenshot.");

        FS.w_close(fs);
        break;
    }

    case SM_FOR_GAMESAVE:
    {
        VERIFY(name);

        xr_vector<u32> pixels(size_t(Device.dwWidth) * Device.dwHeight);
        if (!ReadScreenshotPixels(pixels.data()))
            break;

        // OpenGL returns the bottom row first. DDS textures use the top row first.
        const size_t rowSize = Device.dwWidth;
        for (u32 y = 0; y < Device.dwHeight / 2; ++y)
        {
            auto top = pixels.begin() + y * rowSize;
            auto bottom = pixels.begin() + (Device.dwHeight - y - 1) * rowSize;
            std::swap_ranges(top, top + rowSize, bottom);
        }

        xr_vector<u32> resized(GAMESAVE_SIZE * GAMESAVE_SIZE);
        imf_Process(resized.data(), GAMESAVE_SIZE, GAMESAVE_SIZE, pixels.data(),
            Device.dwWidth, Device.dwHeight, imf_box);

        gli::texture2d texture(gli::FORMAT_RGBA8_UNORM_PACK8,
            gli::texture2d::extent_type(GAMESAVE_SIZE, GAMESAVE_SIZE), 1);
        std::memcpy(texture.data(), resized.data(), resized.size() * sizeof(resized.front()));

        std::vector<char> encoded;
        if (!gli::save_dds(texture, encoded))
        {
            Log("! Failed to encode the game-save screenshot.");
            break;
        }

        IWriter* fs = FS.w_open(name);
        if (!fs)
        {
            Msg("! Failed to open the game-save screenshot file: %s", name);
            break;
        }

        fs->w(encoded.data(), encoded.size());
        FS.w_close(fs);
        break;
    }

    default:
        VERIFY(!"CRender::Screenshot. This screenshot type is not supported for OGL.");
    }
}
} // namespace xray::render::RENDER_NAMESPACE
