#include "Common/Common.hpp"
#include "xrCore/xrCore.h"
#include "xrGame/saved_spawn_packet.h"
#include <cstdio>
#include <vector>
#include <cstdlib>
#include <cstring>

#define REQUIRE(x) do { if (!(x)) { fprintf(stderr, "line %d: %s\n", __LINE__, #x); exit(2); } } while (0)

static void mutate(const u8* data, size_t size)
{
    using olr_save::valid_spawn_packet;
    REQUIRE(valid_spawn_packet(data, size));
    for (size_t n = 0; n < size; ++n)
        REQUIRE(!valid_spawn_packet(data, n));
    std::vector<u8> bytes(data, data + size);
    const size_t section = strlen(reinterpret_cast<const char*>(data)) + 1;
    const size_t alias = strlen(reinterpret_cast<const char*>(data + section)) + 1;
    const size_t flags = section + alias + 34;
    const size_t version = flags + 2;
    u16 v;
    memcpy(&v, data + version, sizeof v);
    REQUIRE(v > 120);
    auto bad = [&](size_t offset, u16 value) {
        REQUIRE(offset + sizeof value <= size);
        memcpy(bytes.data() + offset, &value, sizeof value);
        REQUIRE(!valid_spawn_packet(bytes.data(), size));
        memcpy(bytes.data() + offset, data + offset, sizeof value);
    };
    bad(flags, 0);
    bad(version, 0);
    const size_t client = version + 6;
    bad(client, 65535);
    u16 clientLength;
    memcpy(&clientLength, data + client, sizeof clientLength);
    const size_t state = client + 2 + clientLength + 2;
    bad(state, 2);
    bad(state, 65535);
    bytes.insert(bytes.begin() + section, sizeof(string256), 'X');
    REQUIRE(!valid_spawn_packet(bytes.data(), bytes.size()));
    bytes.assign(data, data + size);
    memset(bytes.data() + section, 'a', size - section);
    REQUIRE(!valid_spawn_packet(bytes.data(), size));
    printf("  rejected %zu truncated prefixes and 7 corrupt variants\n", size);
}

int main(int argc, char** argv)
{
    REQUIRE(argc > 1);
    for (int i = 1; i < argc; ++i)
    {
        FILE* f = fopen(argv[i], "rb");
        REQUIRE(f && !fseek(f, 0, SEEK_END));
        const long length = ftell(f);
        REQUIRE(length > 12 && !fseek(f, 0, SEEK_SET));
        u32 header[3];
        REQUIRE(fread(header, 1, sizeof header, f) == sizeof header);
        REQUIRE(header[0] == u32(-1) && header[1] == 7 && header[2] && header[2] <= 256u*1024*1024);
        std::vector<u8> compressed(length-12), raw(header[2]);
        REQUIRE(fread(compressed.data(), 1, compressed.size(), f) == compressed.size() && !fclose(f));
        REQUIRE(rtc_decompress_checked(raw.data(), raw.size(), compressed.data(), compressed.size()));
        IReader reader(raw.data(), raw.size());
        IReader* objects = reader.open_chunk(2); // OBJECT_CHUNK_DATA
        REQUIRE(objects);
        const auto count = objects->r_u32();
        REQUIRE(count && count <= 65535);
        for (u32 j = 0; j < count; ++j)
        {
            const auto spawn = objects->r_u16();
            REQUIRE(spawn >= 2 && objects->r_u16() == M_SPAWN && spawn-2 <= objects->elapsed());
            const auto* data = static_cast<const u8*>(objects->pointer());
            if (!olr_save::valid_spawn_packet(data, spawn-2))
            {
                fprintf(stderr, "FAIL file %s object=%u size=%u\n", argv[i], j, spawn);
                return 3;
            }
            if (!j)
                mutate(data, spawn-2);
            objects->advance(spawn-2);
            const auto update = objects->r_u16();
            REQUIRE(update >= 2 && objects->r_u16() == M_UPDATE);
            objects->advance(update-2);
        }
        REQUIRE(objects->eof());
        objects->close();
        printf("PASS %s %u objects\n", argv[i], count);
    }
}
