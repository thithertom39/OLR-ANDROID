"""Linux host. Pass zero or more unpacked OLR v7 *.sav.raw files.
Use production binary packet operations, diagnostics and NET_Event with host
type aliases, an in-memory reader and a throwing substitute for fatal exit.
"""
from pathlib import Path
import tempfile, subprocess, sys

src = Path(__file__).resolve().parents[1] / 'engine/src'
def part(path, start='', end=None):
    s = (src / path).read_text(encoding='utf-8-sig')
    pos = s.index(start)
    return s[pos:s.index(end,pos) if end else None] + '\n'

code = r'''
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>
#include <algorithm>
#define XR_PLATFORM_ANDROID
#define XRCORE_API
#define IC inline
#define __stdcall
#define xr_strlen strlen
#define CopyMemory memcpy
#define R_ASSERT assert
#define R_ASSERT3(expr, ...) assert(expr)
#define VERIFY assert
#define Msg(...) ((void)0)
#define CHECK_OR_EXIT(expr, why) do { if (!(expr)) throw why; } while (0)
using u8=uint8_t; using u16=uint16_t; using u32=uint32_t; using u64=uint64_t;
using s8=int8_t; using s16=int16_t; using s32=int32_t; using s64=int64_t;
using pcstr=const char*; using pstr=char*; using xr_string=std::string;
struct Fmatrix; struct ClientID { u32 value(); };
template<class T> struct _vector3 { T x,y,z; };
template<class T> struct _vector4 { T x,y,z,w; };
template<class T> using xr_vector = std::vector<T>;
struct IReader {
    const u8* p; intptr_t n;
    intptr_t elapsed() const { return n; }
    const u8* pointer() { return p; }
    void advance(int k) { assert(k>=0 && k<=n); n-=k;p+=k; }
    u16 r_u16() { u16 v;assert(n>=2);memcpy(&v,p,2);advance(2);return v; }
    u32 r_u32() { u32 v;assert(n>=4);memcpy(&v,p,4);advance(4);return v; }
};
'''
code += part('xrCore/net_utils.h','// fwd. decl.', '#endif /*_INCDEF')
core = 'xrCore/NET_utils.cpp'
code += part('xrCore/PacketReadScope.h','class PacketReadScope')
code += part(core,'#include "PacketTrace.h"', 'void NET_Packet::w_float_q16')
code += part(core,'void NET_Packet::w_chunk_open8','Fvector NET_Packet::r_vec3()')
code += part(core,'float NET_Packet::r_float()', 'void NET_Packet::r_float_q16(float&')
code += part(core,'void NET_Packet::skip_stringZ()', 'void NET_Packet::r_matrix')
code += part(core,'void NET_Packet::r_stringZ_s(pstr')
code += part('xrGame/SavePacket.h','inline void readSavePacket')
code += 'enum { M_UPDATE, M_SPAWN, M_EVENT, M_MOVE_PLAYERS, M_STATISTIC_UPDATE, M_FILE_TRANSFER, M_GAMEMESSAGE }; int g_dwEventDelay=0;\n'
code += part('xrGame/NET_Queue.h','class NET_Event','IC bool operator')
code += r'''
'''
packet_source = code
code += r'''
unsigned failures;
template<class F> void reject(F f) {
    try { f(); } catch(const char*) { ++failures;return; }
    assert(false);
}
std::string contents(const char* name) {
    std::ifstream f(name,std::ios::binary);assert(f);
    return {std::istreambuf_iterator<char>(f),{}};
}
void checkSave(const char* path) {
    auto raw=contents(path);
    IReader r{(const u8*)raw.data(),intptr_t(raw.size())};
    while (true) {
        u32 id=r.r_u32(), n=r.r_u32();
        if (id==2) { assert(n<=r.n);r.n=n;break; }
        r.advance(n);
    }
    const auto count=r.r_u32(); u32 largest=0;
    NET_Packet p;
    for(u32 i=0;i<count;++i) for (u16 expected : {M_SPAWN,M_UPDATE}) {
        const u8* start=r.pointer()+2;
        readSavePacket(r,p);
        u16 msg; p.r_begin(msg);
        assert(msg==expected && !memcmp(p.B.data,start,p.B.count));
        largest=std::max(largest,p.B.count);
        p.r_advance(p.r_elapsed()); assert(p.r_eof());
    }
    assert(!r.n);
    std::cout<<count<<" spawn/update pairs, max="<<largest<<"\n";
}
int main(int argc, char** argv) {
    NET_Packet p,q;
    p.w_u8(1); p.w_u16(0xabcd);
    {
        PacketReadScope item(p,1);
        assert(p.r_u8()==1 && p.r_eof());
        reject([&]{p.r_u8();});
        reject([&]{PacketReadScope nested(p,1);});
    }
    assert(p.r_u16()==0xabcd && p.r_eof());
    p.construct(nullptr,0); p.r(nullptr,0);
    reject([&]{ p.r_u8(); });
    p.w_begin(M_EVENT); p.w_u32(1234); p.w_u16(7); p.w_u16(42);p.w_u16(99);
    NET_Event ev;ev.import(p);
    assert(p.r_eof() && ev.type==7 && ev.destination==42 && ev.timestamp==1234);
    p.w_begin(M_SPAWN);assert(!p.r_tell());
    ev.implication(q);assert(q.r_u16()==99 && q.r_eof());
    ev.import(p);ev.implication(q);assert(!ev.type && !ev.destination && !ev.timestamp && q.r_u16()==M_SPAWN);
    p.write_start();assert(!p.r_tell());p.w_stringZ("ab");
    char dst[3];reject([&]{p.r_stringZ_s(dst,2);});
    p.r_stringZ_s(dst);assert(!strcmp(dst,"ab") && p.r_eof());
    p.construct("ab",2);reject([&]{p.r_stringZ_s(dst);});
    struct { char dst[3]; char guard[4]; } out={{'x','y','z'}, "end"};
    p.construct("abc",4);reject([&]{p.r_stringZ(out.dst);});
    assert(p.r_tell()==0 && !memcmp(out.dst,"xyz",3) && !strcmp(out.guard,"end"));
    p.construct("ab",3); p.r_stringZ(out.dst); assert(p.r_eof() && !strcmp(out.dst,"ab"));
    p.construct("",1); p.r_stringZ(out.dst); assert(p.r_eof() && !out.dst[0]);
    p.construct("ab",2);reject([&]{p.r_stringZ(out.dst);});
    p.r_seek(2);reject([&]{p.r_seek(3);});reject([&]{p.r_advance(~0u);});
    reject([&]{p.w_seek(~0u,dst,1);});
    reject([&]{p.construct(dst,~0u);});
    u32 idx;u8 bytes[NET_PacketSizeLimit]={};
    p.write_start();p.w_chunk_open8(idx);p.w(bytes,255);p.w_chunk_close8(idx);
    assert(p.r_u8()==255);p.w_u8(1);
    reject([&]{p.w_chunk_close8(idx);});reject([&]{p.w_chunk_close16(~0u);});
    p.write_start();p.w_chunk_open16(idx);p.w(bytes,sizeof(bytes)-2);p.w_chunk_close16(idx);
    assert(p.r_u16()==sizeof(bytes)-2);reject([&]{p.w_u8(1);});
    for (int n: {0,1,2,3,16385,65535}) {
        std::vector<u8> data(n+2);data[0]=u8(n);data[1]=u8(n>>8);
        IReader r{data.data(),n==3?4:n+2};
        if (n==2) {readSavePacket(r,p);assert(!r.n && p.B.count==2);}
        else reject([&]{readSavePacket(r,p);});
    }
    for (int i=1;i<argc;++i) checkSave(argv[i]);
    PacketTrace::frame(1273);p.construct("abc",3);p.r_seek(2);
    for (int i=0;i<20;++i) PacketTrace::mark(p,"test",2,i,42,99,"section","visual");
    PacketTrace::bindLua(&p,[](void*,FILE* f){fputs("test callback\n",f);});
    reject([&]{p.r_u32();});
    auto trace=contents("olr_packet_fault.log");
    for (auto token: {"frame=1273","pos=2 written=3 request=4 remaining=1",
            "event=19 id=42","section=section visual=visual","bytes[0]: 61 62 63","#00","test callback"})
        assert(trace.find(token)!=std::string::npos);
    assert(trace.find("event=3 id=")==std::string::npos);
    PacketTrace::bindLua(nullptr,nullptr);
    p.construct(nullptr,0);reject([&]{p.r_u8();});
    assert(contents("olr_packet_fault.log.bkp")==trace);
    assert(contents("olr_packet_fault.log").find("test callback")==std::string::npos);
    std::cout<<"PASS packet host, "<<failures<<" invalid cases rejected, trace+rotation\n";
}
'''
if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as tmp:
        Path(tmp,'host.cpp').write_text(code)
        subprocess.run(['g++','-std=c++17','-g','-O1','-fsanitize=address,undefined',
            '-fno-sanitize-recover=all','-I'+str(src/'xrCore'),'host.cpp','-ldl','-o','host'],cwd=tmp,check=True)
        subprocess.run(['./host',*[str(Path(f).resolve()) for f in sys.argv[1:]]],cwd=tmp,check=True)
