#pragma once
#include "xrCore/net_utils.h"

// A subrecord's EOF belongs to that object. Its optional fields must never
// consume the next object's header. Do not move the cursor on scope exit.
class PacketReadScope
{
    NET_Packet& packet;
    const u32 outerSize;
public:
    XRCORE_API PacketReadScope(NET_Packet& parent, u32 size);
    ~PacketReadScope() { packet.B.count = outerSize; }
    PacketReadScope(const PacketReadScope&) = delete;
    PacketReadScope& operator=(const PacketReadScope&) = delete;
};
