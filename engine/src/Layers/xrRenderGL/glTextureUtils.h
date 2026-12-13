#pragma once

#ifdef USE_OGL

namespace xray::render::RENDER_NAMESPACE
{
namespace glTextureUtils
{
struct TextureFormat
{
    GLenum internal;
    GLenum external;
    GLenum type;
};

TextureFormat ConvertTextureFormat(D3DFORMAT dx9FMT);
} // namespace glTextureUtils
} // namespace xray::render::RENDER_NAMESPACE

#endif // USE_OGL
