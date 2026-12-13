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

// sonidos controlables (los que crean los scripts). id > 0; 0 = no se pudo.
int audioSoundPlay(Pcm* p, float vol, bool loop);
void audioSoundStop(int id);
void audioSoundStopAll();
void audioSoundPause(int id, bool pause);
void audioSoundPauseAll(bool pause);  // pausa de la partida (independiente de la pausa de cada sonido)
bool audioSoundAlive(int id);
void audioSoundSetVolume(int id, float v);
float audioSoundGetVolume(int id);
void audioSoundSetTime(int id, double ms);
double audioSoundGetTime(int id);
void audioSoundFade(int id, double seconds, float from, float to);
void audioSoundSetPitch(int id, float rate);  // 1 = normal
float audioSoundGetPitch(int id);
// volumen de la cancion (musicFadeIn/Out); vuelve a 1 al empezar cada cancion
void audioSongSetVolume(float v);
float audioSongVolume();
void audioSongFade(double seconds, float from, float to);
