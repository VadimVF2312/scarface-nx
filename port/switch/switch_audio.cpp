// 48 kHz stereo through libnx's audout. The game's mixer pulls interleaved float frames from dsound's Render; the
// feeder thread keeps four device buffers queued, so a late frame does not run the device dry.
#include <switch.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <thread>
#include <vector>

#include "audio/audio.h"
#include "core/log.h"

namespace audio {

namespace {

constexpr u32 kFrames = 1024;               // 21.3 ms at 48 kHz
constexpr u32 kBuffers = 4;
constexpr u32 kBytes = kFrames * 2 * 2;     // stereo int16

struct Voice {
    AudioOutBuffer buf{};
    void* pcm = nullptr;
};

Voice g_voices[kBuffers];
std::atomic<bool> g_running{false};
std::thread g_thread;
std::vector<float> g_float(kFrames * 2);

int16_t ToS16(float v) {
    v = std::clamp(v, -1.0f, 1.0f);
    return int16_t(std::lrintf(v * 32767.0f));
}

void Fill(Voice& v, const std::function<void(float*, uint32_t)>& render) {
    render(g_float.data(), kFrames);
    int16_t* out = static_cast<int16_t*>(v.pcm);
    for (u32 i = 0; i < kFrames * 2; i++) out[i] = ToS16(g_float[i]);
    v.buf.data_size = kBytes;
    v.buf.data_offset = 0;
}

void Run(const std::function<void(float*, uint32_t)>& render) {
    pthread_setname_np(pthread_self(), "audio");
    LOGR("audio: feeder thread running");
    for (u32 i = 0; i < kBuffers; i++) {
        Fill(g_voices[i], render);
        audoutAppendAudioOutBuffer(&g_voices[i].buf);
    }
    LOGR("audio: initial %u buffers queued", kBuffers);
    int failures = 0;
    while (g_running.load(std::memory_order_acquire)) {
        AudioOutBuffer* released = nullptr;
        u32 count = 0;
        Result rc = audoutWaitPlayFinish(&released, &count, 1000000000ull);
        if (R_FAILED(rc)) {
            // A timeout is what a suspended applet looks like: the mixer still has to be pulled, so the game keeps
            // advancing, and playback resumes by itself once audout hands buffers back. Bailing out here would leave
            // the title silent for the rest of the run.
            if (++failures <= 4) LOGE("audio: audoutWaitPlayFinish 0x%X", rc);
            svcSleepThread(10'000'000);
            continue;
        }
        failures = 0;
        if (!released) continue;
        Voice* v = nullptr;
        for (Voice& c : g_voices)
            if (released == &c.buf) {
                v = &c;
                break;
            }
        if (!v) {
            // the service handed back a buffer we did not submit; keep the queue moving with the first one
            v = &g_voices[0];
        }
        Fill(*v, render);
        audoutAppendAudioOutBuffer(&v->buf);
    }
}

// No device (an emulator without audio, or a service that refused): still pull the mixer at real time so the game's
// sound state advances instead of stalling.
void RunSilent(std::function<void(float*, uint32_t)> render) {
    pthread_setname_np(pthread_self(), "audio_silent");
    std::vector<float> buf(kRate / 100 * 2);
    while (g_running.load(std::memory_order_acquire)) {
        render(buf.data(), kRate / 100);
        svcSleepThread(10'000'000);
    }
}

}  // namespace

void StartOutput(std::function<void(float*, uint32_t)> render) {
    if (g_running.exchange(true, std::memory_order_acq_rel)) return;

    // audoutInitialize already opens the default ("DeviceOut") output at 48 kHz stereo; opening another device
    // with audoutOpenAudioOut on top of it fails (0xD401), which is what the first Switch run hit.
    Result rc = audoutInitialize();
    u32 rate = 0, channels = 0;
    PcmFormat format = PcmFormat_Invalid;
    AudioOutState state = AudioOutState_Stopped;
    if (R_SUCCEEDED(rc)) {
        rate = audoutGetSampleRate();
        channels = audoutGetChannelCount();
        format = audoutGetPcmFormat();
        state = audoutGetDeviceState();
        LOGI("audio: audout device %u Hz %u ch format %d state %d", rate, channels, int(format), int(state));
        rc = audoutStartAudioOut();
        if (R_SUCCEEDED(rc)) LOGR("audio: audout started, %u Hz %u ch format %d", rate, channels, int(format));
    }
    if (R_FAILED(rc)) {
        LOGE("audio: audout unavailable (0x%X), running silent", rc);
        g_thread = std::thread(RunSilent, std::move(render));
        return;
    }
    if (rate != kRate || channels != 2 || format != PcmFormat_Int16) {
        LOGW("audio: device is %u Hz %u ch format %d, expected %u Hz 2 ch Int16", rate, channels, int(format),
             unsigned(kRate));
    }
    for (Voice& v : g_voices) {
        v.pcm = aligned_alloc(0x1000, 0x1000);
        std::memset(v.pcm, 0, 0x1000);
        v.buf.buffer = v.pcm;
        v.buf.buffer_size = 0x1000;
        v.buf.data_size = kBytes;
        v.buf.data_offset = 0;
        v.buf.next = nullptr;
    }
    g_thread = std::thread(Run, std::move(render));
}

}  // namespace audio
