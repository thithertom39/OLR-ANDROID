#include "stdafx.h"
#include "lzo_compressor.h"
#include "lzo/lzo1x.h"
#include <memory>
#include <new>

int lzo_compress_dict(
    const void* input, u32 inputSize, void* output, u32& outputSize, void* workMem, const void* dict, u32 dictSize)
{
    // lzo_uint is 64 bits on Android arm64. Never alias a u32 or its neighbour.
    const size_t capacity = outputSize;
    outputSize = 0;
    const u64 bound = u64(inputSize) + inputSize / 16 + 67;
    if (!capacity || bound > u32(-1))
        return LZO_E_OUTPUT_OVERRUN;
    // LZO1X compression has no destination limit. A nearly full packet can
    // still fit after compression, so stage it if the worst case cannot fit.
    std::unique_ptr<u8[]> scratch;
    if (capacity < bound)
    {
        scratch.reset(new (std::nothrow) u8[size_t(bound)]);
        if (!scratch)
            return LZO_E_OUT_OF_MEMORY;
    }
    lzo_uint written = lzo_uint(bound);
    const int result = lzo1x_999_compress_dict((lzo_bytep)input, inputSize,
        scratch ? scratch.get() : (lzo_bytep)output, &written, workMem, (lzo_bytep)dict, dictSize);
    if (result != LZO_E_OK)
        return result;
    if (written > capacity)
        return LZO_E_OUTPUT_OVERRUN;
    if (scratch)
        CopyMemory(output, scratch.get(), written);
    outputSize = u32(written);
    return LZO_E_OK;
}

int lzo_decompress_dict(
    const void* input, u32 inputSize, void* output, u32& outputSize, void* workMem, const void* dict, u32 dictSize)
{
    lzo_uint written = outputSize;
    const int result = lzo1x_decompress_dict_safe(
        (lzo_bytep)input, inputSize, (lzo_bytep)output, &written, workMem, (lzo_bytep)dict, dictSize);
    outputSize = result == LZO_E_OK ? u32(written) : 0;
    return result;
}

int lzo_initialize() { return lzo_init(); }
u32 lzo_get_workmem_size() { return LZO1X_999_MEM_COMPRESS; }
