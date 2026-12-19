// Android release probe. Negative checks expect a controlled engine error in a
// child, never a signal. Run from a writable scratch directory with libxrCore.
#include "Common/Common.hpp"
#include "xrCore/xrCore.h"
#include "xrCore/stream_reader.h"
#include "xrCore/FileCRC32.h"
#include "xrCore/lzhuf.h"
#include "xrCore/FS_internal.h"
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>
#include <cstdio>
#include <cstring>
#include <cstdlib>

#define REQUIRE(x) do { if (!(x)) { fprintf(stderr, "line %d: %s\n", __LINE__, #x); exit(2); } } while (0)

template <class Fn>
static void rejected(const char* name, Fn fn)
{
    fflush(nullptr);
    const pid_t pid = fork();
    REQUIRE(pid >= 0);
    if (!pid)
    {
        fn();
        _exit(0);
    }
    int status = 0;
    REQUIRE(waitpid(pid, &status, 0) == pid);
    printf("%s status=%d\n", name, status);
    REQUIRE(WIFEXITED(status) && WEXITSTATUS(status) == 1);
}

static void chunks()
{
    u32 blob[] = {1, 4, 9, 2, 0xffffffffu};
    IReader r(blob, sizeof(blob));
    REQUIRE(r.find_chunk(1) == 4 && r.r_u32() == 9);
    REQUIRE(!r.find_chunk(2)); // cached header
    REQUIRE(!r.open_chunk(2)); // linear search
    REQUIRE(!r.find_chunk(3)); // skip invalid chunk
    for (size_t tail = 1; tail < 8; ++tail)
    {
        IReader shortTail(blob, 12 + tail);
        REQUIRE(shortTail.find_chunk(1) == 4);
        REQUIRE(!shortTail.find_chunk(2));
    }
    rejected("oversized iterator entry", [&] {
        u32 id;
        auto* first = r.open_chunk_iterator(id);
        r.open_chunk_iterator(id, first);
    });
    u32 bad[] = {CFS_CompressMark | 1, 4, 0};
    IReader compressed(bad, sizeof bad);
    rejected("compressed chunk without payload", [&] { compressed.open_chunk(1); });
}

static void bounds()
{
    char text[] = "x\0long\0extra";
    IReader r(text, 7);
    char dest[5];
    r.skip_stringZ();
    REQUIRE(r.tell() == 2);
    rejected("destination too small", [&] { r.r_stringZ(dest, 4); });
    r.r_stringZ(dest, sizeof dest);
    REQUIRE(strcmp(dest, "long") == 0 && r.eof());
    r.r(nullptr, 0);
    rejected("seek beyond EOF", [&] { r.seek(8); });
    rejected("advance overflow", [&] { r.advance(SIZE_MAX); });
    rejected("read beyond EOF", [&] { r.r(dest, 1); });
    rejected("read overflow", [&] { r.r(dest, SIZE_MAX); });
    IReader unterminated(text + 2, 4);
    rejected("skip missing NUL", [&] { unterminated.skip_stringZ(); });
    rejected("string missing NUL", [&] { xr_string s; unterminated.r_stringZ(s); });
    rejected("shared string missing NUL", [&] { shared_str s; unterminated.r_stringZ(s); });
    rejected("char buffer missing NUL", [&] { unterminated.r_stringZ(dest, sizeof dest); });
}

static void looseFile()
{
    char path[] = "loose-XXXXXX";
    int fd = mkstemp(path);
    REQUIRE(fd >= 0);
    {
        CFileReader empty(path);
        REQUIRE(empty.length() == 0 && empty.eof());
    }
    REQUIRE(write(fd, "abc", 3) == 3);
    {
        CVirtualFileRW rw(path);
        REQUIRE(rw.length() == 3);
        *static_cast<char*>(rw.begin()) = 'A';
    }
    {
        CFileReader small(path);
        REQUIRE(small.length() == 3 && small.r_u8() == 'A');
    }
    // Sparse file: mapping covers an offset above INT_MAX, only the last byte is read.
    constexpr size_t large = (size_t(1) << 31) + 17;
    REQUIRE(ftruncate(fd, large) == 0 && pwrite(fd, "z", 1, large - 1) == 1);
    REQUIRE(close(fd) == 0);
    {
        CVirtualFileReader mapped(path);
        REQUIRE(!unlink(path));
        REQUIRE(mapped.length() == large);
        mapped.seek(large - 1);
        REQUIRE(mapped.r_u8() == 'z' && mapped.eof());
    }
    printf("loose file length=%zu PASS\n", large);
}

static void lastLine()
{
    const size_t page = sysconf(_SC_PAGESIZE);
    auto* p = static_cast<char*>(mmap(nullptr, 2 * page, PROT_READ | PROT_WRITE,
        MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    REQUIRE(p != MAP_FAILED && !mprotect(p + page, page, PROT_NONE));
    memcpy(p + page - 4, "abcd", 4);
    IReader r(p + page - 4, 4);
    char dest[5];
    r.r_string(dest, sizeof dest);
    REQUIRE(!strcmp(dest, "abcd") && r.eof());
    r.rewind();
    REQUIRE(r.try_r_string(dest, sizeof dest) && !strcmp(dest, "abcd"));
    r.rewind();
    REQUIRE(!r.try_r_string(dest, 4));
    REQUIRE(!munmap(p, 2 * page));
}

static void compression()
{
    unsigned char data[8192];
    for (size_t len : {1u, 32u, 93u, 121u, 512u, 8192u})
    {
        for (size_t i = 0; i < len; ++i)
            data[i] = static_cast<u8>((i / 31 + i % 7) & 255);
        u8* packed = nullptr;
        size_t bytes = 0;
        _compressLZ(&packed, &bytes, data, len);
        u8* decoded = nullptr;
        size_t count = 0;
        REQUIRE(_decompressLZ(&decoded, &count, packed, bytes, len));
        REQUIRE(count == len && !memcmp(decoded, data, count));
        xr_free(decoded);
        REQUIRE(!_decompressLZ(&decoded, &count, packed, bytes - 1, len));
        REQUIRE(!decoded && count == 0);
        REQUIRE(!_decompressLZ(&decoded, &count, packed, bytes, len - 1));
        REQUIRE(!decoded && count == 0);
        xr_free(packed);
    }
}

static void streaming(size_t page)
{
    // A real file straddling a window boundary, with an unaligned entry.
    FS.dwAllocGranularity = static_cast<u32>(page);
    char path[] = "reader-XXXXXX";
    int fd = mkstemp(path);
    REQUIRE(fd >= 0 && !unlink(path) && !ftruncate(fd, 4 * page));
    constexpr char text[] = "abcdef\0rest";
    REQUIRE(pwrite(fd, text, sizeof text, 2 * page - 3) == sizeof text);
    CStreamReader stream;
    stream.construct(fd, 13, 3 * page, 4 * page, page);
    stream.seek(2 * page - 16);
    shared_str value;
    stream.r_stringZ(value);
    REQUIRE(!strcmp(value.c_str(), "abcdef") && stream.tell() == 2 * page - 9);
    stream.r_stringZ(value);
    REQUIRE(!strcmp(value.c_str(), "rest"));
    stream.seek(3 * page);
    REQUIRE(stream.eof());
    stream.destroy();
    CStreamReader partial;
    partial.construct(fd, 2 * page - 3, 6, 4 * page, page);
    rejected("NUL outside logical entry", [&] { partial.r_stringZ(value); });
    partial.destroy();
    REQUIRE(close(fd) == 0);
    printf("stream alignment=%zu PASS\n", page);
}

int main(int argc, char** argv)
{
    // Extra storage keeps the baseline comparison inside an actual allocation.
    char bytes[] = "0123456789abcdef";
    IReader r(bytes, 10);
    r.seek(3);
    u32 actual = 0;
    getFileCrc32(&r, "", actual, false);
    const u32 expected = crc32(bytes, 10);
    printf("whole-file CRC %08x expected %08x pos=%zu\n", actual, expected, r.tell());
    if (argc == 2 && !strcmp(argv[1], "--baseline"))
        return actual == expected ? 2 : 0;
    REQUIRE(actual == expected && r.tell() == 3);
    g_pStringContainer = xr_new<str_container>();
    xr_FS.reset(xr_new<CLocatorAPI>());
    REQUIRE(FS.dwAllocGranularity == sysconf(_SC_PAGESIZE));
    chunks();
    bounds();
    compression();
    lastLine();
    looseFile();
    for (size_t page : {4096u, 16384u})
        if (!(page % sysconf(_SC_PAGESIZE))) streaming(page);
    xr_FS.reset();
    xr_delete(g_pStringContainer);
    puts("PASS bounds, chunks, compression, stream, CRC");
}
