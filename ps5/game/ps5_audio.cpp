// PS5: the game's sound to the console's output. The runtime's audio (audio.cpp) stays SDL3's: on the console SDL
// runs its dummy driver (SDL_AUDIO_DRIVER=dummy, 48 kHz stereo float: ps5_startup.cpp), which mixes at the pace
// of real time and drops the result. Its postmix callback copies each mixed buffer, as 16-bit, into a ring; the
// platform layer's output thread (sceAudioOut, 48 kHz stereo 16-bit, platform.c audio_start) plays from the ring.
// Both run at 48 kHz in real time; the ring (about 170 ms) takes up the difference: when the output finds too
// little it plays silence for the rest, when the mix finds the ring full it drops its oldest samples.
#include <SDL3/SDL.h>

#include <atomic>
#include <cstring>
#include <mutex>

#include "platform.h"
#include "runtime.h"

namespace ps5 {

namespace {

constexpr int kFrames = 8192;  // stereo frames in the ring (170 ms at 48 kHz)
int16_t s_ring[kFrames * 2];
size_t s_read = 0, s_write = 0;  // frames, ever increasing
std::mutex s_lock;
std::atomic<uint64_t> s_underruns{0}, s_dropped{0};

int16_t toS16(float v) {
    const float c = v < -1.f ? -1.f : v > 1.f ? 1.f : v;
    return int16_t(c * 32767.f);
}

// SDL's device thread: the mix of every stream, `buflen` bytes of the device's format (float, `spec` channels)
void SDLCALL postmix(void*, const SDL_AudioSpec* spec, float* buffer, int buflen) {
    const int channels = spec->channels;
    const int frames = buflen / int(sizeof(float)) / channels;
    std::lock_guard<std::mutex> g(s_lock);
    for (int i = 0; i < frames; i++) {
        if (s_write - s_read >= kFrames) {  // full: the oldest frame goes
            s_read++;
            s_dropped++;
        }
        int16_t* out = s_ring + (s_write % kFrames) * 2;
        const float* in = buffer + size_t(i) * channels;
        out[0] = toS16(in[0]);
        out[1] = toS16(channels > 1 ? in[1] : in[0]);
        s_write++;
    }
}

// The platform layer's output thread: `count` stereo frames, 16-bit
void fill(int16_t* frames, int count, void*) {
    std::lock_guard<std::mutex> g(s_lock);
    int i = 0;
    for (; i < count && s_read < s_write; i++, s_read++) memcpy(frames + i * 2, s_ring + (s_read % kFrames) * 2, 4);
    if (i < count) {
        memset(frames + i * 2, 0, size_t(count - i) * 4);
        if (i) s_underruns++;  // (an empty ring before the game's first sound is not counted)
    }
}

bool s_started = false;

}  // namespace

// audio.cpp, once its stream is open on SDL's (dummy) device
void audioAttach(SDL_AudioDeviceID device) {
    if (!s_started) {
        s_started = audio_start(fill, nullptr);
        rt::logf("ps5", "audio: %s", s_started ? "sceAudioOut, 48 kHz stereo 16-bit" : "the console's output could not be opened");
    }
    if (!SDL_SetAudioPostmixCallback(device, postmix, nullptr))
        rt::logf("ps5", "audio: SDL_SetAudioPostmixCallback: %s", SDL_GetError());
}

uint64_t audioUnderruns() { return s_underruns.load(); }
uint64_t audioDropped() { return s_dropped.load(); }

}  // namespace ps5
