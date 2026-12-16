// Android's ADPF (thermal/fps hints) has no Horizon equivalent: the guest keeps its own 30 Hz pacing and the clock
// policy is set once in switch_platform.cpp. These stubs satisfy the shared declarations in port/android/android_adpf.h
// that vk_backend.cpp calls, while dynamic resolution stays disabled (AndroidExtras::thermal_drs is false).
#include <cstdint>

#include "android_adpf.h"

namespace adpf {

void Init() {}
void Shutdown() {}

void RegisterGuestThread(pid_t) {}
void RegisterRenderThread(pid_t) {}

void UpdateTargetFps(uint32_t) {}
void ReportFrameWorkNs(int64_t) {}

// There is no thermal sensor to poll: report the "no reading" state and let the caller keep the current scale.
ThermalInfo PollThermal(float) { return {}; }

float ComputeEffectiveScale(float requested_scale, bool, int, float, uint32_t) { return requested_scale; }

}  // namespace adpf
