#ifdef XR_PLATFORM_ANDROID
#include <atomic>
#include <cstdlib>
#include <dlfcn.h>
#include <unistd.h>
#include <sys/syscall.h>
#include <unwind.h>

namespace PacketTrace
{
namespace
{
struct Entry
{
    uintptr_t packet;
    const char* operation;
    unsigned pos, written;
    int message, event, id, size;
    uint64_t cls;
    char section[48], visual[80];
};

constexpr unsigned capacity = 16;
thread_local Entry history[capacity];
thread_local unsigned cursor, used;
thread_local void* luaState;
thread_local LuaDump luaDump;
std::atomic<unsigned> currentFrame{0};

template <size_t N>
void copyText(char (&dst)[N], const char* src)
{
    size_t i = 0;
    if (src)
        for (; i + 1 < N && src[i]; ++i)
            dst[i] = src[i] >= ' ' ? src[i] : '?';
    dst[i] = 0;
}

struct Stack
{
    FILE* file;
    unsigned depth;
};

_Unwind_Reason_Code unwind(_Unwind_Context* context, void* arg)
{
    auto& stack = *static_cast<Stack*>(arg);
    uintptr_t pc = _Unwind_GetIP(context);
    if (!pc || stack.depth >= 48)
        return _URC_END_OF_STACK;
#ifdef __aarch64__
    if (pc >= 4)
        pc -= 4; // Return address -> BL/BLR instruction.
#endif
    Dl_info info{};
    if (dladdr(reinterpret_cast<void*>(pc), &info) && info.dli_fname)
    {
        const char* slash = std::strrchr(info.dli_fname, '/');
        std::fprintf(stack.file, "#%02u %s+0x%zx\n", stack.depth++, slash ? slash + 1 : info.dli_fname,
            size_t(pc - reinterpret_cast<uintptr_t>(info.dli_fbase)));
    }
    else
        std::fprintf(stack.file, "#%02u unknown pc=0x%zx\n", stack.depth++, size_t(pc));
    return _URC_NO_REASON;
}
}

void frame(unsigned number) { currentFrame.store(number, std::memory_order_relaxed); }

void bindLua(void* state, LuaDump dump)
{
    luaState = state;
    luaDump = dump;
}

void mark(const NET_Packet& packet, const char* operation, int message, int event, int id, uint64_t cls,
    const char* section, const char* visual, int size)
{
    auto& item = history[cursor];
    item.packet = reinterpret_cast<uintptr_t>(&packet);
    item.operation = operation;
    item.pos = packet.r_pos;
    item.written = packet.B.count;
    item.message = message;
    item.event = event;
    item.id = id;
    item.size = size;
    item.cls = cls;
    copyText(item.section, section);
    copyText(item.visual, visual);
    cursor = (cursor + 1) % capacity;
    if (used < capacity)
        ++used;
}

static void fault(const NET_Packet& packet, const char* operation, unsigned request, const char* reason)
{
    static std::atomic_flag busy = ATOMIC_FLAG_INIT;
    if (busy.test_and_set())
        return;
    const unsigned pos = packet.r_pos, written = packet.B.count;
    const unsigned limit = written <= sizeof(packet.B.data) ? written : 0;
    const unsigned remaining = pos <= limit ? limit - pos : 0;
    const auto frameNo = currentFrame.load(std::memory_order_relaxed);
    const long tid = syscall(SYS_gettid);
    const char* start = std::getenv("OPENXRAY_ANDROID_SESSION_START_MS");
    // Same game working directory as frame_trace.log. Only a new fault rotates it.
    const char* path = "olr_packet_fault.log";
    FILE* file = std::fopen("olr_packet_fault.tmp", "w");
    if (file)
    {
        std::fprintf(file, "[OpenXRay session] started_ms=%s pid=%d tid=%ld frame=%u\n"
            "%s: %s packet=%p pos=%u written=%u request=%u remaining=%u capacity=%zu\n",
            start ? start : "?", getpid(), tid, frameNo, operation, reason, static_cast<const void*>(&packet),
            pos, written, request, remaining, sizeof(packet.B.data));
        for (unsigned i = used; i; --i)
        {
            const auto& entry = history[(cursor + capacity - i) % capacity];
            std::fprintf(file, "%c %s packet=0x%zx pos=%u written=%u msg=%d event=%d id=%d class=%016llx "
                "section=%s visual=%s size=%d\n", entry.packet == reinterpret_cast<uintptr_t>(&packet) ? '*' : '-',
                entry.operation, size_t(entry.packet), entry.pos, entry.written, entry.message, entry.event, entry.id,
                static_cast<unsigned long long>(entry.cls), entry.section, entry.visual, entry.size);
        }
        const unsigned center = pos < limit ? pos : limit;
        const unsigned first = center > 32 ? center - 32 : 0;
        std::fprintf(file, "bytes[%u]:", first);
        for (unsigned i = first; i < limit && i < center + 32; ++i)
            std::fprintf(file, " %02x", unsigned(packet.B.data[i]));
        std::fputc('\n', file);
        std::fflush(file);
        Stack stack{file, 0};
        _Unwind_Backtrace(unwind, &stack);
        if (luaState && luaDump)
            luaDump(luaState, file);
        const bool saved = std::fflush(file) == 0 && !std::ferror(file);
        fsync(fileno(file));
        std::fclose(file);
        if (saved)
        {
            std::rename(path, "olr_packet_fault.log.bkp");
            std::rename("olr_packet_fault.tmp", path);
        }
    }
    Msg("! [packet] %s tid=%ld frame=%u pos=%u written=%u request=%u remaining=%u",
        operation, tid, frameNo, pos, written, request, remaining);
    busy.clear();
}
}
#else
namespace PacketTrace
{
static void fault(const NET_Packet&, const char*, unsigned, const char*) {}
}
#endif
