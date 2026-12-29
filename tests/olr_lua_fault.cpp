// Linux host. Mock only Lua's read-only stack interface. Real file I/O and process rotation.
#include <cassert>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sys/wait.h>
#include "../engine/Externals/LuaJIT/src/lua.h"
#include "../engine/src/xrScriptEngine/olr_lua_fault.hpp"
int lua_type(lua_State*,int){return LUA_TSTRING;}
const char* lua_tolstring(lua_State*,int,size_t*){return "bad item";}
int lua_getstack(lua_State*,int i,lua_Debug*){return i<35;}
int lua_getinfo(lua_State*,const char*,lua_Debug* info){
    strcpy(info->short_src,"sample.script");
    info->currentline=21;
    return 1;
}
std::string readLog(const char* file){
    std::ifstream f(file);
    assert(f);
    return std::string(std::istreambuf_iterator<char>(f),{});
}
void session(int n,int status){
    const auto pid=fork();
    assert(pid>=0);
    if(!pid){
        for(int i=0;i<n;++i)
            logOlrLuaFault(nullptr,status,"sample");
        _exit(0);
    }
    int result;
    assert(waitpid(pid,&result,0)==pid && result==0);
}
int main(){
    char path[]="/tmp/olr-lua-XXXXXX";
    assert(mkdtemp(path) && chdir(path)==0);
    setenv("OPENXRAY_ANDROID_SESSION_START_MS","12345",1);
    session(17,LUA_ERRRUN);
    const char* file="olr_lua_fault.log";
    const auto text=readLog(file);
    assert(text.find("started_ms=12345")!=text.npos && text.find("error=16 ")!=text.npos);
    assert(text.find("error=17 ")==text.npos && text.find("[32]")==text.npos);
    assert(text.find("[31] sample.script:21")!=text.npos);
    session(0,LUA_ERRRUN);
    assert(text==readLog(file));
    session(1,LUA_ERRMEM);
    assert(text==readLog("olr_lua_fault.log.bkp") && readLog(file).find("[0]")==text.npos);
    assert(chdir("/")==0);
    std::filesystem::remove_all(path);
    puts("PASS Lua fault limits, clean restart, backup and low-memory path");
}
