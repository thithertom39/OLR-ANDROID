#pragma once

#include "xrCore/xr_types.h"
#include "xrServerEntities/xrMessages.h"
#include <cstring>

namespace olr_save
{
// Input starts immediately after M_SPAWN. Mirror CSE_Abstract::Spawn_Read,
// including the pre-112 branches, without constructing objects or running Lua.
inline bool valid_spawn_packet(const u8* p, size_t left)
{
    auto skip = [&](size_t bytes) {
        if (bytes > left)
            return false;
        p += bytes;
        left -= bytes;
        return true;
    };
    auto word = [&](u16& result) {
        if (left < sizeof(result))
            return false;
        std::memcpy(&result, p, sizeof(result));
        return skip(sizeof(result));
    };
    auto text = [&](size_t capacity) {
        const auto* end = static_cast<const u8*>(std::memchr(p, 0, left < capacity ? left : capacity));
        return end && skip(size_t(end - p) + 1);
    };

    if (!p || !left || !*p || !text(sizeof(string64)) || !text(sizeof(string256)))
        return false;

    // game type, respawn point, position, angles, respawn time and three IDs
    if (!skip(2 + 6 * sizeof(float) + 4 * sizeof(u16)))
        return false;
    u16 flags, version;
    if (!word(flags) || !(flags & M_SPAWN_VERSION) || !word(version) || !version)
        return false;
    if (version > 120 && !skip(sizeof(u16)))
        return false;
    if (version > 69 && !skip(sizeof(u16)))
        return false;
    if (version > 70)
    {
        u16 bytes;
        if (version > 93)
        {
            if (!word(bytes))
                return false;
        }
        else
        {
            if (!left)
                return false;
            bytes = *p++;
            --left;
        }
        if (!skip(bytes))
            return false;
    }
    if (version > 79 && !skip(sizeof(u16)))
        return false;
    if (version < 112)
    {
        if (version > 82 && !skip(sizeof(float)))
            return false;
        if (version > 83 && (!skip(sizeof(u32)) || !text(left) || !skip(2 * sizeof(u32) + sizeof(u64))))
            return false;
        if (version > 84 && !skip(2 * sizeof(u64)))
            return false;
    }

    // Spawn_Write includes the size word itself in the STATE_Write length.
    u16 state;
    return word(state) && left && state == left + sizeof(state);
}
} // namespace olr_save
