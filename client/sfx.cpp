// TTT2 Client - menu sounds: synthesised at start-up, mixed on SDL's audio thread.
#include "sfx.h"
#include "res/eiiii.h"
#include <SDL3/SDL.h>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <algorithm>
#include <mutex>
#include <vector>

namespace sfx {
namespace {
constexpr int kRate = 48000;
constexpr float kPi = 3.14159265f;
std::vector<float> g_bank[KIND_COUNT];
struct Voice { int kind; size_t pos; float gain; };
std::vector<Voice> g_voices;
std::mutex g_lock;
std::atomic<float> g_volume{ 0.6f };
SDL_AudioStream* g_stream = nullptr;
uint32_t g_seed = 0x1234567u;

float Noise()
{
    g_seed = g_seed * 1664525u + 1013904223u;
    return float(int32_t(g_seed)) / 2147483648.f;
}
std::vector<float> Make(float seconds) { return std::vector<float>(size_t(seconds * kRate), 0.f); }

// a falling pitch sweep with an exponential decay
void Sweep(std::vector<float>& b, float f0, float f1, float decay, float amp, float start = 0)
{
    float ph = 0;
    const size_t s0 = size_t(start * kRate);
    for (size_t i = s0; i < b.size(); ++i) {
        const float t = float(i - s0) / kRate, len = float(b.size() - s0) / kRate;
        const float f = f1 + (f0 - f1) * std::exp(-t * 6.f / len);
        ph += 2 * kPi * f / kRate;
        b[i] += std::sin(ph) * amp * std::exp(-t / decay);
    }
}
// band-limited noise (two one-pole filters) under an envelope
template <class Env> void Hiss(std::vector<float>& b, float lowCut, float highCut, float amp, Env env)
{
    float lp = 0, hp = 0, prev = 0;
    const float al = 1 - std::exp(-2 * kPi * highCut / kRate), ah = std::exp(-2 * kPi * lowCut / kRate);
    for (size_t i = 0; i < b.size(); ++i) {
        const float t = float(i) / kRate;
        lp += al * (Noise() - lp);
        hp = ah * (hp + lp - prev);
        prev = lp;
        b[i] += hp * amp * env(t);
    }
}
// a short metallic ring: inharmonic partials
void Ring(std::vector<float>& b, float base, float decay, float amp, float start = 0)
{
    static const float ratio[] = { 1.f, 1.51f, 2.38f, 3.17f };
    const size_t s0 = size_t(start * kRate);
    for (size_t i = s0; i < b.size(); ++i) {
        const float t = float(i - s0) / kRate;
        float v = 0;
        for (int k = 0; k < 4; ++k) v += std::sin(2 * kPi * base * ratio[k] * t) / float(k + 1);
        b[i] += v * amp * std::exp(-t / decay);
    }
}
void Finish(std::vector<float>& b)
{
    const size_t fade = std::min<size_t>(b.size(), 240);
    for (size_t i = 0; i < fade; ++i) b[b.size() - 1 - i] *= float(i) / float(fade);
    for (float& v : b) v = std::tanh(v * 1.2f);   // a little grit
}

void Build()
{
    { auto b = Make(0.06f); Sweep(b, 3200, 2100, 0.012f, 0.22f); Hiss(b, 3000, 9000, 0.25f, [](float t) { return std::exp(-t / 0.008f); }); Finish(b); g_bank[HOVER] = b; }
    {
        auto b = Make(0.34f);
        Sweep(b, 190, 48, 0.07f, 0.9f);                       // the hit
        Ring(b, 820, 0.09f, 0.22f);                           // the blade
        Hiss(b, 900, 7000, 0.7f, [](float t) { return std::exp(-t / 0.05f); });
        Finish(b);
        g_bank[SELECT] = b;
    }
    { auto b = Make(0.18f); Sweep(b, 700, 260, 0.05f, 0.45f); Hiss(b, 500, 3000, 0.3f, [](float t) { return std::exp(-t / 0.03f); }); Finish(b); g_bank[BACK] = b; }
    {
        auto b = Make(0.36f);                                  // a swish: noise rising then falling
        Hiss(b, 1200, 8000, 0.9f, [](float t) { const float x = t / 0.36f; return std::sin(kPi * std::pow(x, 0.6f)) * (1 - x); });
        Sweep(b, 120, 60, 0.06f, 0.4f, 0.05f);
        Finish(b);
        g_bank[PAGE] = b;
    }
    {
        auto b = Make(0.9f);                                   // match found: two heavy hits and a ring
        Sweep(b, 220, 50, 0.12f, 0.9f);
        Sweep(b, 260, 55, 0.18f, 0.9f, 0.16f);
        Ring(b, 660, 0.35f, 0.25f, 0.16f);
        Ring(b, 990, 0.3f, 0.15f, 0.16f);
        Hiss(b, 800, 6000, 0.5f, [](float t) { return std::exp(-t / 0.08f) + 0.8f * std::exp(-std::max(0.f, t - 0.16f) / 0.1f) * (t > 0.16f); });
        Finish(b);
        g_bank[ALERT] = b;
    }
    {
        std::vector<float> b(kEiiiiCount);
        for (size_t i = 0; i < kEiiiiCount; ++i) b[i] = float(kEiiii[i]) / 32768.f;
        g_bank[EIIII] = b;
    }
}

void SDLCALL Mix(void*, SDL_AudioStream* stream, int additional, int)
{
    const int n = additional / int(sizeof(float));
    if (n <= 0) return;
    std::vector<float> out(size_t(n), 0.f);
    {
        std::lock_guard<std::mutex> l(g_lock);
        const float vol = g_volume.load();
        for (auto& v : g_voices) {
            const auto& b = g_bank[v.kind];
            for (int i = 0; i < n && v.pos < b.size(); ++i) out[size_t(i)] += b[v.pos++] * (v.gain >= 0 ? v.gain : vol);
        }
        for (size_t i = 0; i < g_voices.size();)
            if (g_voices[i].pos >= g_bank[g_voices[i].kind].size()) g_voices.erase(g_voices.begin() + long(i));
            else ++i;
    }
    for (float& v : out) v = std::clamp(v, -1.f, 1.f);
    SDL_PutAudioStreamData(stream, out.data(), n * int(sizeof(float)));
}
} // namespace

void Init()
{
    if (g_stream) return;
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) return;
    Build();
    SDL_AudioSpec spec{ SDL_AUDIO_F32, 1, kRate };
    g_stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, Mix, nullptr);
    if (g_stream) SDL_ResumeAudioStreamDevice(g_stream);
}
void Shutdown()
{
    if (g_stream) SDL_DestroyAudioStream(g_stream);
    g_stream = nullptr;
}
void Play(Kind k)
{
    if (!g_stream || g_volume.load() <= 0.f) return;
    std::lock_guard<std::mutex> l(g_lock);
    if (g_voices.size() > 8) g_voices.erase(g_voices.begin());
    g_voices.push_back({ int(k), 0, -1.f });
}
void PlayMatchFound(const std::string& which)
{
    if (!g_stream) return;
    const int k = which == "eiiii" ? EIIII : which == "custom" && !g_bank[CUSTOM].empty() ? CUSTOM : ALERT;
    std::lock_guard<std::mutex> l(g_lock);
    g_voices.push_back({ k, 0, 0.9f });
}
bool LoadCustom(const std::string& wavPath, std::string& error)
{
    SDL_AudioSpec spec;
    Uint8* data = nullptr;
    Uint32 len = 0;
    if (!SDL_LoadWAV(wavPath.c_str(), &spec, &data, &len)) { error = SDL_GetError(); return false; }
    const SDL_AudioSpec want{ SDL_AUDIO_F32, 1, kRate };
    Uint8* conv = nullptr;
    int convLen = 0;
    const bool ok = SDL_ConvertAudioSamples(&spec, data, int(len), &want, &conv, &convLen);
    SDL_free(data);
    if (!ok) { error = SDL_GetError(); return false; }
    size_t count = size_t(convLen) / sizeof(float);
    count = std::min<size_t>(count, size_t(kRate) * 8);   // at most 8 seconds
    std::vector<float> b(reinterpret_cast<float*>(conv), reinterpret_cast<float*>(conv) + count);
    SDL_free(conv);
    if (b.empty()) { error = "the file has no sound in it"; return false; }
    std::lock_guard<std::mutex> l(g_lock);
    g_voices.erase(std::remove_if(g_voices.begin(), g_voices.end(), [](const Voice& v) { return v.kind == CUSTOM; }), g_voices.end());
    g_bank[CUSTOM] = std::move(b);
    return true;
}
void SetVolume(float v) { g_volume = std::clamp(v, 0.f, 1.f); }
} // namespace sfx
