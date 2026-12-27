#include "runtime.hpp"
#include "test_support.hpp"
#include <algorithm>
#include <cmath>
#include <iostream>

using test::require;

namespace {
Uint64 clock_ns = SDL_NS_PER_SECOND;
SDL_AudioSpec device_spec{SDL_AUDIO_S16, 2, 48000};
int device_period = 480;
bool fail_open = false, fail_resume = false, fail_ratio = false, fail_put = false;
}

extern "C" SDL_AudioStream* SDLCALL __wrap_SDL_OpenAudioDeviceStream(
        SDL_AudioDeviceID, const SDL_AudioSpec* input, SDL_AudioStreamCallback, void*) {
    if (fail_open) { SDL_SetError("fixture open failure"); return nullptr; }
    return SDL_CreateAudioStream(input, &device_spec);
}
extern "C" SDL_AudioDeviceID SDLCALL __wrap_SDL_GetAudioStreamDevice(SDL_AudioStream*) { return 1; }
extern "C" bool SDLCALL __wrap_SDL_GetAudioDeviceFormat(SDL_AudioDeviceID, SDL_AudioSpec* spec, int* frames) {
    if (spec) *spec = device_spec;
    if (frames) *frames = device_period;
    return true;
}
extern "C" bool SDLCALL __wrap_SDL_ResumeAudioStreamDevice(SDL_AudioStream*) {
    return !fail_resume || SDL_SetError("fixture resume failure");
}
extern "C" bool SDLCALL __wrap_SDL_PauseAudioStreamDevice(SDL_AudioStream*) { return true; }
extern "C" Uint64 SDLCALL __wrap_SDL_GetTicksNS() { return clock_ns; }
extern "C" bool SDLCALL __real_SDL_SetAudioStreamFrequencyRatio(SDL_AudioStream*, float);
extern "C" bool SDLCALL __wrap_SDL_SetAudioStreamFrequencyRatio(SDL_AudioStream* stream, float ratio) {
    return fail_ratio ? SDL_SetError("fixture rate-control failure") :
                        __real_SDL_SetAudioStreamFrequencyRatio(stream, ratio);
}
extern "C" bool SDLCALL __real_SDL_PutAudioStreamData(SDL_AudioStream*, const void*, int);
extern "C" bool SDLCALL __wrap_SDL_PutAudioStreamData(SDL_AudioStream* stream, const void* data, int size) {
    return fail_put ? SDL_SetError("fixture submission failure") :
                      __real_SDL_PutAudioStreamData(stream, data, size);
}

// SDL's real resampler drains into a deterministic simulated device. Source and
// sink have independently configurable clocks; no sleeping or physical output.
struct Playback {
    Audio audio;
    double source_fraction = 0, sink_fraction = 0, elapsed = 0;
    double lowest = 1e9, highest = 0;
    unsigned short_reads = 0;
    bool quantized_device = false;
    std::vector<int16_t> samples, output;

    explicit Playback(int rate = 48000) { audio.open(rate); }
    void frame(double fps, double source_drift = 0, double sink_drift = 0,
               bool paced = true, double interval = 0) {
        double seconds = interval > 0 ? interval : 1 / fps;
        audio.begin_frame(fps, paced);
        source_fraction += audio.rate / fps * (1 + source_drift);
        size_t frames = size_t(source_fraction);
        source_fraction -= frames;
        samples.resize(frames * 2);
        for (size_t n = 0; n < frames; ++n) {
            samples[n * 2] = 1200;
            samples[n * 2 + 1] = -2400;
        }
        require(audio.push(samples.data(), frames) == frames && audio.flush(), "submit simulated frame");
        sink_fraction += device_spec.freq * seconds * (1 + sink_drift);
        size_t wanted = size_t(sink_fraction);
        if (quantized_device) wanted = wanted / size_t(device_period) * size_t(device_period);
        sink_fraction -= wanted;
        output.resize(wanted * 2);
        int got = wanted ? SDL_GetAudioStreamData(audio.stream, output.data(), int(output.size() * sizeof(int16_t))) : 0;
        require(got >= 0, "drain simulated audio device");
        elapsed += seconds;
        require(audio.queued_ms() <= 120.001, "rate correction bypassed the emergency queue ceiling");
        if (elapsed > 30) {
            if (got < int(wanted * 4)) ++short_reads;
            double queue = audio.queued_ms();
            lowest = std::min(lowest, queue);
            highest = std::max(highest, queue);
        }
        clock_ns += Uint64(seconds * SDL_NS_PER_SECOND);
        double ratio = SDL_GetAudioStreamFrequencyRatio(audio.stream);
        require(std::isfinite(ratio) && ratio >= .995 - 1e-6 && ratio <= 1.005 + 1e-6,
                "queue correction exceeded the half-percent playback-rate bound");
    }
    void settle(double fps, double source_drift = 0, double sink_drift = 0, double seconds = 180) {
        for (unsigned n = 0; n < unsigned(seconds * fps); ++n) frame(fps, source_drift, sink_drift);
    }
    void stable() const {
        require(audio.dropped_frames == 0, "clock drift filled the audio queue and discarded samples");
        require(short_reads == 0, "clock drift starved audio playback after settling");
        require(lowest >= 8 && highest <= 85, "queue did not settle to a bounded low-latency cushion");
        for (size_t n = 0; n < output.size() / 2; ++n)
            require(std::abs(int(output[n * 2]) - 1200) <= 4 &&
                    std::abs(int(output[n * 2 + 1]) + 2400) <= 4,
                    "stabilized playback changed amplitude or stereo channel routing");
    }
};

static void drift_tests() {
    for (auto [rate, fps] : {std::pair{32768, 59.8261}, {48000, 50.0}, {44100, 60.0988}}) {
        for (double drift : {-.002, .002}) {
            Playback p(rate);
            p.settle(fps, drift);
            p.stable();
        }
    }
    // A sink with the faster clock needs the opposite correction.
    Playback sink;
    sink.settle(60, 0, .002);
    sink.stable();
    std::cout << "PASS: independent source/sink drift, fractional core rates and bounded queue latency\n";
}

static void lifecycle_tests() {
    Playback p;
    p.settle(60, .002);
    p.audio.pause(true);
    require(p.audio.queued_ms() == 0, "pause retained queued audio");
    clock_ns += 20 * SDL_NS_PER_SECOND;
    p.audio.begin_frame(60);
    require(p.audio.queued_ms() == 0, "paused controller injected audio");
    p.audio.pause(false);
    require(std::abs(SDL_GetAudioStreamFrequencyRatio(p.audio.stream) - 1) < 1e-6,
            "resume retained the previous session's rate correction");
    p.lowest = 1e9; p.highest = 0; p.short_reads = 0;
    p.settle(60, -.002);
    p.stable();
    auto queued_before = p.audio.queued_ms();
    auto ratio_before = SDL_GetAudioStreamFrequencyRatio(p.audio.stream);
    p.audio.open(48000);
    require(p.audio.queued_ms() == queued_before &&
            SDL_GetAudioStreamFrequencyRatio(p.audio.stream) == ratio_before,
            "unchanged rate discarded queued audio or reset its working correction");
    for (bool resume : {false, true}) {
        auto queued = p.audio.queued_ms();
        auto ratio = SDL_GetAudioStreamFrequencyRatio(p.audio.stream);
        fail_open = !resume; fail_resume = resume;
        bool rejected = false;
        try { p.audio.open(32000); } catch (const std::runtime_error&) { rejected = true; }
        fail_open = fail_resume = false;
        require(rejected && p.audio.rate == 48000 && p.audio.queued_ms() == queued &&
                SDL_GetAudioStreamFrequencyRatio(p.audio.stream) == ratio,
                "failed rate replacement changed live queue or correction");
    }
    p.audio.open(32000);
    require(p.audio.queued_ms() == 0 && SDL_GetAudioStreamFrequencyRatio(p.audio.stream) == 1,
            "rate replacement retained old samples or correction");
    p.audio.begin_frame(60, false);
    require(p.audio.queued_ms() == 0 && SDL_GetAudioStreamFrequencyRatio(p.audio.stream) == 1,
            "uncapped playback primed or adjusted its audio queue");
    std::cout << "PASS: pause/resume, failed replacement preservation, rate changes and uncapped playback\n";
}

static void burst_and_stall_tests() {
    auto old_period = device_period;
    struct Guard { int period; ~Guard() { device_period = period; } } guard{old_period};
    for (int period : {127, 512, 1024}) {
        device_period = period;
        Playback p(32768);
        p.quantized_device = true;
        // Average production and frame intervals are unchanged. Audio arrives
        // in two-frame bursts while the sink consumes whole device periods.
        for (unsigned n = 0; n < 7200; ++n)
            p.frame(60, n % 2 ? 1.002 : -.998, 0, true, (n % 2 ? 1.06 : .94) / 60);
        p.stable();
    }
    Playback p;
    p.settle(60, 0, 0, 40);
    auto primed = p.audio.primed_frames;
    // Grossly missing audio cannot be repaired by a tiny drift correction.
    p.settle(60, -.03, 0, 60);
    require(p.short_reads > 0 && p.audio.primed_frames == primed,
            "sustained underproduction was hidden by manufactured silence");
    p.elapsed = 0; p.short_reads = 0; p.lowest = 1e9; p.highest = 0;
    p.settle(60);
    p.stable();
    p.frame(60, 0, 0, true, 2); // debugger/system stall drains the device
    p.elapsed = 0; p.short_reads = 0; p.lowest = 1e9; p.highest = 0;
    p.settle(60);
    p.stable();
    require(p.audio.primed_frames == primed, "stall recovery repeatedly padded playback");
    std::cout << "PASS: bursty batches, frame jitter, device periods, underproduction and long-stall recovery\n";
}

static void failure_tests() {
    Playback p;
    fail_put = true;
    bool failed = false;
    try { p.audio.begin_frame(60); } catch (const std::runtime_error&) { failed = true; }
    fail_put = false;
    require(failed && p.audio.queued_ms() == 0, "failed priming queued/published partial audio");
    p.settle(60, .002);
    p.stable();
    // A large queue error guarantees there is a new correction to apply.
    p.samples.assign(2400 * 2, 0);
    require(p.audio.push(p.samples.data(), 2400) == 2400, "stage high-queue rate failure");
    auto queued = p.audio.queued_ms();
    auto ratio = SDL_GetAudioStreamFrequencyRatio(p.audio.stream);
    clock_ns += SDL_NS_PER_SECOND;
    fail_ratio = true;
    failed = false;
    try { p.audio.begin_frame(60); } catch (const std::runtime_error&) { failed = true; }
    fail_ratio = false;
    require(failed && p.audio.queued_ms() == queued &&
            SDL_GetAudioStreamFrequencyRatio(p.audio.stream) == ratio,
            "failed correction altered queued audio or playback rate without reporting failure");
    p.elapsed = 0; p.short_reads = 0; p.lowest = 1e9; p.highest = 0;
    p.settle(60);
    p.stable();
    p.audio.begin_frame(60, false);
    require(SDL_GetAudioStreamFrequencyRatio(p.audio.stream) == 1,
            "switching to uncapped playback retained a correction");
    std::cout << "PASS: failed queue priming/rate changes preserve playback and recover on retry\n";
}

int main() {
    try {
        test::Environment environment;
        require(SDL_Init(SDL_INIT_AUDIO), SDL_GetError());
        struct Guard { ~Guard() { SDL_Quit(); } } guard;
        drift_tests();
        lifecycle_tests();
        burst_and_stall_tests();
        failure_tests();
    } catch (const std::exception& error) {
        std::cerr << "Audio test: " << error.what() << '\n'; return 1;
    }
}
