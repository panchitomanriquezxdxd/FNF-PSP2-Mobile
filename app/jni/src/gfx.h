// Capa grafica minima sobre SDL_Renderer: texturas, atlas Sparrow, fuente bitmap.
#pragma once
#include <SDL.h>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

constexpr int GW = 1280;  // resolucion logica del juego
constexpr int GH = 720;
extern SDL_Renderer* gR;

std::vector<uint8_t> readFile(const std::string& path);
bool fileExists(const std::string& path);

struct Tex {
    SDL_Texture* t = nullptr;
    int w = 0, h = 0;
    std::vector<uint8_t> rgba;  // solo si keepPixels
};
Tex* getTex(const std::string& path, bool keepPixels = false);  // cacheado; nullptr si falta

void drawTex(Tex* t, const SDL_Rect* src, float x, float y, float w, float h, float alpha = 1.f,
             bool flipX = false, bool flipY = false, double rot = 0, Uint8 cr = 255, Uint8 cg = 255,
             Uint8 cb = 255);
void fillRect(float x, float y, float w, float h, Uint8 r, Uint8 g, Uint8 b, Uint8 a = 255);
void strokeRect(float x, float y, float w, float h, float th, Uint8 r, Uint8 g, Uint8 b, Uint8 a = 255);

// Fuente bitmap (assets/gfx/font.png, ASCII 32..127, celdas de 16x16)
void initFont();
float textWidth(const std::string& s, float scale);
// align: 0 izq, 1 centro, 2 der
void drawText(const std::string& s, float x, float y, float scale, Uint8 r = 255, Uint8 g = 255,
              Uint8 b = 255, float alpha = 1.f, int align = 0, bool shadow = true);

// Atlas Sparrow (XML TextureAtlas)
struct Frame {
    int x = 0, y = 0, w = 0, h = 0;
    int fx = 0, fy = 0, fw = 0, fh = 0;
    int page = 0;
    std::string name;
};
struct Atlas {
    std::vector<Tex*> pages;  // pages[0] = imagen base, pages[n] = base + "_Pn"
    std::vector<Frame> frames;
    bool load(const std::string& xmlPath, const std::string& baseImage, int pageCount);
    // frames cuyo nombre empieza por prefix, ordenados por numero final; indices opcional
    std::vector<const Frame*> anim(const std::string& prefix, const std::vector<int>& indices) const;
};
