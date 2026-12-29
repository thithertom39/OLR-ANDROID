// Texture.cpp: implementation of the CTexture class.
//
//////////////////////////////////////////////////////////////////////

#include "stdafx.h"
#include "xrCore/AndroidCpuProfile.h"
#include "glTextureBindings.h"
#include "xrEngine/frame_trace.h"

#include <gli/gli.hpp>
#include <chrono>
#include <memory>

#define BCDEC_IMPLEMENTATION
#include "bcdec.h"

namespace xray::render::RENDER_NAMESPACE
{
namespace
{
// Fast DXT1/3/5 -> RGBA8 decode via bcdec (an order of magnitude faster than
// gli's per-texel convert). Returns an empty texture when the format/target
// combination is not handled; the caller then falls back to gli::convert.
enum class FastDxtKind
{
    None,
    BC1,
    BC2,
    BC3
};

FastDxtKind fast_dxt_kind(gli::format f)
{
    switch (f)
    {
    case gli::FORMAT_RGB_DXT1_UNORM_BLOCK8:
    case gli::FORMAT_RGB_DXT1_SRGB_BLOCK8:
    case gli::FORMAT_RGBA_DXT1_UNORM_BLOCK8:
    case gli::FORMAT_RGBA_DXT1_SRGB_BLOCK8:
        return FastDxtKind::BC1;
    case gli::FORMAT_RGBA_DXT3_UNORM_BLOCK16:
    case gli::FORMAT_RGBA_DXT3_SRGB_BLOCK16:
        return FastDxtKind::BC2;
    case gli::FORMAT_RGBA_DXT5_UNORM_BLOCK16:
    case gli::FORMAT_RGBA_DXT5_SRGB_BLOCK16:
        return FastDxtKind::BC3;
    default:
        return FastDxtKind::None;
    }
}

void fast_dxt_block(FastDxtKind kind, const u8* src, u8* dst, int dstPitch)
{
    switch (kind)
    {
    case FastDxtKind::BC1:
        bcdec_bc1(src, dst, dstPitch);
        break;
    case FastDxtKind::BC2:
        bcdec_bc2(src, dst, dstPitch);
        break;
    case FastDxtKind::BC3:
        bcdec_bc3(src, dst, dstPitch);
        break;
    default:
        break;
    }
}

// Decodes one mip level; handles partial (sub-4x4) tail mips via temp block.
void fast_dxt_level(FastDxtKind kind, const u8* src, u8* dst, u32 w, u32 h, size_t srcRowBlocks, size_t blockBytes, size_t dstPitch)
{
    const u32 bw = (w + 3) / 4;
    const u32 bh = (h + 3) / 4;
    u8 tmp[4 * 4 * 4];
    for (u32 by = 0; by < bh; ++by)
    {
        for (u32 bx = 0; bx < bw; ++bx)
        {
            const u8* s = src + (size_t(by) * srcRowBlocks + bx) * blockBytes;
            const u32 cw = (bx + 1) * 4 <= w ? 4 : w - bx * 4;
            const u32 ch = (by + 1) * 4 <= h ? 4 : h - by * 4;
            u8* d = dst + size_t(by) * 4 * dstPitch + size_t(bx) * 4 * 4;
            if (cw == 4 && ch == 4)
            {
                fast_dxt_block(kind, s, d, (int)dstPitch);
            }
            else
            {
                fast_dxt_block(kind, s, tmp, 16);
                for (u32 row = 0; row < ch; ++row)
                    CopyMemory(d + size_t(row) * dstPitch, tmp + size_t(row) * 16, size_t(cw) * 4);
            }
        }
    }
}

void fast_dxt_rows(FastDxtKind kind, const gli::texture& src, size_t face, size_t level, u32 firstRow, u32 rows, u8* dst)
{
    const u32 w = u32(src.extent(level).x);
    const size_t blocksPerRow = (size_t(w) + 3) / 4;
    const size_t blockBytes = kind == FastDxtKind::BC1 ? 8 : 16;
    const auto* blocks = static_cast<const u8*>(src.data(0, face, level));
    const size_t offset = (firstRow / 4) * blocksPerRow * blockBytes;
    fast_dxt_level(kind, blocks + offset, dst, w, rows, blocksPerRow, blockBytes, size_t(w) * 4);
}

gli::texture fast_dxt_decode(const gli::texture& src)
{
    const FastDxtKind kind = fast_dxt_kind(src.format());
    if (kind == FastDxtKind::None)
        return gli::texture();
    if (src.target() != gli::TARGET_2D && src.target() != gli::TARGET_CUBE)
        return gli::texture();


    const gli::texture2d::extent_type baseExtent((gli::texture::size_type)src.extent().x, (gli::texture::size_type)src.extent().y);
    const gli::format decodedFormat = gli::is_srgb(src.format()) ?
        gli::FORMAT_RGBA8_SRGB_PACK8 : gli::FORMAT_RGBA8_UNORM_PACK8;
    gli::texture dst;
    if (src.target() == gli::TARGET_2D)
        dst = gli::texture2d(decodedFormat, baseExtent, src.levels(), src.swizzles());
    else
        dst = gli::texture_cube(decodedFormat, baseExtent, src.levels(), src.swizzles());

    for (gli::texture::size_type face = 0; face < dst.faces(); ++face)
    {
        for (gli::texture::size_type level = 0; level < dst.levels(); ++level)
        {
            fast_dxt_rows(kind, src, face, level, 0, u32(src.extent(level).y), static_cast<u8*>(dst.data(0, face, level)));
        }
    }
    return dst;
}

class ScopedTextureUnpackAlignment
{
public:
    explicit ScopedTextureUnpackAlignment(bool needsTightRows)
    {
        if (needsTightRows)
        {
            glGetIntegerv(GL_UNPACK_ALIGNMENT, &previous);
            if (previous > 1)
                glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        }
    }

    ~ScopedTextureUnpackAlignment()
    {
        if (previous > 1)
            glPixelStorei(GL_UNPACK_ALIGNMENT, previous);
    }

private:
    GLint previous = 1;
};

using LoadClock = std::chrono::steady_clock;

struct TextureUpload
{
    GLuint id = 0;
    GLenum target = 0;
    GLint width = 0;
    GLint height = 0;
    u64 bytes = 0;
    bool outOfMemory = false;
};

TextureUpload upload_texture(gli::texture texture, pcstr fn, size_t imgSize, bool audit,
    LoadClock::time_point readBegin, ft::TextureLoadScope& loadTrace);
} // namespace
void fix_texture_name(pstr fn)
{
    pstr _ext = strext(fn);
    if (_ext &&
        (0 == xr_stricmp(_ext, ".tga") ||
            0 == xr_stricmp(_ext, ".dds") ||
            0 == xr_stricmp(_ext, ".ktx") ||
            0 == xr_stricmp(_ext, ".bmp") ||
            0 == xr_stricmp(_ext, ".ogm")))
        *_ext = 0;
}

GLuint CRender::texture_load(LPCSTR fRName, u64& ret_msize, GLenum& ret_desc, GLint& width, GLint& height,
    bool& outOfMemory)
{
    [[maybe_unused]] AndroidCpuProfile::Scope olrTiming(AndroidCpuProfile::Phase::TextureLoad);
    ret_msize = 0;
    width = 0;
    height = 0;
    outOfMemory = false;
    R_ASSERT1_CURE(fRName && fRName[0], { return 0; });

    string_path fname;
    xr_strcpy(fname, fRName);
    fix_texture_name(fname);
    constexpr pcstr folders[] = { "$level$", "$game_saves$", "$game_textures$" };
    const bool isBump = strstr(fname, "_bump") != nullptr;
    const pcstr replacement = isBump ?
        (strstr(fname, "_bump#") ? "ed\\ed_dummy_bump#" : "ed\\ed_dummy_bump") :
        "ed\\ed_not_existing_texture";
    size_t folderIndex = 0;
    bool isKtxOverride = false;
    string_path fn;

    for (; folderIndex < std::size(folders); ++folderIndex)
    {
        // FS.exist resolves the file path. Within each folder prefer KTX, then DDS.
        isKtxOverride = FS.exist(fn, folders[folderIndex], fname, ".ktx");
        if (isKtxOverride || FS.exist(fn, folders[folderIndex], fname, ".dds"))
            break;
    }

    if (folderIndex == std::size(folders))
    {
        Msg("! Can't find texture '%s'", fname);
        if (!FS.exist(fn, "$game_textures$", replacement, ".dds"))
            return 0;
        if (isBump)
            Msg("! Fallback to default bump map: %s", fname);
    }

    const bool audit = strstr(Core.Params, "-gles_texture_audit") != nullptr;
    ft::TextureLoadScope loadTrace(audit, fn);
    const auto loadTexture = [&](pcstr path, bool ktx) -> TextureUpload {
        const auto readBegin = audit ? LoadClock::now() : LoadClock::time_point{};
        if (path != fn)
            loadTrace.fallback(path);
        IReader* reader = FS.r_open(path);
        if (!reader)
        {
            Msg("! OpenGL: unable to read texture '%s'", path);
            return {};
        }
        const size_t imgSize = reader->length();
        const auto* data = reinterpret_cast<const char*>(reader->pointer());
        auto texture = ktx ? gli::load_ktx(data, imgSize) : gli::load_dds(data, imgSize);
        FS.r_close(reader); // GLI owns the copied image data.
        if (texture.empty())
        {
            Msg("! OpenGL: unreadable texture layout '%s' (%zu bytes)", path, imgSize);
            return {};
        }

        const auto target = texture.target();
        bool supported = target == gli::TARGET_2D || target == gli::TARGET_CUBE || target == gli::TARGET_3D ||
            (!ktx && target == gli::TARGET_CUBE_ARRAY);
#if defined(XR_PLATFORM_ANDROID) || defined(XRAY_USE_GLES)
        if (supported && ktx && gli::is_compressed(texture.format()) && !gli::has_decoder(texture.format()))
        {
            const gli::gl profile(gli::gl::PROFILE_ES30);
            const GLenum internal = profile.translate(texture.format(), texture.swizzles()).Internal;
            const bool etc2 = internal >= GL_COMPRESSED_R11_EAC && internal <= GL_COMPRESSED_SRGB8_ALPHA8_ETC2_EAC;
            supported = etc2 ? target != gli::TARGET_3D : HW.SupportsCompressedTexture(internal);
        }
#endif
        if (!supported)
        {
            Msg("! OpenGL: unsupported texture target or format in '%s'", path);
            return {};
        }
        return upload_texture(std::move(texture), path, imgSize, audit, readBegin, loadTrace);
    };

    auto uploaded = loadTexture(fn, isKtxOverride);
    GLenum expectedTarget = uploaded.target;
    if (!uploaded.id && !uploaded.outOfMemory && isKtxOverride)
    {
        for (; folderIndex < std::size(folders); ++folderIndex)
        {
            string_path original;
            if (!FS.exist(original, folders[folderIndex], fname, ".dds"))
                continue;
            uploaded = loadTexture(original, false);
            if (uploaded.target)
                expectedTarget = uploaded.target;
            if (uploaded.id)
            {
                Msg("! OpenGL: using original DDS '%s' after KTX '%s' could not be loaded", original, fn);
                break;
            }
            if (uploaded.outOfMemory)
                break;
        }
    }
    // Replacement images can only fill a 2D sampler.
    if (!uploaded.id && !uploaded.outOfMemory && (!expectedTarget || expectedTarget == GL_TEXTURE_2D))
    {
        string_path placeholder;
        if (FS.exist(placeholder, "$game_textures$", replacement, ".dds") &&
            xr_stricmp(fn, placeholder) != 0)
        {
            uploaded = loadTexture(placeholder, false);
            if (uploaded.id)
                Msg("! OpenGL: using '%s' in place of '%s'", placeholder, fn);
        }
    }
    if (uploaded.target || expectedTarget)
        ret_desc = uploaded.target ? uploaded.target : expectedTarget;
    if (uploaded.id)
    {
        width = uploaded.width;
        height = uploaded.height;
        ret_msize = uploaded.bytes;
    }
    outOfMemory = uploaded.outOfMemory;
    return uploaded.id;
}

namespace
{
TextureUpload upload_texture(gli::texture texture, pcstr fn, size_t imgSize, bool audit,
    LoadClock::time_point readBegin, ft::TextureLoadScope& loadTrace)
{
    const size_t encodedBytes = audit ? texture.size() : 0;
    const auto readEnd = audit ? LoadClock::now() : LoadClock::time_point{};
    bool cpuDecoded = false;
    size_t bandBufferLimit = 0;
    FastDxtKind streamDecode = FastDxtKind::None;

#if defined(XR_PLATFORM_ANDROID) || defined(XRAY_USE_GLES)
    gli::gl GL(gli::gl::PROFILE_ES30);
    const GLenum target = GL.translate(texture.target());
    const auto sourceExtent = texture.extent();
    const GLint limit = HW.MaxTextureExtent(target);
    if (limit > 0 && std::max({sourceExtent.x, sourceExtent.y, sourceExtent.z}) > limit)
    {
        Msg("! OpenGL: texture '%s' (%dx%dx%d) exceeds GLES dimension limit %d for target 0x%x",
            fn, sourceExtent.x, sourceExtent.y, sourceExtent.z, limit, target);
        return {0, target};
    }

    const gli::format sourceFormat = texture.format();
    const bool forceDxtDecode = strstr(Core.Params, "-forcecpudxt") != nullptr &&
        gli::is_s3tc_compressed(sourceFormat);
    if (gli::has_decoder(sourceFormat) && gli::is_compressed(sourceFormat) &&
        (forceDxtDecode || !HW.SupportsCompressedTexture(GL.translate(sourceFormat, texture.swizzles()).Internal)))
    {
        loadTrace.mark(ft::TextureLoadPhase::Decode);
#ifdef DEBUG
        Msg("* OpenGL: Decompressing texture '%s' on CPU -> RGBA8", fn);
#endif
        // Fast path: bcdec decodes DXT1/3/5 blocks an order of magnitude
        // faster than gli's per-texel convert. Toggle via r__fast_dxt.
        gli::texture fast;
        if (ps_r__fast_dxt)
        {
            bool streamDxt = strstr(Core.Params, "-gles_texture_stream_dxt") != nullptr;
#ifdef XR_PLATFORM_ANDROID
            // Bound temporary allocations for oversized software-decoded images.
            const bool forceBandedUpload = strstr(Core.Params, "-gles_dxt_band_upload") != nullptr;
            if (forceBandedUpload)
                bandBufferLimit = 4 * 1024 * 1024;
            else if (!strstr(Core.Params, "-gles_dxt_whole_mip"))
                bandBufferLimit = 16 * 1024 * 1024;
            const bool oversizedImage = bandBufferLimit && u64(sourceExtent.x) * sourceExtent.y * 4 > bandBufferLimit;
            streamDxt |= forceBandedUpload || oversizedImage || texture.target() == gli::TARGET_CUBE ||
                (texture.target() == gli::TARGET_2D && texture.levels() > 1);
#endif
            if (streamDxt && !strstr(Core.Params, "-gles_texture_full_dxt_decode") &&
                (texture.target() == gli::TARGET_2D || texture.target() == gli::TARGET_CUBE))
                streamDecode = fast_dxt_kind(sourceFormat);
            if (streamDecode == FastDxtKind::None)
                fast = fast_dxt_decode(texture);
        }
        if (streamDecode != FastDxtKind::None)
        {
            cpuDecoded = true;
        }
        else if (!fast.empty())
        {
            texture = fast;
            cpuDecoded = true;
        }
        else
        {
            constexpr gli::format target_format = gli::FORMAT_RGBA8_UNORM_PACK8;
            switch (texture.target())
            {
            case gli::TARGET_2D:
                texture = gli::convert(gli::texture2d(texture), target_format);
                break;
            case gli::TARGET_CUBE:
                texture = gli::convert(gli::texture_cube(texture), target_format);
                break;
            case gli::TARGET_2D_ARRAY:
                texture = gli::convert(gli::texture2d_array(texture), target_format);
                break;
            case gli::TARGET_3D:
                texture = gli::convert(gli::texture3d(texture), target_format);
                break;
            case gli::TARGET_CUBE_ARRAY:
                texture = gli::convert(gli::texture_cube_array(texture), target_format);
                break;
            default:
                break;
            }
            cpuDecoded = texture.format() != sourceFormat;
            if (cpuDecoded && gli::is_srgb(sourceFormat))
            {
                // The GLI BC decoder outputs normalized, still sRGB-encoded
                // bytes. Relabel the storage so OpenGL linearizes them once.
                texture = gli::texture(texture, texture.target(),
                    gli::FORMAT_RGBA8_SRGB_PACK8, texture.swizzles());
            }
        }
    }
#else
    gli::gl GL(gli::gl::PROFILE_GL33);
    const GLenum target = GL.translate(texture.target());
#endif

    const bool streaming = streamDecode != FastDxtKind::None;
    const gli::format uploadFormat = streaming ?
        (gli::is_srgb(texture.format()) ? gli::FORMAT_RGBA8_SRGB_PACK8 : gli::FORMAT_RGBA8_UNORM_PACK8) :
        texture.format();
    const bool compressedUpload = gli::is_compressed(uploadFormat);
    gli::gl::format const format = GL.translate(uploadFormat, texture.swizzles());
    const glm::tvec3<GLsizei> tex_extent(texture.extent());

    const auto uploadBegin = audit ? LoadClock::now() : LoadClock::time_point{};
    unsigned errors = 0;
    GLuint pTexture = 0;
    const TextureUpload rejected{0, target};
    const auto textureOutOfMemory = [&](const char* stage, int face = -1, int mip = -1) -> TextureUpload {
        Msg("! OpenGL: GL_OUT_OF_MEMORY during %s for '%s' (%dx%dx%d, format=0x%x, face=%d, mip=%d)",
            stage, fn, tex_extent.x, tex_extent.y, tex_extent.z, static_cast<unsigned>(format.Internal), face, mip);
        if (pTexture)
            GLTextureBindings::DeleteTextures(1, &pTexture);
        TextureUpload result = rejected;
        result.outOfMemory = true;
        return result;
    };
    const auto collectTextureErrors = [&](const char* stage) {
        bool outOfMemory = false;
        // Limit error recovery if the driver keeps reporting an error.
        for (unsigned i = 0; i < 16; ++i)
        {
            const GLenum error = glGetError();
            if (error == GL_NO_ERROR)
                break;
            ++errors;
            outOfMemory |= error == GL_OUT_OF_MEMORY;
            if (error != GL_OUT_OF_MEMORY)
                Msg("! OpenGL: 0x%x during %s for '%s'", error, stage, fn);
        }
        return outOfMemory;
    };
    loadTrace.mark(ft::TextureLoadPhase::Allocate);
    glGenTextures(1, &pTexture);
    if (!pTexture)
    {
        if (collectTextureErrors("texture creation"))
            return textureOutOfMemory("texture creation");
        Msg("! OpenGL: no texture name for '%s'", fn);
        return rejected;
    }
    GLTextureBindings::Bind(target, pTexture);

    glTexParameteri(target, GL_TEXTURE_BASE_LEVEL, 0);
    glTexParameteri(target, GL_TEXTURE_MAX_LEVEL, static_cast<GLint>(texture.levels() - 1));
    if (texture.levels() <= 1)
        glTexParameteri(target, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    else
        glTexParameteri(target, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(target, GL_TEXTURE_MAG_FILTER, GL_LINEAR);

#if defined(XR_PLATFORM_ANDROID) || defined(XRAY_USE_GLES)
    if (gli::gl::EXTERNAL_RED != format.External)
    {
        glTexParameteri(target, GL_TEXTURE_SWIZZLE_R, format.Swizzles[gli::SWIZZLE_RED]);
        glTexParameteri(target, GL_TEXTURE_SWIZZLE_G, format.Swizzles[gli::SWIZZLE_GREEN]);
        glTexParameteri(target, GL_TEXTURE_SWIZZLE_B, format.Swizzles[gli::SWIZZLE_BLUE]);
        glTexParameteri(target, GL_TEXTURE_SWIZZLE_A, format.Swizzles[gli::SWIZZLE_ALPHA]);
    }
#else
    if (gli::gl::EXTERNAL_RED != format.External) // skip for proper greyscale-alpha font textures
        glTexParameteriv(target, GL_TEXTURE_SWIZZLE_RGBA, &format.Swizzles[gli::SWIZZLE_RED]);
#endif

    // Storage selection must use its own error, rather than a pending error
    // from creating, configuring or previously using another GL object.
    if (collectTextureErrors("texture setup or preceding GL commands"))
        return textureOutOfMemory("texture setup or preceding GL commands");

    switch (texture.target())
    {
    case gli::TARGET_2D:
    case gli::TARGET_CUBE:
        glTexStorage2D(target, static_cast<GLint>(texture.levels()), format.Internal,
                       tex_extent.x, tex_extent.y);
        break;
    case gli::TARGET_3D:
    case gli::TARGET_CUBE_ARRAY:
        glTexStorage3D(target, static_cast<GLint>(texture.levels()), format.Internal,
                       tex_extent.x, tex_extent.y, tex_extent.z);
        break;
    default:
        NODEFAULT;
        break;
    }
    const unsigned errorsBeforeStorage = errors;
    if (collectTextureErrors("immutable texture storage"))
        return textureOutOfMemory("immutable texture storage");
    const bool use_storage = errors == errorsBeforeStorage;

    // GLI stores narrow uncompressed rows without the default four-byte padding.
    const ScopedTextureUnpackAlignment unpackAlignment(!compressedUpload && gli::block_size(uploadFormat) % 4 != 0);
    // Client uploads consume the input before returning, so the scratch buffer can be reused.
    const size_t largestImageBytes = streaming ? size_t(tex_extent.x) * size_t(tex_extent.y) * 4 : 0;
    const bool fitsBlockRow = size_t(tex_extent.x) <= bandBufferLimit / (4 * 4);
    bool bandedUpload = bandBufferLimit && streaming && use_storage && fitsBlockRow && largestImageBytes > bandBufferLimit;
    size_t decodedImageBytes = bandedUpload ? bandBufferLimit : largestImageBytes;
    // The decoder writes every texel in each upload, including partial blocks.
    std::unique_ptr<u8[]> decodedImage(decodedImageBytes ? new u8[decodedImageBytes] : nullptr);
    double streamedDecodeMs = 0;
    unsigned bandUploadCalls = 0;
    const auto decodeRows = [&](size_t face, size_t level, u32 firstRow, u32 rows) {
        loadTrace.mark(ft::TextureLoadPhase::Decode, static_cast<int>(face), static_cast<int>(level));
        const auto decodeBegin = audit ? LoadClock::now() : LoadClock::time_point{};
        fast_dxt_rows(streamDecode, texture, face, level, firstRow, rows, decodedImage.get());
        if (audit)
            streamedDecodeMs += std::chrono::duration<double, std::milli>(LoadClock::now() - decodeBegin).count();
    };
    for (size_t layer = 0; layer < texture.layers(); ++layer)
    {
        for (size_t face = 0; face < texture.faces(); ++face)
        {
            for (size_t level = 0; level < texture.levels(); ++level)
            {
                glm::tvec3<GLsizei> const tex_level_extent(texture.extent(level));
                GLenum sub_target = gli::is_target_cube(texture.target())
                         ? static_cast<GLenum>(GL_TEXTURE_CUBE_MAP_POSITIVE_X + face)
                         : target;
                const auto largestBandRows = bandedUpload ?
                    static_cast<GLsizei>((bandBufferLimit / (size_t(tex_level_extent.x) * 4)) & ~size_t(3)) : 0;
                if (bandedUpload && tex_level_extent.y > largestBandRows)
                {
                    GLenum error = GL_NO_ERROR;
                    for (GLsizei y = 0; y < tex_level_extent.y; y += largestBandRows)
                    {
                        // Except for the final rows, each band starts and ends on a BC block boundary.
                        const auto rows = std::min(largestBandRows, tex_level_extent.y - y);
                        decodeRows(face, level, y, rows);
                        loadTrace.mark(ft::TextureLoadPhase::Upload, static_cast<int>(face), static_cast<int>(level));
                        glTexSubImage2D(sub_target, static_cast<GLint>(level), 0, y, tex_level_extent.x, rows,
                            format.External, format.Type, decodedImage.get());
                        ++bandUploadCalls;
                        error = glGetError();
                        if (error != GL_NO_ERROR)
                            break;
                    }
                    if (error == GL_NO_ERROR)
                        continue; // Each band belongs to the already allocated mip level.
                    if (error == GL_OUT_OF_MEMORY || collectTextureErrors("banded texture upload"))
                        return textureOutOfMemory("banded texture upload", static_cast<int>(face), static_cast<int>(level));
                    ++errors;
                    Msg("! OpenGL: 0x%x during banded upload for '%s' (face=%zu, mip=%zu), retrying the entire mip",
                        error, fn, face, level);
                    bandedUpload = false;
                    // The failed band's contents are unused. Release it before allocating the full mip.
                    decodedImage.reset();
                    decodedImageBytes = largestImageBytes;
                    decodedImage.reset(new u8[decodedImageBytes]);
                }
                const void* data = texture.data(layer, face, level);
                if (streaming)
                {
                    decodeRows(face, level, 0, tex_level_extent.y);
                    data = decodedImage.get();
                }
                loadTrace.mark(ft::TextureLoadPhase::Upload, static_cast<int>(face), static_cast<int>(level));

                switch (texture.target())
                {
                case gli::TARGET_2D:
                case gli::TARGET_CUBE:
                {
                    if (compressedUpload)
                    {
                        if (use_storage)
                        {
                            glCompressedTexSubImage2D(sub_target, static_cast<GLint>(level),
                                        0, 0, tex_level_extent.x, tex_level_extent.y,
                                        format.Internal, static_cast<GLsizei>(texture.size(level)),
                                        data);
                        }
                        else
                        {
                            glCompressedTexImage2D(sub_target, static_cast<GLint>(level),
                                        format.Internal, tex_level_extent.x, tex_level_extent.y,
                                        0, static_cast<GLsizei>(texture.size(level)),
                                        data);
                        }
                    }
                    else
                    {
                        if (use_storage)
                        {
                            glTexSubImage2D(sub_target, static_cast<GLint>(level),
                                        0, 0, tex_level_extent.x, tex_level_extent.y,
                                        format.External, format.Type,
                                        data);
                        }
                        else
                        {
                            glTexImage2D(sub_target, static_cast<GLint>(level),
                                        format.Internal, tex_level_extent.x, tex_level_extent.y,
                                        0, format.External, format.Type,
                                        data);
                        }
                    }
                    break;
                }
                case gli::TARGET_3D:
                case gli::TARGET_CUBE_ARRAY:
                {
                    if (compressedUpload)
                    {
                        if (use_storage)
                        {
                            glCompressedTexSubImage3D(target, static_cast<GLint>(level),
                                        0, 0, 0, tex_level_extent.x, tex_level_extent.y, tex_level_extent.z,
                                        format.Internal, static_cast<GLsizei>(texture.size(level)),
                                        data);
                        }
                        else
                        {
                            glCompressedTexImage3D(target, static_cast<GLint>(level),
                                        format.Internal, tex_level_extent.x, tex_level_extent.y, tex_level_extent.z,
                                        0, static_cast<GLsizei>(texture.size(level)),
                                        data);
                        }
                    }
                    else
                    {
                        if (use_storage)
                        {
                            glTexSubImage3D(target, static_cast<GLint>(level),
                                        0, 0, 0, tex_level_extent.x, tex_level_extent.y, tex_level_extent.z,
                                        format.External, format.Type,
                                        data);
                        }
                        else
                        {
                            glTexImage3D(target, static_cast<GLint>(level),
                                        format.Internal, tex_level_extent.x, tex_level_extent.y, tex_level_extent.z,
                                        0, format.External, format.Type,
                                        data);
                        }
                    }
                    break;
                }

                default:
                    NODEFAULT;
                    break;
                }
                const GLenum uploadError = glGetError();
                if (uploadError == GL_OUT_OF_MEMORY)
                    return textureOutOfMemory("texture upload", static_cast<int>(face), static_cast<int>(level));
                if (uploadError != GL_NO_ERROR)
                {
                    Msg("! OpenGL: 0x%x during texture upload for '%s' (face=%zu, mip=%zu)",
                        uploadError, fn, face, level);
                    if (collectTextureErrors("texture upload"))
                        return textureOutOfMemory("texture upload", static_cast<int>(face), static_cast<int>(level));
                    GLTextureBindings::DeleteTextures(1, &pTexture);
                    return rejected;
                }
            }
        }
    }
    loadTrace.finish();

    // The whole mip chain is uploaded. Report its logical payload, excluding
    // driver-specific allocation overhead and the temporary CPU decode buffer.
    u64 textureBytes = texture.size();
    if (streaming)
    {
        textureBytes = 0;
        for (size_t level = 0; level < texture.levels(); ++level)
        {
            const auto extent = texture.extent(level);
            textureBytes += u64(extent.x) * extent.y * 4;
        }
        textureBytes *= texture.faces();
    }
    if (audit)
    {
        struct TextureTotals
        {
            u32 count = 0, decoded = 0, streamed = 0, errors = 0;
            size_t maxClientBytes = 0;
            u64 cumulativeTextureBytes = 0, bandUploadCalls = 0;
            double readMs = 0, decodeMs = 0, uploadMs = 0;
        };
        static thread_local TextureTotals total;
        const auto ms = [](auto begin, auto end) {
            return std::chrono::duration<double, std::milli>(end - begin).count();
        };
        const double readMs = ms(readBegin, readEnd);
        const double decodeMs = streaming ? streamedDecodeMs : cpuDecoded ? ms(readEnd, uploadBegin) : 0;
        const double uploadMs = ms(uploadBegin, LoadClock::now()) - streamedDecodeMs;
        ++total.count;
        total.decoded += cpuDecoded;
        total.streamed += streaming;
        total.bandUploadCalls += bandUploadCalls;
        total.errors += errors;
        total.cumulativeTextureBytes += textureBytes;
        total.readMs += readMs;
        total.decodeMs += decodeMs;
        total.uploadMs += uploadMs;
        // Client-side reader/GLI payloads only; excludes driver and allocator overhead.
        const size_t decodedBytes = streaming ? decodedImageBytes : cpuDecoded ? texture.size() : 0;
        const size_t peakBytes = encodedBytes + std::max(imgSize, decodedBytes);
        total.maxClientBytes = std::max(total.maxClientBytes, peakBytes);
        if (readMs + decodeMs + uploadMs >= 50 || errors)
            Msg("* [gles_texture_audit] slow/error %s read=%.1f decode=%.1f upload=%.1f bytes=%zu errors=%u",
                fn, readMs, decodeMs, uploadMs, peakBytes, errors);
        if (bandUploadCalls)
            Msg("* [gles_texture_audit] band upload %s calls=%u limit_bytes=%zu scratch_bytes=%zu",
                fn, bandUploadCalls, bandBufferLimit, decodedImageBytes);
        if (total.count == 1 || total.count % 128 == 0)
            Msg("* [gles_texture_audit] textures=%u cpu_decoded=%u streamed=%u read_ms=%.1f decode_ms=%.1f upload_ms=%.1f "
                "peak_client_bytes=%zu cumulative_texture_payload_bytes=%llu gl_errors=%u band_upload_calls=%llu",
                total.count, total.decoded, total.streamed, total.readMs, total.decodeMs, total.uploadMs,
                total.maxClientBytes, static_cast<unsigned long long>(total.cumulativeTextureBytes), total.errors,
                static_cast<unsigned long long>(total.bandUploadCalls));
    }
    return {pTexture, target, tex_extent.x, tex_extent.y, textureBytes, false};
}
} // namespace
} // namespace xray::render::RENDER_NAMESPACE
