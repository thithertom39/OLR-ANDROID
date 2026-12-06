#include "stdafx.h"
#pragma hdrstop

#include "lzo/lzo1x.h"

#define HEAP_ALLOC(var, size) lzo_align_t __LZO_MMODEL var[((size) + (sizeof(lzo_align_t) - 1)) / sizeof(lzo_align_t)]

thread_local HEAP_ALLOC(rtc_wrkmem, LZO1X_1_MEM_COMPRESS);

void rtc_initialize() { VERIFY(lzo_init() == LZO_E_OK); }
u32 rtc_csize(u32 in)
{
    VERIFY(in);
    return in + in / 64 + 16 + 3;
}

size_t rtc_compress(void* dst, size_t dst_len, const void* src, size_t src_len)
{
    lzo_uint out_size = dst_len;
    [[maybe_unused]] int r = lzo1x_1_compress((const lzo_byte*)src, (lzo_uint)src_len, (lzo_byte*)dst, (lzo_uintp)&out_size, rtc_wrkmem);
    VERIFY(r == LZO_E_OK);
    return out_size;
}
size_t rtc_decompress(void* dst, size_t dst_len, const void* src, size_t src_len)
{
    lzo_uint out_size = dst_len;
    int r = lzo1x_decompress((const lzo_byte*)src, (lzo_uint)src_len, (lzo_byte*)dst, (lzo_uintp)&out_size, rtc_wrkmem);
    if (r != LZO_E_OK)
    {
        Msg("! [rtc_decompress] ERROR: lzo1x_decompress returned %d! (src_len=%zu, dst_len=%zu, out_size=%zu)",
            r, src_len, dst_len, (size_t)out_size);
    }
    VERIFY(r == LZO_E_OK);
    return out_size;
}

bool rtc_compress_checked(void* dst, size_t& dst_len, const void* src, size_t src_len)
{
    // LZO1X_1 does not enforce an output bound; require worst-case capacity.
    if (!dst || !src || !src_len || src_len > size_t(-1) - src_len / 16 - 67 ||
        dst_len < src_len + src_len / 16 + 67 ||
        size_t(lzo_uint(src_len)) != src_len || size_t(lzo_uint(dst_len)) != dst_len)
        return false;
    lzo_uint out_size = lzo_uint(dst_len);
    const int status = lzo1x_1_compress((const lzo_byte*)src, lzo_uint(src_len),
        (lzo_byte*)dst, &out_size, rtc_wrkmem);
    if (status != LZO_E_OK || !out_size || out_size > dst_len)
        return false;
    dst_len = size_t(out_size);
    return true;
}

bool rtc_decompress_checked(void* dst, size_t dst_len, const void* src, size_t src_len)
{
    if (!dst || !src || !dst_len || !src_len ||
        size_t(lzo_uint(src_len)) != src_len || size_t(lzo_uint(dst_len)) != dst_len)
        return false;
    lzo_uint out_size = lzo_uint(dst_len);
    const int status = lzo1x_decompress_safe((const lzo_byte*)src, lzo_uint(src_len),
        (lzo_byte*)dst, &out_size, nullptr);
    return status == LZO_E_OK && size_t(out_size) == dst_len;
}
