// Run against the Release xrCore, from a disposable Android test directory.
#include "Common/Common.hpp"
#include "xrCore/xrCore.h"
#include "xrCore/Compression/lzo_compressor.h"
#include <sys/wait.h>
#include <unistd.h>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <vector>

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

static void dictionary(bool baseline)
{
    struct Size { u32 value; u32 canary; };
    Size size{1024, 0xaabbccdd};
    u8 input[128] = {}, compressed[1024] = {}, output[128] = {}, dict[64] = {};
    std::vector<u8> work(lzo_get_workmem_size());
    REQUIRE(lzo_initialize() == 0);
    REQUIRE(lzo_compress_dict(input, sizeof input, compressed, size.value, work.data(), dict, sizeof dict) == 0);
    printf("compress bytes=%u adjacent=%08x\n", size.value, size.canary);
    REQUIRE(size.canary == (baseline ? 0u : 0xaabbccddu));
    Size result{128, 0xaabbccdd};
    REQUIRE(lzo_decompress_dict(compressed, size.value, output, result.value, work.data(), dict, sizeof dict) == 0);
    printf("decode bytes=%u adjacent=%08x\n", result.value, result.canary);
    REQUIRE(result.canary == (baseline ? 0u : 0xaabbccddu));
    REQUIRE(result.value == sizeof input && !memcmp(input, output, sizeof input));
    if (!baseline)
    {
        Size tiny{1, 0xaabbccdd};
        u8 sentinel[2] = { 42, 17 };
        REQUIRE(lzo_compress_dict(input, sizeof input, sentinel, tiny.value, work.data(), dict, sizeof dict) != 0);
        REQUIRE(!tiny.value && tiny.canary == 0xaabbccddu && sentinel[0] == 42 && sentinel[1] == 17);
        result.value = 4;
        REQUIRE(lzo_decompress_dict(compressed, size.value, output, result.value, work.data(), dict, sizeof dict) != 0);
        REQUIRE(result.canary == 0xaabbccddu && result.value == 0);
    }
}

int main(int argc, char** argv)
{
    const bool baseline = argc > 1 && !strcmp(argv[1], "--baseline");
    if (argc > 1 && !strcmp(argv[1], "--dictionary"))
    {
        dictionary(false);
        return 0;
    }
    NET_Packet p;
    p.construct("ab", 2);
    memcpy(p.B.data + 2, "XYZ", 4); // deliberately outside logical data, within B.data
    if (baseline)
    {
        char name[10] = {};
        p.r_stringZ(name);
        printf("logical=2 consumed=%u name=%s\n", p.r_tell(), name);
        REQUIRE(!strcmp(name, "abXYZ"));
        dictionary(true);
        return 0;
    }
    rejected("unterminated", [&]{ char name[10]; p.r_stringZ(name); });
    rejected("unterminated shared", [&]{ shared_str s; p.r_stringZ(s); });
    rejected("unterminated dynamic", [&]{ xr_string s; p.r_stringZ(s); });
    rejected("unterminated skip", [&]{ p.skip_stringZ(); });
    rejected("read past count", [&]{ p.r_u32(); });
    rejected("oversize seek", [&]{ p.r_seek(3); });
    rejected("oversize advance", [&]{ p.r_seek(1); p.r_advance(0xffffffff); });
    rejected("oversize patch", [&]{ p.w_seek(0xffffffff, "x", 2); });
    rejected("invalid write cursor", [&]{ p.B.count = 0xffffffff; p.w_u8(1); });
    rejected("oversize construct", [&]{ p.construct("x", NET_PacketSizeLimit+1); });
    rejected("undersize destination", [&]{ char name[2]; p.construct("ab", 3); p.r_stringZ_s(name); });
    rejected("invalid count", [&]{ p.B.count = 0xffffffff; p.r_elapsed(); });
    p.w_begin(17);
    p.w_stringZ("az");
    p.w_stringZ("");
    u16 type;
    p.r_begin(type);
    REQUIRE(type == 17);
    char name[3];
    p.r_stringZ_s(name);
    REQUIRE(!strcmp(name, "az") && p.r_elapsed() == 1);
    p.skip_stringZ();
    REQUIRE(p.r_eof());
    p.write_start();
    std::vector<u8> bytes(NET_PacketSizeLimit, 7);
    p.w(bytes.data(), NET_PacketSizeLimit);
    p.r_seek(NET_PacketSizeLimit-1);
    REQUIRE(p.r_u8() == 7 && p.r_eof());
    rejected("write past capacity", [&]{ p.w_u8(1); });
    puts("PASS packet boundaries");
}
