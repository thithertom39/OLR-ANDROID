#pragma once
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <sys/syscall.h>
#include <unistd.h>

// Called only on errors, on the VM's own thread. Do not invoke Lua handlers,
// stringify user objects, or disturb the error object on the Lua stack.
static void logOlrLuaFault(lua_State* L, int code, const char* source)
{
    static std::atomic_flag writing = ATOMIC_FLAG_INIT;
    if (writing.test_and_set())
        return;

    static bool started = false;
    static unsigned reports = 0;
    const char* path = "olr_lua_fault.log";
    if (!started)
        std::rename(path, "olr_lua_fault.log.bkp");
    // Retain the first reports, including the protected call's stack before
    // unwinding. A repeated error in an update must not become per-frame I/O.
    if (reports < 16)
    {
        ++reports;
        if (auto* f = std::fopen(path, started ? "a" : "w"))
        {
            if (!started)
            {
                const auto* session = std::getenv("OPENXRAY_ANDROID_SESSION_START_MS");
                std::fprintf(f, "[OpenXRay session] started_ms=%s pid=%d\n", session ? session : "?", getpid());
                started = true;
            }
            const bool stringError = lua_type(L, -1) == LUA_TSTRING;
            std::fprintf(f, "error=%u code=%d tid=%ld file=%.256s message=%.1024s\n", reports, code,
                syscall(SYS_gettid), source ? source : "", stringError ? lua_tostring(L,-1) : "(non-string error)");
            if (code != LUA_ERRMEM)
            {
                lua_Debug info{};
                for (int i = 0; i < 32 && lua_getstack(L, i, &info); ++i)
                    if (lua_getinfo(L, "Sl", &info))
                        std::fprintf(f, "  [%d] %s:%d\n", i, info.short_src, info.currentline);
            }
            std::fflush(f);
            fsync(fileno(f));
            std::fclose(f);
        }
    }
    writing.clear();
}
