// Android arm64. Run in a scratch directory with libxrCore, SDL2 and libc++_shared.
// Only the negative control uses fork. No signal handler is installed.
#include "Common/Common.hpp"
#include "xrCore/xrCore.h"
#include "xrCore/FS_internal.h"
#include "xrCore/Compression/rt_compressor.h"
#include <sys/mman.h>
#include <sys/stat.h>
#include <cstring>
#include <sys/wait.h>
#include <unistd.h>
#include <cstdio>
#include <cstdlib>

#define REQUIRE(x) do { if (!(x)) { fprintf(stderr, "%d: %s (errno %d)\n", __LINE__, #x, errno); exit(1); } } while (0)

static void expect_overread(const IReader& reader)
{
    fflush(nullptr);
    pid_t child = fork();
    REQUIRE(child >= 0);
    if (child == 0)
    {
        volatile u32 old = crc32(reader.pointer(), static_cast<u32>(reader.length()));
        (void)old;
        _exit(0);
    }
    int status;
    REQUIRE(waitpid(child, &status, 0) == child && WIFSIGNALED(status) && WTERMSIG(status) == SIGSEGV);
}

static void check(size_t alignment, size_t length, size_t slack, bool negative)
{
    const size_t page = sysconf(_SC_PAGESIZE);
    REQUIRE(alignment % page == 0);
    const size_t span = ((length + slack + alignment - 1) / alignment) * alignment;
    const size_t prefix = span - length - slack;
    const size_t offset = alignment + prefix;
    const size_t start = offset - offset % alignment;
    REQUIRE(prefix < alignment && start == alignment);
    char path[] = "mtl-XXXXXX";
    int fd = mkstemp(path);
    REQUIRE(fd >= 0 && unlink(path) == 0);
    REQUIRE(ftruncate(fd, start + span) == 0);
    const unsigned char header[] = { 0, 16, 0, 0, 2, 0, 0, 0, 1, 0 };
    REQUIRE(pwrite(fd, header, sizeof(header), offset) == sizeof(header));
    // Reserve the entire range before replacing just the file view.
    const size_t reserve = span + 2 * alignment;
    auto* region = static_cast<unsigned char*>(mmap(nullptr, reserve, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    REQUIRE(region != MAP_FAILED);
    auto* base = region + (alignment - uintptr_t(region) % alignment) % alignment;
    REQUIRE(mmap(base, span, PROT_READ, MAP_FIXED | MAP_SHARED, fd, start) == base);
    REQUIRE(close(fd) == 0);
    {
        CPackReader reader(base, base + prefix, length, span);
        REQUIRE(reader.find_chunk(0x1000) == 2 && reader.r_u16() == 1);
        REQUIRE(reader.tell() == 10 && reader.begin() == base + prefix);
        REQUIRE(reader.end() == base + span - slack);
        const auto crc = crc32(reader.begin(), static_cast<u32>(reader.length()));
        REQUIRE(reader.tell() == 10);
        // Reference independent of xrCore's lookup table.
        u32 ref = ~0u;
        for (size_t i = 0; i < length; ++i)
        {
            ref ^= i < sizeof(header) ? header[i] : 0;
            for (int bit = 0; bit < 8; ++bit)
                ref = (ref >> 1) ^ ((ref & 1) ? 0xedb88320u : 0);
        }
        REQUIRE(crc == ~ref);
        if (negative)
            expect_overread(reader);
        printf("page=%zu alignment=%zu offset=%zu span=%zu length=%zu slack=%zu crc=%08x old=%s\n",
            page, alignment, offset, span, length, slack, crc, negative ? "SIGSEGV" : "skipped");
    }
    unsigned char resident;
    REQUIRE(mincore(base, page, &resident) == -1 && errno == ENOMEM);
    REQUIRE(mincore(base + span - page, page, &resident) == -1 && errno == ENOMEM);
    REQUIRE(mincore(base + span, page, &resident) == 0);
    REQUIRE(munmap(region, reserve) == 0);
}

// Optional OLR 2.5 FIXX 59 fixture. Only the archive input is mapped from disk.
// The decoded bytes are placed nine bytes before a guard to expose byte ten.
static void check_archive(const char* path, size_t alignment, bool negative)
{
    constexpr size_t offset = 8, packed = 25993, length = 333879, padding = 9;
    int fd = open(path, O_RDONLY);
    struct stat st{};
    REQUIRE(fd >= 0 && fstat(fd, &st) == 0 && st.st_size == 401811763);
    const auto bytes = static_cast<size_t>(st.st_size);
    REQUIRE(offset <= bytes && packed <= bytes - offset);
    const size_t mapSize = ((offset + packed + alignment - 1) / alignment) * alignment;
    const size_t span = ((length + padding + alignment - 1) / alignment) * alignment;
    auto* input = static_cast<unsigned char*>(mmap(nullptr, mapSize, PROT_READ, MAP_SHARED, fd, 0));
    REQUIRE(input != MAP_FAILED && close(fd) == 0);
    auto* memory = static_cast<unsigned char*>(mmap(nullptr, span + alignment, PROT_NONE,
        MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    REQUIRE(memory != MAP_FAILED && mprotect(memory, span, PROT_READ | PROT_WRITE) == 0);
    auto* decoded = memory + span - length - padding;
    REQUIRE(rtc_decompress_checked(decoded, length, input + offset, packed));
    REQUIRE(munmap(input, mapSize) == 0);
    {
        IReader reader(decoded, length);
        REQUIRE(reader.find_chunk(0x1000) == 2 && reader.r_u16() == 1 && reader.tell() == 10);
        const auto crc = crc32(reader.begin(), static_cast<u32>(reader.length()));
        REQUIRE(crc == 0x69b1ebd2 && reader.tell() == 10);
        if (negative)
            expect_overread(reader);
        printf("dbd96 alignment=%zu map=%zu decoded=%zu guard=%p crc=%08x old=%s\n",
            alignment, mapSize, length, static_cast<void*>(memory + span), crc, negative ? "SIGSEGV" : "skipped");
    }
    REQUIRE(munmap(memory, span + alignment) == 0);
}

int main(int argc, char** argv)
{
    const bool negative = argc > 1 && strcmp(argv[1], "--negative") == 0;
    const int archiveArg = negative ? 2 : 1;
    for (size_t a : {4096u, 16384u})
    {
        if (a % sysconf(_SC_PAGESIZE)) continue;
        check(a, 2 * a + 37, 0, negative);
        check(a, 333879, 9, negative);
        check(a, 3 * a, 0, false);
        check(a, a + 1, 10, false);
        if (argc > archiveArg) check_archive(argv[archiveArg], a, negative);
    }
    puts("PASS: IReader, CRC, guard, CPackReader unmap");
}
