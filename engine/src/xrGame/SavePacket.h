#pragma once

#include "xrCore/FS.h"
#include "xrCore/net_utils.h"

// Both saved A-Life records and SLS use a u16 byte length including the message ID.
inline void readSavePacket(IReader& stream, NET_Packet& packet)
{
    CHECK_OR_EXIT(stream.elapsed() >= 2, "Missing saved packet length");
    const u16 bytes = stream.r_u16();
    CHECK_OR_EXIT(bytes >= sizeof(u16) && bytes <= stream.elapsed(), "Truncated saved packet");
    packet.construct(stream.pointer(), bytes); // validates capacity before copying
    stream.advance(bytes);
}
