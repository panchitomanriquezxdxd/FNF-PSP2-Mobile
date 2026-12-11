// Audio: decodifica OGG/WAV a PCM, mezcla pista + voces + SFX y expone un reloj de reproduccion.
#pragma once
#include <SDL.h>
#include <cstdint>
#include <string>
#include <vector>

struct Pcm {
    std::vector<int16_t> s;  // estereo intercalado a la frecuencia del dispositivo
    size_t frames() const { return s.size() / 2; }
};

bool audioInit();
void audioShutdown();
bool audioOk();
Pcm* audioLoadOgg(const std::string& path);   // nullptr si falta
Pcm* audioLoadWav(const std::string& path);   // nullptr si falta
void audioPlaySong(Pcm* inst, Pcm* voices);   // arranca en 0
void audioStopSong();
void audioPauseSong(bool pause);
void audioSetVoiceVolume(float v);
bool audioSongFinished();
double audioSongTimeMs();  // posicion estimada de lo que se esta oyendo ahora
void audioPlaySfx(Pcm* p, float vol = 1.f);
