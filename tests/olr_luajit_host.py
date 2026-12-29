"""Linux x86-64. Supply path to host xrLuaJIT.so built from this repository.
Exercise packet + Lua failure recording inside a protected call on LuaJIT.
Reuses production packet methods, script read scope and both diagnostic sinks.
Only the fatal-exit replacement and binding harness are specific to this test.
"""
from pathlib import Path
import sys
import subprocess
import tempfile
from olr_packet_host import packet_source, part, src

lib = Path(sys.argv[1]).resolve()
code = packet_source + r'''
#include "lua.hpp"
#include "xrScriptEngine/olr_lua_fault.hpp"
'''
binding = "xrServerEntities/script_net_packet_script.cpp"
code += part(binding,"struct PacketLuaRead", "void CScriptNetPacket::script_register").rsplit("}",1)[0]
code += r'''
static NET_Packet packet;
static int read_id(lua_State* L) {
    const char* error=nullptr;
    try {
        auto n=readScalar<u16,&NET_Packet::r_u16>(&packet,L);
        lua_pushnumber(L,n);
        return 1;
    } catch(const char* why) {error=why;}
    return luaL_error(L,"%s",error);
}
static int report(lua_State* L) {
    int top=lua_gettop(L);
    const char* original=lua_tostring(L,-1);
    logOlrLuaFault(L,LUA_ERRRUN,"test.script");
    assert(top==lua_gettop(L) && original==lua_tostring(L,-1));
    return 1;
}
static std::string readText(const char* path){
    std::ifstream f(path);
    assert(f);
    return std::string(std::istreambuf_iterator<char>(f),{});
}
int main(){
    lua_State* L=luaL_newstate();
    luaL_openlibs(L);
    lua_register(L,"read_id",read_id);
    lua_pushcfunction(L,report);
    const char* script="local function run()\n local id=read_id()\n return id\nend\nlocal result=run()\nreturn result\n";
    for(int i=0;i<2;++i){
        assert(!luaL_loadbuffer(L,script,strlen(script),"@test.script"));
        packet.write_start();
        if(!i) packet.w_u16(513);
        else packet.w_u8(1);
        int status=lua_pcall(L,0,1,1);
        if(!i) assert(!status && lua_tointeger(L,-1)==513);
        else assert(status==LUA_ERRRUN && strstr(lua_tostring(L,-1),"Packet read exceeds written data"));
        lua_pop(L,1);
    }
    lua_close(L);
    const auto fault=readText("olr_packet_fault.log");
    const auto lua=readText("olr_lua_fault.log");
    for(auto& s:{fault,lua}){
        assert(s.find("test.script:2")!=s.npos);
        assert(s.find("Packet read exceeds written data")!=s.npos);
    }
    // The failing coroutine must no longer be borrowed after the read.
    try {packet.r_u16();assert(false);} catch(const char*) {}
    assert(readText("olr_packet_fault.log").find("test.script:2")==std::string::npos);
    puts("PASS LuaJIT protected call, packet fault stack + Lua error object + state lifetime");
}
'''
with tempfile.TemporaryDirectory() as d:
    root=Path(d)
    (root/"probe.cpp").write_text(code)
    subprocess.run(["g++","-std=c++17","-I"+str(src),"-I"+str(src/"xrCore"),
                    "-I"+str(src.parent/"Externals/LuaJIT/src"),"probe.cpp",str(lib),
                    "-ldl","-Wl,-rpath,"+str(lib.parent),"-o","probe"],cwd=root,check=True)
    subprocess.run(["./probe"],cwd=root,check=True)
