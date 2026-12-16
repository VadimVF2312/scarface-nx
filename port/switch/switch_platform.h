#pragma once
// The parts of the Switch host the shared runtime asks for: the guest's 4 GB, breadcrumbs, clocks and libnx
// thread bookkeeping.
#include <cstddef>
#include <cstdint>
#include <string>

namespace port {

// kernel/memory.cpp: the guest's 4 GB address space (switch_memory.cpp)
uint8_t* ReserveGuest();
bool MapPhysical(uint32_t first, uint32_t second, uint32_t size);
bool CommitGuest(uint32_t va, uint32_t len);
void DecommitGuest(uint32_t va, uint32_t len);
void ReleaseGuest();

// early boot steps, written to boot.txt at once (a crash before the log opens still shows how far it got)
void Breadcrumb(const char* step);
// a message the player must see before the game exits
void Fatal(const std::string& title, const std::string& text);

// the data root (defaults to sdmc:/switch/scarfacenx; main may point it at the folder the NRO was launched from)
void SetRoot(const std::string& root);
const std::string& Root();

// a host thread's stack (recompiled code nests host frames as deep as the guest's calls)
size_t ThreadStackSize();
void ThreadStarted();
void TakeCore(int core);
uint64_t ThreadCpuNs();
bool LogToStderr();
void NameThread(const char* name);
void ThreadEnded();

// clocks and platform start/exit
void Init(int argc, char** argv);
void KeepClocks(uint32_t cpu_mhz);
[[noreturn]] void Exit(int code);

// a host operator new that ran out of memory: logs the size and the heap state to logs/allocfail.txt
void AllocFailure(size_t bytes);
// one heap line at a tag: sbrk break, heap bounds, mallinfo's arena and free (no allocation)
void HeapTrace(const char* tag);

}  // namespace port
