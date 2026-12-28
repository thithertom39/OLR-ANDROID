#pragma once

#include <cstdio>
#include <cstdint>

class NET_Packet;

namespace PacketTrace
{
// Operation must be a literal. Object strings are copied immediately.
#ifdef XR_PLATFORM_ANDROID
XRCORE_API void mark(const NET_Packet& packet, const char* operation, int message = -1, int event = -1,
    int id = -1, uint64_t cls = 0, const char* section = nullptr, const char* visual = nullptr, int size = -1);
XRCORE_API void frame(unsigned number);
using LuaDump = void (*)(void*, FILE*);
XRCORE_API void bindLua(void* state, LuaDump dump);
#else
inline void mark(const NET_Packet&, const char*, int = -1, int = -1, int = -1, uint64_t = 0,
    const char* = nullptr, const char* = nullptr, int = -1) {}
inline void frame(unsigned) {}
#endif
}
