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

// Build a structurally damaged test fixture with a valid LZO envelope.
// Never overwrite a file. The caller supplies only a disposable scratch path.
static void save_bad_copy(const char* name, u32 (&header)[3], std::vector<u8>& raw, const u8* actor, size_t size)
{
    const size_t offset = actor - raw.data();
    REQUIRE(offset <= raw.size() && size <= raw.size() - offset);
    const size_t section = strlen(reinterpret_cast<const char*>(actor)) + 1;
    const size_t alias = strlen(reinterpret_cast<const char*>(actor + section)) + 1;
    const size_t client = section + alias + 34 + 2 + 6;
    REQUIRE(client + 2 <= size);
    const u16 bad = 65535;
    memcpy(raw.data() + offset + client, &bad, sizeof bad);
    REQUIRE(!olr_save::valid_spawn_packet(actor, size));
    size_t capacity = raw.size() + raw.size()/16 + 67;
    std::vector<u8> compressed(capacity);
    REQUIRE(rtc_compress_checked(compressed.data(), capacity, raw.data(), raw.size()));
    std::vector<u8> check(raw.size());
    REQUIRE(rtc_decompress_checked(check.data(), check.size(), compressed.data(), capacity));
    REQUIRE(check == raw);
    FILE* f = fopen(name, "wbx");
    REQUIRE(f && fwrite(header, 1, sizeof header, f) == sizeof header);
    REQUIRE(fwrite(compressed.data(), 1, capacity, f) == capacity && !fclose(f));
    printf("PASS corrupt copy: client length=65535 at raw offset %zu, valid LZO round trip\n", offset + client);
}

int main(int argc, char** argv)
{
    REQUIRE(argc > 1);
    const bool fixture = argc == 4 && !strcmp(argv[1], "--bad-copy");
    for (int i = fixture ? 2 : 1; i < argc; ++i)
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
            if (!j && fixture)
            {
                save_bad_copy(argv[3], header, raw, data, spawn-2);
                objects->close();
                return 0;
            }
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
