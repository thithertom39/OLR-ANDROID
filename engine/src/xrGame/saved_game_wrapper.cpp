////////////////////////////////////////////////////////////////////////////
//	Module 		: saved_game_wrapper.cpp
//	Created 	: 21.02.2006
//  Modified 	: 21.02.2006
//	Author		: Dmitriy Iassenev
//	Description : saved game wrapper class
////////////////////////////////////////////////////////////////////////////

#include "StdAfx.h"
#include "saved_game_wrapper.h"
#include "saved_spawn_packet.h"
#include "Common/LevelStructure.hpp"
#include "alife_time_manager.h"
#include "alife_object_registry.h"
#include "xrServer_Objects_ALife_Monsters.h"
#include "ai_space.h"
#include "xrAICore/Navigation/game_graph.h"
#include "alife_simulator_header.h"
#include "alife_simulator.h"
#include "alife_spawn_registry.h"

#include <memory>
#include <new>
#include <cstring>
#include "xrCore/Compression/rt_compressor.h"
#include "xrServerEntities/xrMessages.h"

extern LPCSTR alife_section;

pcstr CSavedGameWrapper::saved_game_full_name(pcstr saved_game_name, string_path& result, pcstr extension)
{
    string_path temp;
    strconcat(sizeof(temp), temp, saved_game_name, extension);
    FS.update_path(result, "$game_saves$", temp);
    return (result);
}

bool CSavedGameWrapper::saved_game_exist(LPCSTR saved_game_name)
{
    string_path file_name;
    if (FS.exist(saved_game_full_name(saved_game_name, file_name, SAVE_EXTENSION)))
        return true;
    return FS.exist(saved_game_full_name(saved_game_name, file_name, SAVE_EXTENSION_LEGACY));
}

namespace
{
struct SaveChunk
{
    const u8* data = nullptr;
    size_t size = 0;
};

template <class T>
bool take_value(const u8*& p, size_t& left, T& value)
{
    if (left < sizeof(T))
        return false;
    std::memcpy(&value, p, sizeof(T));
    p += sizeof(T);
    left -= sizeof(T);
    return true;
}

// The ALife writer emits ordinary chunks inside the LZO envelope.
// Validate their lengths before invoking assertion-based engine readers.
bool find_save_chunk(const u8* p, size_t left, u32 wanted, SaveChunk& result)
{
    result = {};
    while (left)
    {
        u32 id = 0, size = 0;
        if (!take_value(p, left, id) || !take_value(p, left, size) || size > left)
            return false;
        if ((id & ~u32(CFS_CompressMark)) == wanted)
        {
            if (result.data || (id & CFS_CompressMark))
                return false;
            result = {p, size};
        }
        p += size;
        left -= size;
    }
    return result.data != nullptr;
}

bool valid_object_packets(SaveChunk chunk)
{
    const u8* p = chunk.data;
    size_t left = chunk.size;
    u32 count = 0;
    if (!take_value(p, left, count) || !count || count > 0xffffu ||
        count > left / (4 * sizeof(u16) + 2))
        return false;

    for (u32 i = 0; i < count; ++i)
    {
        for (unsigned kind = 0; kind < 2; ++kind)
        {
            u16 packet_size = 0, message = 0;
            if (!take_value(p, left, packet_size) || packet_size < sizeof(u16) ||
                packet_size > left || packet_size > sizeof(((NET_Packet*)nullptr)->B.data))
                return false;
            std::memcpy(&message, p, sizeof(message));
            if (message != (kind == 0 ? M_SPAWN : M_UPDATE))
                return false;
            if (kind == 0 && !olr_save::valid_spawn_packet(p + sizeof(message), packet_size - sizeof(message)))
                return false;
            p += packet_size;
            left -= packet_size;
        }
    }
    return left == 0;
}

#ifdef XR_PLATFORM_ANDROID
// Check the same dependency as CALifeSpawnRegistry::load before the current
// simulator is torn down. The save payload alone cannot establish compatibility.
bool compatible_saved_spawn(const u8* data, size_t size)
{
    SaveChunk spawn, header;
    if (!find_save_chunk(data, size, SPAWN_CHUNK_DATA, spawn) ||
        !find_save_chunk(spawn.data, spawn.size, 0, header) || header.size <= sizeof(xrGUID))
        return false;

    // valid_save_payload has already checked the terminating NUL and GUID layout.
    const pcstr name = reinterpret_cast<pcstr>(header.data);
    const size_t bytes = header.size - sizeof(xrGUID);
    string_path path;
    if (bytes + xr_strlen(FS.get_path("$game_spawn$")->m_Path) + sizeof(".spawn") > sizeof(path) ||
        !FS.exist(path, "$game_spawn$", name, ".spawn"))
    {
        Msg("! [olr-save] Missing spawn for saved game: %s", name);
        return false;
    }

    IReader* file = FS.r_open(path);
    if (!file)
        return false;
    IReader* chunk = file->open_chunk(0);
    bool compatible = false;
    // CALifeSpawnHeader reads version, two GUIDs and two counts.
    if (chunk && chunk->length() >= 3 * sizeof(u32) + 2 * sizeof(xrGUID))
    {
        const u32 version = chunk->r_u32();
        xrGUID installed, saved;
        chunk->r(&installed, sizeof(installed));
        std::memcpy(&saved, header.data + bytes, sizeof(saved));
        compatible = version >= XRAI_VERSION_ALLOWED && version <= XRAI_CURRENT_VERSION &&
            (installed == saved || strstr(Core.Params, "-ignore_save_incompatibility"));
    }
    if (chunk)
        chunk->close();
    FS.r_close(file);
    if (!compatible)
        Msg("! [olr-save] Incompatible spawn header for saved game: %s", name);
    return compatible;
}
#endif
} // namespace

bool CSavedGameWrapper::valid_save_payload(const u8* data, size_t size)
{
    if (!data || !size || size > max_saved_game_size)
        return false;
    SaveChunk header, time, spawn, objects, registry, spawn_header, spawn_updates;
    if (!find_save_chunk(data, size, ALIFE_CHUNK_DATA, header) ||
        !find_save_chunk(data, size, GAME_TIME_CHUNK_DATA, time) ||
        !find_save_chunk(data, size, SPAWN_CHUNK_DATA, spawn) ||
        !find_save_chunk(data, size, OBJECT_CHUNK_DATA, objects) ||
        !find_save_chunk(data, size, REGISTRY_CHUNK_DATA, registry) ||
        header.size != sizeof(u32) ||
        time.size != sizeof(ALife::_TIME_ID) + 2 * sizeof(float) || !registry.size)
        return false;

    u32 version = 0;
    std::memcpy(&version, header.data, sizeof(version));
    if (version != ALIFE_VERSION ||
        !find_save_chunk(spawn.data, spawn.size, 0, spawn_header) ||
        !find_save_chunk(spawn.data, spawn.size, 1, spawn_updates) ||
        spawn_header.size <= sizeof(xrGUID))
        return false;
    const size_t name_bytes = spawn_header.size - sizeof(xrGUID);
    if (name_bytes > sizeof(string_path) || name_bytes < 2 ||
        spawn_header.data[name_bytes - 1] != 0 ||
        std::memchr(spawn_header.data, 0, name_bytes - 1))
        return false;

    return valid_object_packets(objects);
}

bool CSavedGameWrapper::decode_saved_game(IReader& stream, std::unique_ptr<u8[]>& data, u32& size)
{
    data.reset();
    size = 0;
    constexpr size_t header_bytes = 3 * sizeof(u32);
    constexpr size_t max_compressed = max_saved_game_size + max_saved_game_size / 16u + 67u;
    if (stream.length() <= header_bytes || stream.length() - header_bytes > max_compressed)
        return false;

    const auto* p = static_cast<const u8*>(stream.begin());
    size_t left = stream.length();
    u32 magic = 0, version = 0, decoded_size = 0;
    if (!take_value(p, left, magic) || !take_value(p, left, version) ||
        !take_value(p, left, decoded_size) || magic != u32(-1) ||
        version != ALIFE_VERSION || !decoded_size || decoded_size > max_saved_game_size)
        return false;

    std::unique_ptr<u8[]> decoded(new (std::nothrow) u8[decoded_size]);
    if (!decoded || !rtc_decompress_checked(decoded.get(), decoded_size, p, left) ||
        !valid_save_payload(decoded.get(), decoded_size))
        return false;

#ifdef XR_PLATFORM_ANDROID
    if (!compatible_saved_spawn(decoded.get(), decoded_size))
        return false;
#endif
    size = decoded_size;
    data = std::move(decoded);
    return true;
}

bool CSavedGameWrapper::valid_saved_game(IReader& stream)
{
    std::unique_ptr<u8[]> decoded;
    u32 size = 0;
    const bool valid = decode_saved_game(stream, decoded, size);
    // Preserve the historical successful cursor position for other callers.
    stream.seek(valid ? 2 * sizeof(u32) : 0);
    return valid;
}

bool CSavedGameWrapper::valid_saved_game(LPCSTR saved_game_name)
{
    string_path file_name;
    if (!saved_game_name || !*saved_game_name)
        return false;
    const pcstr extension = (ShadowOfChernobylMode || ClearSkyMode) ? SAVE_EXTENSION_LEGACY : SAVE_EXTENSION;
    if (!FS.exist(saved_game_full_name(saved_game_name, file_name, extension)))
        return false;

    IReader* stream = FS.r_open(file_name);
    bool result = stream && valid_saved_game(*stream);
    if (stream)
        FS.r_close(stream);
    Msg(">>> [CSavedGameWrapper] valid_saved_game('%s'): stream valid=%d (file: %s)", saved_game_name, (int)result, file_name);
    return (result);
}

CSavedGameWrapper::CSavedGameWrapper(LPCSTR saved_game_name)
{
    // Invalid/missing files must produce an invalid preview, not an assertion.
    m_game_time = 0;
    m_actor_health = 0.f;
    m_level_id = _LEVEL_ID(-1);
    m_level_name = "";
    if (!saved_game_name || !*saved_game_name)
        return;
    string_path file_name;
    const pcstr extension = (ShadowOfChernobylMode || ClearSkyMode) ? SAVE_EXTENSION_LEGACY : SAVE_EXTENSION;
    saved_game_full_name(saved_game_name, file_name, extension);
    if (!FS.exist(file_name))
        return;

    IReader* stream = FS.r_open(file_name);
    std::unique_ptr<u8[]> source_data;
    u32 source_count = 0;
    const bool valid = stream && decode_saved_game(*stream, source_data, source_count);
    if (stream)
        FS.r_close(stream);
    if (!valid)
    {
        Msg("! Invalid or incomplete save preview: '%s'", file_name);
        return;
    }

    IReader reader(source_data.get(), source_count);

    {
        CALifeTimeManager time_manager(alife_section);
        time_manager.load(reader);
        m_game_time = time_manager.game_time();
    }

    {
        R_ASSERT2(reader.find_chunk(OBJECT_CHUNK_DATA), "Can't find chunk OBJECT_CHUNK_DATA!");
        [[maybe_unused]] u32 count = reader.r_u32();
        VERIFY(count > 0);
        CSE_ALifeDynamicObject* object = CALifeObjectRegistry::get_object(reader);
        CSE_ALifeCreatureActor* actor = smart_cast<CSE_ALifeCreatureActor*>(object);
        if (!actor || object->ID != 0)
        {
            F_entity_Destroy(object);
            return;
        }

        m_actor_health = actor->get_health();

        IReader* chunk = reader.open_chunk(SPAWN_CHUNK_DATA);
        R_ASSERT2(chunk, "Spawn version mismatch - REBUILD SPAWN!");

        string_path spawn_file_name;
        {
            IReader* sub_chunk = chunk->open_chunk(0);
            if (!sub_chunk)
            {
                chunk->close();
                F_entity_Destroy(object);
                m_level_id = _LEVEL_ID(-1);
                m_level_name = "";
                return;
            }
            sub_chunk->r_stringZ(spawn_file_name, sizeof(spawn_file_name));
            sub_chunk->close();
        }

        chunk->close();

        if (!FS.exist(file_name, "$game_spawn$", spawn_file_name, ".spawn"))
        {
            F_entity_Destroy(object);
            m_level_id = _LEVEL_ID(-1);
            m_level_name = "";
            return;
        }

        IReader* spawn = NULL;
        bool b_destroy_spawn = true;
        if (ai().get_alife() && ai().alife().spawns().get_spawn_name() == spawn_file_name)
        {
            spawn = ai().alife().spawns().get_spawn_file();
            b_destroy_spawn = false;
        }
        else
            spawn = FS.r_open(file_name);

        if (!spawn)
        {
            F_entity_Destroy(object);
            m_level_id = _LEVEL_ID(-1);
            m_level_name = "";
            return;
        }

        chunk = spawn->open_chunk(4);
        if (!chunk) // Shadow of Chernobyl
        {
            string_path graph_path;
            FS.update_path(graph_path, "$game_data$", GRAPH_NAME);
            chunk = FS.r_open(graph_path);
        }

        if (!chunk)
        {
            F_entity_Destroy(object);
            if (b_destroy_spawn)
                FS.r_close(spawn);
            m_level_id = _LEVEL_ID(-1);
            m_level_name = "";
            return;
        }

        {
            CGameGraph graph(*chunk);
            if (!graph.valid_vertex_id(object->m_tGraphID))
            {
                chunk->close();
                if (b_destroy_spawn)
                    FS.r_close(spawn);
                F_entity_Destroy(object);
                return;
            }
            m_level_id = graph.vertex(object->m_tGraphID)->level_id();
            if (graph.header().level_exist(m_level_id))
                m_level_name = graph.header().level(m_level_id).name();
            else
                m_level_name = StringTable().translate("ui_st_error");
            Msg(">>> [CSavedGameWrapper] Parsed successfully: m_level_id=%u, m_level_name='%s', actor_health=%.2f",
                (u32)m_level_id, m_level_name.c_str(), m_actor_health);
        }

        chunk->close();
        if (b_destroy_spawn)
            FS.r_close(spawn);
        F_entity_Destroy(object);
    }

}
