// The Switch host (libnx): the heap hbloader gives the process, breadcrumbs, clocks, the crash report and the
// thread bookkeeping libnx's pthread layer leaves out.
#include <switch.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cxxabi.h>
#include <exception>
#include <filesystem>
#include <malloc.h>
#include <mutex>
#include <new>
#include <string>
#include <typeinfo>
#include <unistd.h>
#include <vector>

#include "core/log.h"
#include "kernel/kernel.h"
#include "switch_platform.h"

// libnx's own (weak) takes hbloader's heap as it is. A run before this one in the process (a relaunch) may have left
// pages of it inaccessible; the heap is the largest stretch of it that is plain read/write.
extern "C" char __tls_start[], __tls_end[];
// libnx's (applet.c): 1 ends the application through the applet service when the process exits
extern "C" u32 __nx_applet_exit_mode;
// libnx/newlib globals. These have to be declared at global scope: inside port's anonymous namespace GCC 15 gives
// them internal C++ names (port::(anonymous namespace)::fake_heap_start) and the link fails.
extern "C" {
extern char* fake_heap_start;
extern char* fake_heap_end;
extern char* __malloc_sbrk_base;
extern void* sbrk(ptrdiff_t increment);
}

extern "C" void __libnx_initheap(void) {
    void* addr = nullptr;
    size_t size = 0;
    if (envHasHeapOverride()) {
        addr = envGetHeapOverrideAddr();
        size = envGetHeapOverrideSize();
    } else {
        u64 available = 0, used = 0;
        svcGetInfo(&available, InfoType_TotalMemorySize, CUR_PROCESS_HANDLE, 0);
        svcGetInfo(&used, InfoType_UsedMemorySize, CUR_PROCESS_HANDLE, 0);
        if (available > used + 0x200000) size = (available - used - 0x200000) & ~u64(0x1FFFFF);
        if (!size) size = 0x2000000 * 16;
        if (R_FAILED(svcSetHeapSize(&addr, size))) diagAbortWithResult(MAKERESULT(Module_Libnx, LibnxError_HeapAllocFailed));
    }
    u64 begin = u64(addr), end = begin + size, best_at = 0, best_size = 0, run_at = 0, run_size = 0;
    // a run's GPU buffers stay uncached after nvservices unmaps them: those pages are plain heap again once marked
    // cached
    for (u64 at = begin; at < end;) {
        MemoryInfo mi{};
        u32 page = 0;
        if (R_FAILED(svcQueryMemory(&mi, &page, at)) || !mi.size) break;
        u64 from = std::max<u64>(mi.addr, at), to = std::min<u64>(mi.addr + mi.size, end);
        if (mi.type == MemType_Heap && mi.perm == Perm_Rw && mi.attr == MemAttr_IsUncached)
            svcSetMemoryAttribute(reinterpret_cast<void*>(from), to - from, MemAttr_IsUncached, 0);
        at = to;
    }
    for (u64 at = begin; at < end;) {
        MemoryInfo mi{};
        u32 page = 0;
        if (R_FAILED(svcQueryMemory(&mi, &page, at)) || !mi.size) break;
        u64 from = std::max<u64>(mi.addr, at), to = std::min<u64>(mi.addr + mi.size, end);
        if (mi.type == MemType_Heap && mi.perm == Perm_Rw && !mi.attr) {
            if (!run_size) run_at = from;
            run_size += to - from;
            if (run_size > best_size) best_at = run_at, best_size = run_size;
        } else {
            run_size = 0;
        }
        at = to;
    }
    if (best_size) {
        addr = reinterpret_cast<void*>(best_at);
        size = best_size;
    }
    fake_heap_start = static_cast<char*>(addr);
    fake_heap_end = static_cast<char*>(addr) + size;
}

namespace port {

namespace {

bool g_stderr = true;
std::string g_root = "sdmc:/switch/scarfacenx";

FILE* g_terminate_file = nullptr;
FILE* g_allocfail_file = nullptr;
std::atomic_flag g_allocfail_busy = ATOMIC_FLAG_INIT;

void HeapLine(FILE* f, const char* tag, size_t bytes) {
    struct mallinfo mi = mallinfo();
    void* brk = sbrk(0);
    std::fprintf(f, "%s: request %zu, sbrk %p, base %p, end %p, arena %d, free %d, blocks %d\n", tag, bytes, brk,
                 static_cast<void*>(__malloc_sbrk_base), static_cast<void*>(fake_heap_end), mi.arena, mi.fordblks,
                 mi.ordblks);
}

void OnTerminate() {
    if (FILE* f = g_terminate_file) {
        g_terminate_file = nullptr;
        const std::type_info* type = abi::__cxa_current_exception_type();
        std::fprintf(f, "terminate: %s\n", type ? type->name() : "no active exception");
        try {
            std::exception_ptr e = std::current_exception();
            if (e) std::rethrow_exception(e);
        } catch (const std::exception& e) {
            std::fprintf(f, "what: %s\n", e.what());
        } catch (...) {
            std::fprintf(f, "what: not a std::exception\n");
        }
        struct mallinfo mi = mallinfo();
        std::fprintf(f, "mallinfo: arena %d fordblks %d ordblks %d hblkhd %d\n", mi.arena, mi.fordblks, mi.ordblks,
                     mi.hblkhd);
        std::fprintf(f, "heap: %p..%p, sbrk %p, malloc base %p\n", static_cast<void*>(fake_heap_start),
                     static_cast<void*>(fake_heap_end), sbrk(0), static_cast<void*>(__malloc_sbrk_base));
        std::fflush(f);
        std::fclose(f);
    }
    logx::TryFlush();
    svcExitProcess();
}

uint64_t NowMs() {
    return armTicksToNs(armGetSystemTick()) / 1000000;
}

bool SetClock(PcvModuleId module, u32 hz) {
    if (R_FAILED(clkrstInitialize())) return false;
    ClkrstSession s;
    bool ok = R_SUCCEEDED(clkrstOpenSession(&s, module, 3));
    if (ok) {
        ok = R_SUCCEEDED(clkrstSetClockRate(&s, hz));
        clkrstCloseSession(&s);
    }
    clkrstExit();
    return ok;
}

u32 ClockRate(PcvModuleId module) {
    u32 hz = 0;
    if (R_FAILED(clkrstInitialize())) return 0;
    ClkrstSession s;
    if (R_SUCCEEDED(clkrstOpenSession(&s, module, 3))) {
        clkrstGetClockRate(&s, &hz);
        clkrstCloseSession(&s);
    }
    clkrstExit();
    return hz;
}

bool Docked() { return appletGetOperationMode() == AppletOperationMode_Console; }

constexpr u32 kCpuOfficial = 1020000000;
constexpr u32 kGpuHandheld = 384000000;
constexpr u32 kGpuDocked = 768000000;
constexpr u32 kMemoryHandheld = 1331200000;
constexpr u32 kMemoryDocked = 1600000000;

void SetClocks(u32 cpu_hz, bool docked) {
    bool cpu = SetClock(PcvModuleId_CpuBus, cpu_hz);
    bool gpu = SetClock(PcvModuleId_GPU, docked ? kGpuDocked : kGpuHandheld);
    bool mem = SetClock(PcvModuleId_EMC, docked ? kMemoryDocked : kMemoryHandheld);
    LOGR("clocks (%s): CPU %u MHz%s, GPU %u MHz%s, memory %u MHz%s", docked ? "docked" : "handheld",
         ClockRate(PcvModuleId_CpuBus) / 1000000, cpu ? "" : " (not set)", ClockRate(PcvModuleId_GPU) / 1000000,
         gpu ? "" : " (not set)", ClockRate(PcvModuleId_EMC) / 1000000, mem ? "" : " (not set)");
}

// the cores the process may use, 0 to 2 (core 3 is the system's)
u32 GameCores() {
    u64 mask = 0;
    if (R_FAILED(svcGetInfo(&mask, InfoType_CoreMask, CUR_PROCESS_HANDLE, 0))) return 0;
    return u32(mask & 0x7);
}

constexpr s32 kDefaultPriority = 0x2C;
constexpr s32 kOwnerPriority = 0x2B;  // above the others, so one that strays onto an owned core gives way
std::atomic<Handle> g_core_owner[3] = {};

}  // namespace

void SetRoot(const std::string& root) { g_root = root; }
const std::string& Root() { return g_root; }

void Breadcrumb(const char* step) {
    const std::string path = g_root + "/boot.txt";
    if (FILE* f = std::fopen(path.c_str(), "a")) {
        std::fprintf(f, "%llu ms %s\n", (unsigned long long)NowMs(), step);
        std::fclose(f);
    }
}

void Fatal(const std::string& title, const std::string& text) {
    LOGE("%s", text.c_str());
    logx::Flush();
    ErrorApplicationConfig c;
    std::string dialog = title + ": " + text;
    if (R_SUCCEEDED(errorApplicationCreate(&c, dialog.c_str(), nullptr))) errorApplicationShow(&c);
}

void AllocFailure(size_t bytes) {
    if (g_allocfail_busy.test_and_set(std::memory_order_acquire)) return;
    if (FILE* f = g_allocfail_file) {
        HeapLine(f, "bad_alloc", bytes);
        std::fprintf(f, "caller: %p\n", __builtin_return_address(0));
        std::fflush(f);
    }
    g_allocfail_busy.clear(std::memory_order_release);
}

void HeapTrace(const char* tag) {
    struct mallinfo mi = mallinfo();
    LOGR("heap[%s]: sbrk %p end %p base %p, arena %u MiB, free %u MiB, blocks %d", tag, sbrk(0),
         static_cast<void*>(fake_heap_end), static_cast<void*>(__malloc_sbrk_base), unsigned(mi.arena) >> 20,
         unsigned(mi.fordblks) >> 20, mi.ordblks);
}

size_t ThreadStackSize() { return 16u << 20; }

void ThreadStarted() {
    u32 mask = GameCores();
    if (!mask || !(mask & (mask - 1))) return;
    svcSetThreadCoreMask(CUR_THREAD_HANDLE, __builtin_ctz(mask), mask);
}

void TakeCore(int core) {
    Handle self = threadGetCurHandle();
    if (core >= 0 && core <= 2 && g_core_owner[core].load() == self) return;
    u32 mask = GameCores();
    if (core < 0 || core > 2 || !(mask >> core & 1) || !(mask & ~(1u << core))) return;
    Handle before = g_core_owner[core].exchange(self);
    if (before == self) return;
    if (before) {
        svcSetThreadCoreMask(before, __builtin_ctz(mask & ~(1u << core)), mask);
        svcSetThreadPriority(before, kDefaultPriority);
    }
    Result rc = svcSetThreadCoreMask(self, core, 1u << core);
    if (R_SUCCEEDED(rc)) svcSetThreadPriority(self, kOwnerPriority);
    LOGR("threads: core %d for this thread alone%s", core, R_SUCCEEDED(rc) ? "" : " (refused)");
}

uint64_t ThreadCpuNs() {
    u64 ticks = 0;
    if (R_FAILED(svcGetInfo(&ticks, InfoType_ThreadTickCount, CUR_THREAD_HANDLE, u64(-1)))) return 0;
    return armTicksToNs(ticks);
}

bool LogToStderr() { return g_stderr; }

void NameThread(const char* name) { pthread_setname_np(pthread_self(), name); }

void ThreadEnded() {}

void Init(int, char**) {
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(g_root) / "logs", ec);
    Breadcrumb("port init");
    u64 total = 0, used = 0;
    svcGetInfo(&total, InfoType_TotalMemorySize, CUR_PROCESS_HANDLE, 0);
    svcGetInfo(&used, InfoType_UsedMemorySize, CUR_PROCESS_HANDLE, 0);
    LOGR("applet: type %d (%s), process memory %llu MiB total, %llu MiB used", int(appletGetAppletType()),
         appletGetAppletType() == AppletType_Application ? "application/title takeover" : "applet mode - limited memory",
         (unsigned long long)(total >> 20), (unsigned long long)(used >> 20));
    struct mallinfo mi = mallinfo();
    LOGR("heap: %p..%p, arena %u MiB, free %u MiB", static_cast<void*>(fake_heap_start),
         static_cast<void*>(fake_heap_end), unsigned(mi.arena) >> 20, unsigned(mi.fordblks) >> 20);
    HeapTrace("init");
    const std::string terminate_path = g_root + "/logs/terminate.txt";
    const std::string allocfail_path = g_root + "/logs/allocfail.txt";
    g_terminate_file = std::fopen(terminate_path.c_str(), "w");
    g_allocfail_file = std::fopen(allocfail_path.c_str(), "w");
    if (g_allocfail_file) std::setvbuf(g_allocfail_file, nullptr, _IONBF, 0);
    std::set_terminate(OnTerminate);
    appletSetCpuBoostMode(ApmCpuBoostMode_Normal);
    SetClocks(kCpuOfficial, Docked());
}

void KeepClocks(uint32_t) {
    static bool docked = Docked();
    static u64 checked = 0;
    u64 now = NowMs();
    if (now - checked < 2000) return;
    checked = now;
    bool d = Docked();
    if (d != docked) {
        docked = d;
        SetClocks(kCpuOfficial, d);
    }
}

void Exit(int code) {
    Breadcrumb("exit");
    logx::Flush();
    __nx_applet_exit_mode = 1;
    std::_Exit(code);
}

}  // namespace port

extern "C" Result __real_threadCreate(Thread* t, ThreadFunc entry, void* arg, void* stack_mem, size_t stack_sz, int prio,
                                      int cpuid);
extern "C" Result __real_threadClose(Thread* t);

// newlib's gaps that the shared runtime uses (switch_compat.h). pread keeps its offset search and read atomic with
// respect to other host threads: nothing else in this process is allowed to shift the same descriptor's offset.
// fseeko exists in newlib's libc, it is only missing from the headers, so the declaration is all it needs.
extern "C" ssize_t pread(int fd, void* buf, size_t count, off_t offset) {
    static std::mutex lock;
    std::lock_guard<std::mutex> held(lock);
    if (lseek(fd, offset, SEEK_SET) < 0) return -1;
    return read(fd, buf, count);
}

// Horizon has no per-thread names for user processes; the name only ever reaches log output, which uses its own.
extern "C" int pthread_setname_np(pthread_t, const char*) { return 0; }

namespace {
std::mutex g_threads_lock;
std::vector<Thread*> g_threads;
std::vector<Thread*> g_detached;

// closes the detached threads that have ended (g_threads_lock held); returns how many
int ReapEnded() {
    int n = 0;
    Handle self = threadGetCurHandle();
    for (size_t i = 0; i < g_threads.size();) {
        Thread* t = g_threads[i];
        bool detached = std::find(g_detached.begin(), g_detached.end(), t) != g_detached.end();
        if (detached && t->handle != self && R_SUCCEEDED(svcWaitSynchronizationSingle(t->handle, 0))) {
            __real_threadClose(t);
            g_threads.erase(g_threads.begin() + i);
            g_detached.erase(std::remove(g_detached.begin(), g_detached.end(), t), g_detached.end());
            n++;
        } else {
            i++;
        }
    }
    return n;
}
}  // namespace

// newlib's pthread_detach goes to this hook, which libnx leaves out: pthread_detach then fails with ENOSYS, and
// std::thread::detach throws on the first detached thread. A detached thread is never joined, so its Thread is
// closed here once it has ended.
extern "C" int __syscall_thread_detach(struct __pthread_t* p) {
    std::lock_guard<std::mutex> lock(g_threads_lock);
    g_detached.push_back(reinterpret_cast<Thread*>(p));
    return 0;
}

extern "C" Result __wrap_threadCreate(Thread* t, ThreadFunc entry, void* arg, void* stack_mem, size_t stack_sz, int prio,
                                      int cpuid) {
    Result rc = __real_threadCreate(t, entry, arg, stack_mem, stack_sz, prio, cpuid);
    std::lock_guard<std::mutex> lock(g_threads_lock);
    if (R_SUCCEEDED(rc)) {
        g_threads.push_back(t);
        ReapEnded();
    } else {
        s64 used = -1, limit = -1;
        Handle rl = INVALID_HANDLE;
        if (R_SUCCEEDED(svcGetInfo(reinterpret_cast<u64*>(&rl), InfoType_ResourceLimit, INVALID_HANDLE, 0)) && rl) {
            svcGetResourceLimitCurrentValue(&used, rl, LimitableResource_Threads);
            svcGetResourceLimitLimitValue(&limit, rl, LimitableResource_Threads);
            svcCloseHandle(rl);
        }
        LOGE("thread: threadCreate failed 0x%X, the process holds %lld of %lld threads", rc, (long long)used,
             (long long)limit);
    }
    return rc;
}

extern "C" Result __wrap_threadClose(Thread* t) {
    {
        std::lock_guard<std::mutex> lock(g_threads_lock);
        g_threads.erase(std::remove(g_threads.begin(), g_threads.end(), t), g_threads.end());
    }
    return __real_threadClose(t);
}

// libnx calls this for a CPU exception anywhere in the process: the host and guest state into the log, which is
// then written out, before the process ends. Host addresses are relative to the NRO's start, for addr2line on
// scarfacenx.elf.
extern "C" {
extern char __start__[];
alignas(16) u8 __nx_exception_stack[0x8000];
u64 __nx_exception_stack_size = sizeof(__nx_exception_stack);

void __libnx_exception_handler(ThreadExceptionDump* ctx) {
    uint64_t start = reinterpret_cast<uint64_t>(__start__), base = reinterpret_cast<uint64_t>(kernel::g_base);
    uint64_t far = ctx->far.x;
    char step[96];
    std::snprintf(step, sizeof(step), "CRASH: exception %u at pc elf +%llX", ctx->error_desc,
                  (unsigned long long)(ctx->pc.x - start));
    port::Breadcrumb(step);
    // Write the report before touching the log: the faulting thread may hold its mutex, and LOGE would deadlock the
    // handler before crash.txt exists.
    const std::string crash_path = port::Root() + "/logs/crash.txt";
    if (FILE* f = std::fopen(crash_path.c_str(), "w")) {
        std::fprintf(f, "exception %u\npc  elf +%llX\nlr  elf +%llX\nsp  %llX\nfar %llX (guest %08llX)\n",
                     ctx->error_desc, (unsigned long long)(ctx->pc.x - start), (unsigned long long)(ctx->lr.x - start),
                     (unsigned long long)ctx->sp.x, (unsigned long long)far,
                     (unsigned long long)(base && far - base < (1ull << 32) ? far - base : 0));
        for (int i = 0; i < 29; i++) std::fprintf(f, "x%-2d %llX\n", i, (unsigned long long)ctx->cpu_gprs[i].x);
        std::fclose(f);
    }
    logx::TryFlush();
    svcExitProcess();
}
}

// The host's allocation points, so a std::bad_alloc leaves the requested size and the heap state behind. libstdc++'s
// weak defaults just throw; these replace them for the whole NRO (the newlib heap is one arena, guest backing and all).
void* operator new(std::size_t n) {
    void* p = std::malloc(n ? n : 1);
    if (!p) {
        port::AllocFailure(n);
        throw std::bad_alloc();
    }
    return p;
}

void* operator new[](std::size_t n) { return ::operator new(n); }

void* operator new(std::size_t n, const std::nothrow_t&) noexcept { return std::malloc(n ? n : 1); }
void* operator new[](std::size_t n, const std::nothrow_t&) noexcept { return std::malloc(n ? n : 1); }

void* operator new(std::size_t n, std::align_val_t alignment) {
    size_t a = size_t(alignment);
    size_t len = n ? (n + a - 1) / a * a : a;
    void* p = std::aligned_alloc(a, len);
    if (!p) {
        port::AllocFailure(n);
        throw std::bad_alloc();
    }
    return p;
}

void* operator new[](std::size_t n, std::align_val_t alignment) { return ::operator new(n, alignment); }
void* operator new(std::size_t n, std::align_val_t alignment, const std::nothrow_t&) noexcept {
    size_t a = size_t(alignment);
    return std::aligned_alloc(a, n ? (n + a - 1) / a * a : a);
}
void* operator new[](std::size_t n, std::align_val_t alignment, const std::nothrow_t&) noexcept {
    return ::operator new(n, alignment, std::nothrow);
}

void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }
void operator delete(void* p, std::align_val_t) noexcept { std::free(p); }
void operator delete[](void* p, std::align_val_t) noexcept { std::free(p); }
void operator delete(void* p, std::size_t, std::align_val_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t, std::align_val_t) noexcept { std::free(p); }
