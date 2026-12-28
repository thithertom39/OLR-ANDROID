#include "stdafx.h"
#pragma hdrstop
#include "net_utils.h"
#include <cstring>
#include "xrCommon/math_funcs.h"
#include "xrCore/_compressed_normal.h"

#include "PacketReadScope.h"
#include "PacketTrace.h"
#include "PacketTrace.inl"

// Preserve the original fatal policy. Only the failure path touches disk.
#define PACKET_CHECK(packet, condition, request, reason) \
    do { if (!(condition)) { \
        PacketTrace::fault(packet, __func__, request, reason); \
        CHECK_OR_EXIT(false, reason); \
    } } while (false)

namespace
{
u32 packet_string_bytes(const NET_Packet& packet)
{
    const auto& buffer = packet.B;
    PACKET_CHECK(packet, buffer.count <= sizeof(buffer.data) && packet.r_pos < buffer.count,
        1, "Invalid packet string offset");
    const u8* start = buffer.data + packet.r_pos;
    const auto* end = static_cast<const u8*>(std::memchr(start, 0, buffer.count - packet.r_pos));
    PACKET_CHECK(packet, end,
        1, "Unterminated packet string");
    return static_cast<u32>(end - start) + 1;
}
}

PacketReadScope::PacketReadScope(NET_Packet& parent, u32 size) : packet(parent), outerSize(parent.B.count)
{
    PACKET_CHECK(parent, size <= parent.r_elapsed(), size, "Packet subrecord exceeds written data");
    parent.B.count = parent.r_pos + size;
}

void NET_Packet::construct(const void* data, unsigned size)
{
    PACKET_CHECK(*this, size <= sizeof(B.data) && (!size || data),
        size, "Invalid packet length");
    if (size)
        CopyMemory(B.data, data, size);
    B.count = size;
    r_pos = 0;
    PacketTrace::mark(*this, "construct");
}

// writing

void NET_Packet::w(const void* p, u32 count)
{
    R_ASSERT(inistream == NULL || w_allow);
    PACKET_CHECK(*this, B.count <= sizeof(B.data) && count <= sizeof(B.data) - B.count && (!count || p),
        count, "Packet write exceeds capacity");
    if (count)
        CopyMemory(B.data + B.count, p, count);
    B.count += count;
}

void NET_Packet::w_float_q16(float a, float min, float max)
{
    VERIFY(a >= min && a <= max);
    float q = (a - min) / (max - min);
    w_u16(u16(iFloor(q * 65535.f + 0.5f)));
}

void NET_Packet::w_float_q8(float a, float min, float max)
{
    VERIFY(a >= min && a <= max);
    float q = (a - min) / (max - min);
    w_u8(u8(iFloor(q * 255.f + 0.5f)));
}

void NET_Packet::w_angle16(float a) { w_float_q16(angle_normalize(a), 0, PI_MUL_2); }
void NET_Packet::w_angle8(float a) { w_float_q8(angle_normalize(a), 0, PI_MUL_2); }
void NET_Packet::w_dir(const Fvector& D) { w_u16(pvCompress(D)); }

void NET_Packet::w_sdir(const Fvector& D)
{
    Fvector C;
    float mag = D.magnitude();
    if (mag > EPS_S)
    {
        C.div(D, mag);
    }
    else
    {
        C.set(0, 0, 1);
        mag = 0;
    }
    w_dir(C);
    w_float(mag);
}

void NET_Packet::w_stringZ(const shared_str& p)
{
    W_guard g(&w_allow);
    if (p.c_str())
        w(p.c_str(), p.size() + 1);
    else
    {
        IIniFileStream* tmp = inistream;
        inistream = NULL;
        w_u8(0);
        inistream = tmp; // hack -(
    }

    INI_W(w_stringZ(p.c_str()));
}

void NET_Packet::w_matrix(Fmatrix& M)
{
    w_vec3(M.i);
    w_vec3(M.j);
    w_vec3(M.k);
    w_vec3(M.c);
}

void NET_Packet::w_chunk_open8(u32& position)
{
    position = w_tell();
    w_u8(0);
    INI_ASSERT(w_chunk_open8)
}

void NET_Packet::w_chunk_close8(u32 position)
{
    PACKET_CHECK(*this, position <= B.count && B.count - position >= sizeof(u8),
        position, "Invalid packet chunk header");
    const u32 size = B.count - position - sizeof(u8);
    PACKET_CHECK(*this, size < 256, size, "Packet chunk exceeds 8-bit length");
    u8 _size = (u8)size;
    w_seek(position, &_size, sizeof(_size));
    INI_ASSERT(w_chunk_close8)
}

void NET_Packet::w_chunk_open16(u32& position)
{
    position = w_tell();
    w_u16(0);
    INI_ASSERT(w_chunk_open16)
}

void NET_Packet::w_chunk_close16(u32 position)
{
    PACKET_CHECK(*this, position <= B.count && B.count - position >= sizeof(u16),
        position, "Invalid packet chunk header");
    const u32 size = B.count - position - sizeof(u16);
    PACKET_CHECK(*this, size < 65536, size, "Packet chunk exceeds 16-bit length");
    u16 _size = (u16)size;
    w_seek(position, &_size, sizeof(_size));
    INI_ASSERT(w_chunk_close16)
}

// reading
void NET_Packet::read_start()
{
    r_pos = 0;
    INI_W(move_begin());
}

u32 NET_Packet::r_begin(u16& type) // returns time of receiving
{
    r_pos = 0;
    if (!inistream)
        r_u16(type);
    else
        inistream->r_u16(type);

    PacketTrace::mark(*this, "r_begin", type);
    return timeReceive;
}

void NET_Packet::w_seek(u32 pos, const void* p, u32 count)
{
    PACKET_CHECK(*this, B.count <= sizeof(B.data) && pos <= B.count && count <= B.count - pos && (!count || p),
        count, "Packet patch exceeds written data");
    if (count)
        CopyMemory(B.data + pos, p, count);
    PacketTrace::mark(*this, "w_seek", -1, -1, -1, 0, nullptr, nullptr, int(pos));
}

void NET_Packet::r_seek(u32 pos)
{
    INI_ASSERT(r_seek)
    //AVO: changed changed condition to <= as all net packet script utils are using r_seek(0) to read the entire packet.
    PACKET_CHECK(*this, B.count <= sizeof(B.data) && pos <= B.count,
        pos, "Invalid packet read position");
    r_pos = pos;
    PacketTrace::mark(*this, "r_seek");
}

u32 NET_Packet::r_tell()
{
    INI_ASSERT(r_tell)
    return r_pos;
}

void NET_Packet::r(void* p, u32 count)
{
    R_ASSERT(inistream == NULL);
    PACKET_CHECK(*this, B.count <= sizeof(B.data) && r_pos <= B.count && count <= B.count - r_pos && (!count || p),
        count, "Packet read exceeds written data");
    if (count)
        CopyMemory(p, B.data + r_pos, count);
    r_pos += count;
}

bool NET_Packet::r_eof()
{
    INI_ASSERT(r_eof)
    return (r_pos >= B.count);
}

u32 NET_Packet::r_elapsed()
{
    INI_ASSERT(r_elapsed)
    PACKET_CHECK(*this, B.count <= sizeof(B.data) && r_pos <= B.count,
        0, "Invalid packet size or cursor");
    return B.count - r_pos;
}

void NET_Packet::r_advance(u32 size)
{
    INI_ASSERT(r_advance)
    PACKET_CHECK(*this, size <= r_elapsed(),
        size, "Advance beyond packet end");
    r_pos += size;
}

// reading - utilities
void NET_Packet::r_vec3(Fvector& A)
{
    if (!inistream)
        r(&A, sizeof(Fvector));
    else
        inistream->r_vec3(A);
} // vec3

void NET_Packet::r_vec4(Fvector4& A)
{
    if (!inistream)
        r(&A, sizeof(Fvector4));
    else
        inistream->r_vec4(A);
} // vec4

void NET_Packet::r_float(float& A)
{
    if (!inistream)
        r(&A, sizeof(float));
    else
        inistream->r_float(A);
} // float

void NET_Packet::r_u64(u64& A)
{
    if (!inistream)
        r(&A, sizeof(u64));
    else
        inistream->r_u64(A);
} // qword (8b)

void NET_Packet::r_s64(s64& A)
{
    if (!inistream)
        r(&A, sizeof(s64));
    else
        inistream->r_s64(A);
} // qword (8b)

void NET_Packet::r_u32(u32& A)
{
    if (!inistream)
        r(&A, sizeof(u32));
    else
        inistream->r_u32(A);
} // dword (4b)

void NET_Packet::r_s32(s32& A)
{
    if (!inistream)
        r(&A, sizeof(s32));
    else
        inistream->r_s32(A);
} // dword (4b)

void NET_Packet::r_u16(u16& A)
{
    if (!inistream)
        r(&A, sizeof(u16));
    else
        inistream->r_u16(A);
} // word (2b)

void NET_Packet::r_s16(s16& A)
{
    if (!inistream)
        r(&A, sizeof(s16));
    else
        inistream->r_s16(A);
} // word (2b)

void NET_Packet::r_u8(u8& A)
{
    if (!inistream)
        r(&A, sizeof(u8));
    else
        inistream->r_u8(A);
} // byte (1b)

void NET_Packet::r_s8(s8& A)
{
    if (!inistream)
        r(&A, sizeof(s8));
    else
        inistream->r_s8(A);
} // byte (1b)

// IReader compatibility
Fvector NET_Packet::r_vec3()
{
    Fvector A;
    r_vec3(A);
    return (A);
}

Fvector4 NET_Packet::r_vec4()
{
    Fvector4 A;
    r_vec4(A);
    return (A);
}

float NET_Packet::r_float_q8(float min, float max)
{
    float A;
    r_float_q8(A, min, max);
    return A;
}

float NET_Packet::r_float_q16(float min, float max)
{
    float A;
    r_float_q16(A, min, max);
    return A;
}

float NET_Packet::r_float()
{
    float A;
    r_float(A);
    return (A);
} // float

u64 NET_Packet::r_u64()
{
    u64 A = 0;
    r_u64(A);
    return (A);
} // qword (8b)

s64 NET_Packet::r_s64()
{
    s64 A = 0;
    r_s64(A);
    return (A);
} // qword (8b)

u32 NET_Packet::r_u32()
{
    u32 A = 0;
    r_u32(A);
    return (A);
} // dword (4b)

s32 NET_Packet::r_s32()
{
    s32 A = 0;
    r_s32(A);
    return (A);
} // dword (4b)

u16 NET_Packet::r_u16()
{
    u16 A = 0;
    r_u16(A);
    return (A);
} // word (2b)

s16 NET_Packet::r_s16()
{
    s16 A = 0;
    r_s16(A);
    return (A);
} // word (2b)

u8 NET_Packet::r_u8()
{
    u8 A = 0;
    r_u8(A);
    return (A);
} // byte (1b)

s8 NET_Packet::r_s8()
{
    s8 A = 0;
    r_s8(A);
    return (A);
}

void NET_Packet::r_float_q16(float& A, float min, float max)
{
    u16 val = 0;
    r_u16(val);
    A = (float(val) * (max - min)) / 65535.f + min; // floating-point-error possible
    VERIFY((A >= min - EPS_S) && (A <= max + EPS_S));
}

void NET_Packet::r_float_q8(float& A, float min, float max)
{
    u8 val = 0;
    r_u8(val);
    A = (float(val) / 255.0001f) * (max - min) + min; // floating-point-error possible
    VERIFY((A >= min) && (A <= max));
}

void NET_Packet::r_angle16(float& A) { r_float_q16(A, 0, PI_MUL_2); }
void NET_Packet::r_angle8(float& A) { r_float_q8(A, 0, PI_MUL_2); }
void NET_Packet::r_dir(Fvector& A)
{
    u16 t = 0;
    r_u16(t);
    pvDecompress(A, t);
}

void NET_Packet::r_sdir(Fvector& A)
{
    u16 t;
    float s;
    r_u16(t);
    r_float(s);
    pvDecompress(A, t);
    A.mul(s);
}

void NET_Packet::r_stringZ(pstr S)
{
    if (!inistream)
    {
        r(S, packet_string_bytes(*this));
    }
    else
    {
        inistream->r_string(S, 4096); //???
    }
}

void NET_Packet::r_stringZ(xr_string& dest)
{
    if (!inistream)
    {
        const u32 bytes = packet_string_bytes(*this);
        dest.assign(pcstr(B.data + r_pos), bytes - 1);
        r_advance(bytes);
    }
    else
    {
        string4096 buff;
        inistream->r_string(buff, sizeof(buff));
        dest = buff;
    }
}

void NET_Packet::r_stringZ(shared_str& dest)
{
    if (!inistream)
    {
        const u32 bytes = packet_string_bytes(*this);
        dest = pcstr(B.data + r_pos);
        r_advance(bytes);
    }
    else
    {
        string4096 buff = { 0 };
        inistream->r_string(buff, sizeof(buff));
        dest = buff;
    }
}

void NET_Packet::skip_stringZ()
{
    if (!inistream)
    {
        r_advance(packet_string_bytes(*this));
    }
    else
    {
        inistream->skip_stringZ();
    }
}

void NET_Packet::r_matrix(Fmatrix& M)
{
    r_vec3(M.i);
    M._14_ = 0;
    r_vec3(M.j);
    M._24_ = 0;
    r_vec3(M.k);
    M._34_ = 0;
    r_vec3(M.c);
    M._44_ = 1;
}

void NET_Packet::r_clientID(ClientID& C)
{
    u32 tmp;
    r_u32(tmp);
    C.set(tmp);
}

void NET_Packet::r_stringZ_s(pstr string, u32 const size)
{
    if (inistream)
    {
        inistream->r_string(string, size);
        return;
    }

    const u32 bytes = packet_string_bytes(*this);
    PACKET_CHECK(*this, string && bytes <= size,
        bytes, "Packet string exceeds destination");
    r(string, bytes);
}
