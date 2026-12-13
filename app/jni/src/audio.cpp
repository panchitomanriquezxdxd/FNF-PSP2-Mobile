#include "audio.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "gfx.h"

extern "C" int stb_vorbis_decode_memory(const unsigned char* mem, int len, int* channels, int* sample_rate,
                                        short** output);

static SDL_AudioDeviceID gDev = 0;
static int gRate = 44100;
static int gBufFrames = 1024;

struct SfxVoice {
    Pcm* p;
    double pos;
    float vol;
    int id = 0;  // 0 = efecto corto del juego
    bool loop = false, paused = false;
    float fadeFrom = 0, fadeTo = 0;
    size_t fadeLen = 0, fadePos = 0;
    float rate = 1.f;
};
static float gSongVol = 1.f, gSongFrom = 1.f, gSongTo = 1.f;
static size_t gSongFadeLen = 0, gSongFadePos = 0;
static int gNextSoundId = 1;
static bool gSoundsPaused = false;
static Pcm* gInst = nullptr;
static Pcm* gVoices = nullptr;
static bool gPlaying = false;
static bool gPaused = false;
static size_t gCursor = 0;
static float gVoiceVol = 1.f;
static std::vector<SfxVoice> gSfx;
// reloj
static size_t gCbStart = 0;
static Uint64 gCbPerf = 0;
static bool gHaveCb = false;
static double gLastTime = 0;

static void mix(void*, Uint8* stream, int len) {
    int16_t* out = (int16_t*)stream;
    size_t frames = (size_t)len / 4;
    static std::vector<int32_t> acc;
    acc.assign(frames * 2, 0);
    if (gPlaying && !gPaused) {
        gCbStart = gCursor;
        gCbPerf = SDL_GetPerformanceCounter();
        gBufFrames = (int)frames;
        gHaveCb = true;
        if (gSongFadeLen) {
            gSongFadePos += frames;
            float k = std::min(1.f, (float)gSongFadePos / gSongFadeLen);
            gSongVol = gSongFrom + (gSongTo - gSongFrom) * k;
            if (k >= 1.f) gSongFadeLen = 0;
        }
        if (gInst) {
            size_t n = gInst->frames();
            for (size_t i = 0; i < frames && gCursor + i < n; i++) {
                acc[i * 2] += (int32_t)(gInst->s[(gCursor + i) * 2] * gSongVol);
                acc[i * 2 + 1] += (int32_t)(gInst->s[(gCursor + i) * 2 + 1] * gSongVol);
            }
        }
        if (gVoices && gVoiceVol > 0.f) {
            size_t n = gVoices->frames();
            for (size_t i = 0; i < frames && gCursor + i < n; i++) {
                acc[i * 2] += (int32_t)(gVoices->s[(gCursor + i) * 2] * gVoiceVol * gSongVol);
                acc[i * 2 + 1] += (int32_t)(gVoices->s[(gCursor + i) * 2 + 1] * gVoiceVol * gSongVol);
            }
        }
        gCursor += frames;
    }
    for (auto& v : gSfx) {
        size_t n = v.p->frames();
        if (v.paused || (v.id && gSoundsPaused) || n == 0) continue;
        for (size_t i = 0; i < frames; i++, v.pos += v.rate) {
            if (v.pos >= n) {
                if (!v.loop) break;
                v.pos = 0;
            }
            if (v.fadeLen) {
                float k = (float)++v.fadePos / v.fadeLen;
                v.vol = v.fadeFrom + (v.fadeTo - v.fadeFrom) * std::min(1.f, k);
                if (v.fadePos >= v.fadeLen) v.fadeLen = 0;
            }
            size_t at = (size_t)v.pos;
            acc[i * 2] += (int32_t)(v.p->s[at * 2] * v.vol);
            acc[i * 2 + 1] += (int32_t)(v.p->s[at * 2 + 1] * v.vol);
        }
    }
    gSfx.erase(std::remove_if(gSfx.begin(), gSfx.end(), [](const SfxVoice& v) { return (!v.loop && v.pos >= v.p->frames()) || v.p->frames() == 0; }),
               gSfx.end());
    for (size_t i = 0; i < frames * 2; i++) out[i] = (int16_t)std::max(-32768, std::min(32767, acc[i]));
}

bool audioInit() {
    SDL_AudioSpec want, have;
    SDL_zero(want);
    want.freq = 44100;
    want.format = AUDIO_S16SYS;
    want.channels = 2;
    want.samples = 1024;
    want.callback = mix;
    gDev = SDL_OpenAudioDevice(nullptr, 0, &want, &have, 0);
    if (!gDev) {
        SDL_Log("Audio no disponible: %s", SDL_GetError());
        return false;
    }
    gRate = have.freq;
    gBufFrames = have.samples;
    SDL_PauseAudioDevice(gDev, 0);
    return true;
}

void audioShutdown() {
    if (gDev) SDL_CloseAudioDevice(gDev);
    gDev = 0;
}
bool audioOk() { return gDev != 0; }

static void resampleStereo(const std::vector<int16_t>& in, int inRate, std::vector<int16_t>& out) {
    if (inRate == gRate) {
        out = in;
        return;
    }
    size_t inF = in.size() / 2;
    size_t outF = (size_t)((double)inF * gRate / inRate);
    out.resize(outF * 2);
    double step = (double)inRate / gRate;
    for (size_t i = 0; i < outF; i++) {
        double p = i * step;
        size_t a = (size_t)p;
        double f = p - a;
        size_t b = std::min(a + 1, inF - 1);
        for (int c = 0; c < 2; c++)
            out[i * 2 + c] = (int16_t)(in[a * 2 + c] * (1.0 - f) + in[b * 2 + c] * f);
    }
}

Pcm* audioLoadOgg(const std::string& path) {
    std::vector<uint8_t> d = readFile(path);
    if (d.empty()) return nullptr;
    int ch = 0, rate = 0;
    short* pcm = nullptr;
    int n = stb_vorbis_decode_memory(d.data(), (int)d.size(), &ch, &rate, &pcm);
    if (n <= 0 || !pcm) {
        SDL_Log("OGG invalido: %s", path.c_str());
        return nullptr;
    }
    std::vector<int16_t> st((size_t)n * 2);
    for (int i = 0; i < n; i++) {
        st[(size_t)i * 2] = pcm[(size_t)i * ch];
        st[(size_t)i * 2 + 1] = pcm[(size_t)i * ch + (ch > 1 ? 1 : 0)];
    }
    free(pcm);
    Pcm* p = new Pcm();
    resampleStereo(st, rate, p->s);
    return p;
}

Pcm* audioLoadWav(const std::string& path) {
    std::vector<uint8_t> d = readFile(path);
    if (d.empty()) return nullptr;
    SDL_AudioSpec spec;
    Uint8* buf = nullptr;
    Uint32 len = 0;
    SDL_RWops* rw = SDL_RWFromConstMem(d.data(), (int)d.size());
    if (!SDL_LoadWAV_RW(rw, 1, &spec, &buf, &len)) {
        SDL_Log("WAV invalido: %s", path.c_str());
        return nullptr;
    }
    SDL_AudioCVT cvt;
    Pcm* p = nullptr;
    if (SDL_BuildAudioCVT(&cvt, spec.format, spec.channels, spec.freq, AUDIO_S16SYS, 2, gRate) >= 0) {
        cvt.len = (int)len;
        std::vector<uint8_t> tmp((size_t)len * cvt.len_mult);
        memcpy(tmp.data(), buf, len);
        cvt.buf = tmp.data();
        SDL_ConvertAudio(&cvt);
        p = new Pcm();
        p->s.resize((size_t)cvt.len_cvt / 2);
        memcpy(p->s.data(), tmp.data(), (size_t)cvt.len_cvt / 2 * 2);
    }
    SDL_FreeWAV(buf);
    return p;
}

void audioPlaySong(Pcm* inst, Pcm* voices) {
    if (!gDev) return;
    SDL_LockAudioDevice(gDev);
    gInst = inst;
    gVoices = voices;
    gCursor = 0;
    gCbStart = 0;
    gHaveCb = false;
    gPaused = false;
    gPlaying = true;
    gVoiceVol = 1.f;
    gSongVol = 1.f;
    gSongFadeLen = 0;
    gLastTime = 0;
    SDL_UnlockAudioDevice(gDev);
}
void audioStopSong() {
    if (!gDev) return;
    SDL_LockAudioDevice(gDev);
    gPlaying = false;
    gInst = gVoices = nullptr;
    SDL_UnlockAudioDevice(gDev);
}
void audioPauseSong(bool pause) {
    if (!gDev) return;
    SDL_LockAudioDevice(gDev);
    gPaused = pause;
    if (!pause) gHaveCb = false;
    SDL_UnlockAudioDevice(gDev);
}
void audioSetVoiceVolume(float v) { gVoiceVol = v; }
void audioSongSetVolume(float v) {
    if (gDev) SDL_LockAudioDevice(gDev);
    gSongVol = std::max(0.f, std::min(1.f, v));
    gSongFadeLen = 0;
    if (gDev) SDL_UnlockAudioDevice(gDev);
}
float audioSongVolume() { return gSongVol; }
void audioSongFade(double seconds, float from, float to) {
    if (!gDev) return;
    SDL_LockAudioDevice(gDev);
    gSongVol = gSongFrom = from;
    gSongTo = to;
    gSongFadePos = 0;
    gSongFadeLen = std::max<size_t>(1, (size_t)(std::max(0.0, std::min(600.0, seconds)) * gRate));
    SDL_UnlockAudioDevice(gDev);
}
bool audioSongFinished() {
    if (!gDev || !gPlaying) return false;
    SDL_LockAudioDevice(gDev);
    bool f = gInst && gCursor >= gInst->frames() + (size_t)gRate / 2;
    SDL_UnlockAudioDevice(gDev);
    return f;
}

double audioSongTimeMs() {
    if (!gDev) return 0;
    SDL_LockAudioDevice(gDev);
    double t;
    if (!gHaveCb) {
        t = gCursor > (size_t)gBufFrames ? (gCursor - gBufFrames) * 1000.0 / gRate : 0.0;
    } else {
        double since = (double)(SDL_GetPerformanceCounter() - gCbPerf) / (double)SDL_GetPerformanceFrequency();
        since = std::min(since, 0.08);
        t = ((double)gCbStart + since * gRate - gBufFrames) * 1000.0 / gRate;
    }
    SDL_UnlockAudioDevice(gDev);
    if (t < gLastTime) t = gLastTime;  // monotono
    gLastTime = t;
    return t;
}

void audioPlaySfx(Pcm* p, float vol) {
    if (!gDev || !p) return;
    SDL_LockAudioDevice(gDev);
    if (gSfx.size() < 24) gSfx.push_back({p, 0, vol});
    SDL_UnlockAudioDevice(gDev);
}

// ---------------- sonidos controlables
static SfxVoice* findSound(int id) {
    for (auto& v : gSfx)
        if (id > 0 && v.id == id) return &v;
    return nullptr;
}
// ejecuta fn sobre la voz con el mezclador bloqueado
template <class F> static void withSound(int id, F fn) {
    if (!gDev) return;
    SDL_LockAudioDevice(gDev);
    if (SfxVoice* v = findSound(id)) fn(*v);
    SDL_UnlockAudioDevice(gDev);
}

int audioSoundPlay(Pcm* p, float vol, bool loop) {
    if (!gDev || !p || p->frames() == 0) return 0;
    int id = 0;
    SDL_LockAudioDevice(gDev);
    if (gSfx.size() < 48) {
        SfxVoice v{p, 0, vol};
        v.id = id = gNextSoundId++;
        v.loop = loop;
        gSfx.push_back(v);
    }
    SDL_UnlockAudioDevice(gDev);
    return id;
}
void audioSoundSetPitch(int id, float rate) {
    withSound(id, [&](SfxVoice& v) { v.rate = std::max(0.05f, std::min(8.f, rate)); });
}
float audioSoundGetPitch(int id) {
    float r = 1;
    withSound(id, [&](SfxVoice& v) { r = v.rate; });
    return r;
}
void audioSoundStop(int id) {
    withSound(id, [](SfxVoice& v) { v.loop = false, v.pos = (double)v.p->frames(), v.id = 0, v.vol = 0; });
}
void audioSoundStopAll() {
    if (!gDev) return;
    SDL_LockAudioDevice(gDev);
    gSfx.erase(std::remove_if(gSfx.begin(), gSfx.end(), [](const SfxVoice& v) { return v.id != 0; }), gSfx.end());
    gSoundsPaused = false;
    SDL_UnlockAudioDevice(gDev);
}
void audioSoundPause(int id, bool pause) {
    withSound(id, [&](SfxVoice& v) { v.paused = pause; });
}
void audioSoundPauseAll(bool pause) {
    if (!gDev) return;
    SDL_LockAudioDevice(gDev);
    gSoundsPaused = pause;
    SDL_UnlockAudioDevice(gDev);
}
bool audioSoundAlive(int id) {
    bool alive = false;
    withSound(id, [&](SfxVoice& v) { alive = v.loop || v.pos < v.p->frames(); });
    return alive;
}
void audioSoundSetVolume(int id, float vol) {
    withSound(id, [&](SfxVoice& v) { v.vol = vol, v.fadeLen = 0; });
}
float audioSoundGetVolume(int id) {
    float r = 0;
    withSound(id, [&](SfxVoice& v) { r = v.vol; });
    return r;
}
void audioSoundSetTime(int id, double ms) {
    withSound(id, [&](SfxVoice& v) { v.pos = std::min((double)v.p->frames(), std::max(0.0, ms) * gRate / 1000.0); });
}
double audioSoundGetTime(int id) {
    double r = 0;
    withSound(id, [&](SfxVoice& v) { r = v.pos * 1000.0 / gRate; });
    return r;
}
void audioSoundFade(int id, double seconds, float from, float to) {
    withSound(id, [&](SfxVoice& v) {
        v.vol = from;
        v.fadeFrom = from, v.fadeTo = to;
        v.fadePos = 0;
        v.fadeLen = std::max<size_t>(1, (size_t)(seconds * gRate));
    });
}
