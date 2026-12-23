// Nintendo Switch audio: the guest mixer's 48 kHz stereo float blocks go to audout as signed 16-bit PCM.
// audout runs at 48 kHz stereo natively, so no resampling is needed. A few 10 ms buffers stay queued; the mixer
// thread blocks on the oldest one finishing, which also paces the game's audio clock like the console's DAC.
#include <switch.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <thread>

#include "audio/audio.h"
#include "core/log.h"

namespace audio {
namespace {

constexpr uint32_t kBlockFrames = kRate / 100;          // 10 ms
constexpr uint32_t kBuffers = 4;
constexpr size_t kBufferBytes = (kBlockFrames * 2 * sizeof(int16_t) + 0xFFF) & ~size_t(0xFFF);  // audout wants 4 KB

std::atomic<bool> g_suspended{false};

void Run(std::function<void(float*, uint32_t)> render) {
    std::array<float, kBlockFrames * 2> block{};
    bool device = R_SUCCEEDED(audoutInitialize()) && R_SUCCEEDED(audoutStartAudioOut());
    if (!device) LOGE("audio: audout unavailable, keeping the mixer clock running silently");
    else LOGI("audio: audout %u Hz, %u channels", audoutGetSampleRate(), audoutGetChannelCount());

    AudioOutBuffer buffers[kBuffers] = {};
    void* memory[kBuffers] = {};
    for (uint32_t i = 0; i < kBuffers; i++) {
        memory[i] = std::aligned_alloc(0x1000, kBufferBytes);
        std::memset(memory[i], 0, kBufferBytes);
        buffers[i].buffer = memory[i];
        buffers[i].buffer_size = kBufferBytes;
        buffers[i].data_size = kBlockFrames * 2 * sizeof(int16_t);
        buffers[i].data_offset = 0;
    }
    uint32_t queued = 0, next = 0;
    auto silent_at = std::chrono::steady_clock::now();

    for (;;) {
        if (g_suspended.load(std::memory_order_relaxed)) {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            continue;
        }
        render(block.data(), kBlockFrames);
        if (!device) {
            silent_at += std::chrono::milliseconds(10);
            if (std::chrono::steady_clock::now() - silent_at > std::chrono::milliseconds(100))
                silent_at = std::chrono::steady_clock::now();
            std::this_thread::sleep_until(silent_at);
            continue;
        }
        if (queued == kBuffers) {
            // wait for the oldest buffer, then reuse it
            AudioOutBuffer* released = nullptr;
            u32 count = 0;
            if (R_FAILED(audoutWaitPlayFinish(&released, &count, UINT64_MAX)) || !count) continue;
            queued -= count;
        }
        auto* pcm = static_cast<int16_t*>(memory[next]);
        for (size_t i = 0; i < block.size(); i++)
            pcm[i] = int16_t(std::lrintf(std::clamp(block[i], -1.0f, 1.0f) * 32767.0f));
        armDCacheFlush(pcm, kBufferBytes);
        if (R_SUCCEEDED(audoutAppendAudioOutBuffer(&buffers[next]))) {
            queued++;
            next = (next + 1) % kBuffers;
        }
    }
}

}  // namespace

void StartOutput(std::function<void(float*, uint32_t)> render) { std::thread(Run, std::move(render)).detach(); }

void SetSuspended(bool suspended) { g_suspended.store(suspended, std::memory_order_relaxed); }
void DeviceChanged(bool) {}

}  // namespace audio
