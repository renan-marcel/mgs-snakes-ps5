// PS5: the game's sound to the console's output. The runtime's audio (audio.cpp) keeps its SDL3 audio stream, but on
// the console the stream has no device: SDL's dummy driver paced its mixing with whole-millisecond sleeps (21 ms for
// a 21.3 ms period, plus the oversleep), so it made sound at its own rate, not 48 kHz; the ring between it and the
// console's output ran dry or overflowed every few hundred milliseconds, and each time clicked (the noise).
// Now the platform layer's output thread (sceAudioOut, 48 kHz stereo 16-bit, platform.c audio_start) is the only
// clock: it blocks on the hardware and, for each 256-frame grain, takes exactly that from the stream, which converts
// the game's blocks (16-bit stereo, 32 or 48 kHz) to 48 kHz with SDL's resampler and applies the volume. audio.cpp's
// cushion and drift correction (the stream's frequency ratio) work as on a real device; "playing" stands for the
// device's pause state (audioPlay).
#include <SDL3/SDL.h>

#include <atomic>
#include <cstring>
#include <mutex>

#include "platform.h"
#include "runtime.h"

namespace ps5 {

namespace {

std::mutex s_lock;  // the stream (audioAttach/audioDetach against the output thread)
SDL_AudioStream* s_stream = nullptr;
std::atomic<bool> s_playing{false};
std::atomic<uint64_t> s_underruns{0};
bool s_started = false;

// The platform layer's output thread: `count` stereo frames, 16-bit
void fill(int16_t* frames, int count, void*) {
    int got = 0;
    if (s_playing.load(std::memory_order_acquire)) {
        std::lock_guard<std::mutex> g(s_lock);
        if (s_stream) {
            const int bytes = SDL_GetAudioStreamData(s_stream, frames, count * 4);
            if (bytes > 0) got = bytes / 4;
        }
        if (got < count) s_underruns++;  // audio.cpp sees the queue run dry and pauses until its cushion is back
    }
    if (got < count) memset(frames + got * 2, 0, size_t(count - got) * 4);
}

}  // namespace

// audio.cpp, once its stream is made (48 kHz stereo 16-bit out): the output plays from it
void audioAttach(SDL_AudioStream* stream) {
    if (!s_started) {
        s_started = audio_start(fill, nullptr);
        rt::logf("ps5", "audio: %s", s_started ? "sceAudioOut, 48 kHz stereo 16-bit, pulled from the game's stream"
                                               : "the console's output could not be opened");
    }
    std::lock_guard<std::mutex> g(s_lock);
    s_stream = stream;
    s_playing = false;
}

// audio.cpp, before it destroys the stream
void audioDetach() {
    std::lock_guard<std::mutex> g(s_lock);
    s_stream = nullptr;
    s_playing = false;
}

// audio.cpp's pause/resume of the output (the cushion)
void audioPlay(bool play) { s_playing.store(play, std::memory_order_release); }

uint64_t audioUnderruns() { return s_underruns.load(); }

}  // namespace ps5
