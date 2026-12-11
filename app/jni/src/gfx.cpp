#include "gfx.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#include "third_party/stb_image.h"

SDL_Renderer* gR = nullptr;

std::vector<uint8_t> readFile(const std::string& path) {
    std::vector<uint8_t> out;
    SDL_RWops* rw = SDL_RWFromFile(path.c_str(), "rb");
    if (!rw) return out;
    Sint64 sz = SDL_RWsize(rw);
    if (sz > 0) {
        out.resize((size_t)sz);
        size_t got = SDL_RWread(rw, out.data(), 1, (size_t)sz);
        out.resize(got);
    }
    SDL_RWclose(rw);
    return out;
}

bool fileExists(const std::string& path) {
    SDL_RWops* rw = SDL_RWFromFile(path.c_str(), "rb");
    if (!rw) return false;
    SDL_RWclose(rw);
    return true;
}

static std::map<std::string, Tex*> gTexCache;

Tex* getTex(const std::string& path, bool keepPixels) {
    auto it = gTexCache.find(path);
    if (it != gTexCache.end() && (!keepPixels || !it->second->rgba.empty())) return it->second;
    std::vector<uint8_t> data = readFile(path);
    if (data.empty()) {
        SDL_Log("No se pudo leer %s", path.c_str());
        return nullptr;
    }
    int w, h, n;
    uint8_t* px = stbi_load_from_memory(data.data(), (int)data.size(), &w, &h, &n, 4);
    if (!px) {
        SDL_Log("PNG invalido %s", path.c_str());
        return nullptr;
    }
    Tex* t = (it != gTexCache.end()) ? it->second : new Tex();
    if (!t->t) {
        // premultiplicar no hace falta: SDL usa blend alpha estandar
        SDL_Texture* tx = SDL_CreateTexture(gR, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_STATIC, w, h);
        if (!tx) {
            stbi_image_free(px);
            SDL_Log("CreateTexture fallo: %s", SDL_GetError());
            delete t;
            return nullptr;
        }
        SDL_UpdateTexture(tx, nullptr, px, w * 4);
        SDL_SetTextureBlendMode(tx, SDL_BLENDMODE_BLEND);
        t->t = tx;
        t->w = w;
        t->h = h;
    }
    if (keepPixels) t->rgba.assign(px, px + (size_t)w * h * 4);
    stbi_image_free(px);
    gTexCache[path] = t;
    return t;
}

void drawTex(Tex* t, const SDL_Rect* src, float x, float y, float w, float h, float alpha, bool flipX,
             bool flipY, double rot, Uint8 cr, Uint8 cg, Uint8 cb) {
    if (!t || !t->t) return;
    if (alpha <= 0.f) return;
    if (alpha > 1.f) alpha = 1.f;
    SDL_SetTextureAlphaMod(t->t, (Uint8)(alpha * 255.f));
    SDL_SetTextureColorMod(t->t, cr, cg, cb);
    SDL_FRect dst{x, y, w, h};
    int fl = (flipX ? SDL_FLIP_HORIZONTAL : 0) | (flipY ? SDL_FLIP_VERTICAL : 0);
    SDL_RenderCopyExF(gR, t->t, src, &dst, rot, nullptr, (SDL_RendererFlip)fl);
}

void fillRect(float x, float y, float w, float h, Uint8 r, Uint8 g, Uint8 b, Uint8 a) {
    SDL_SetRenderDrawBlendMode(gR, a == 255 ? SDL_BLENDMODE_NONE : SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(gR, r, g, b, a);
    SDL_FRect rc{x, y, w, h};
    SDL_RenderFillRectF(gR, &rc);
}

void strokeRect(float x, float y, float w, float h, float th, Uint8 r, Uint8 g, Uint8 b, Uint8 a) {
    fillRect(x, y, w, th, r, g, b, a);
    fillRect(x, y + h - th, w, th, r, g, b, a);
    fillRect(x, y + th, th, h - 2 * th, r, g, b, a);
    fillRect(x + w - th, y + th, th, h - 2 * th, r, g, b, a);
}

// ---------------- Fuente ----------------
static Tex* gFont = nullptr;
static int gGlyphX0[128], gGlyphW[128];

void initFont() {
    gFont = getTex("assets/gfx/font.png", true);
    for (int c = 0; c < 128; c++) {
        gGlyphX0[c] = 0;
        gGlyphW[c] = 6;
    }
    if (!gFont) return;
    for (int c = 33; c < 127; c++) {
        int idx = c - 32, cx = (idx % 16) * 16, cy = (idx / 16) * 16;
        int minx = 99, maxx = -1;
        for (int yy = 0; yy < 16; yy++)
            for (int xx = 0; xx < 16; xx++) {
                int px = cx + xx, py = cy + yy;
                if (px >= gFont->w || py >= gFont->h) continue;
                if (gFont->rgba[((size_t)py * gFont->w + px) * 4 + 3] > 20) {
                    minx = std::min(minx, xx);
                    maxx = std::max(maxx, xx);
                }
            }
        if (maxx >= 0) {
            gGlyphX0[c] = minx;
            gGlyphW[c] = maxx - minx + 1;
        }
    }
}

float textWidth(const std::string& s, float scale) {
    float w = 0;
    for (unsigned char c : s) {
        if (c >= 128) c = '?';
        w += (c == ' ' ? 7.f : gGlyphW[c] + 1.f) * scale;
    }
    return w;
}

void drawText(const std::string& s, float x, float y, float scale, Uint8 r, Uint8 g, Uint8 b, float alpha,
              int align, bool shadow) {
    if (!gFont) return;
    float w = textWidth(s, scale);
    if (align == 1) x -= w / 2;
    else if (align == 2) x -= w;
    for (int pass = shadow ? 0 : 1; pass < 2; pass++) {
        float cx = x;
        for (unsigned char c : s) {
            if (c >= 128 || c < 32) c = '?';
            if (c == ' ') {
                cx += 7.f * scale;
                continue;
            }
            int idx = c - 32;
            SDL_Rect src{(idx % 16) * 16 + gGlyphX0[c], (idx / 16) * 16, gGlyphW[c], 16};
            if (pass == 0)
                drawTex(gFont, &src, cx + scale * 1.5f, y + scale * 1.5f, gGlyphW[c] * scale, 16 * scale,
                        alpha * 0.8f, false, false, 0, 0, 0, 0);
            else
                drawTex(gFont, &src, cx, y, gGlyphW[c] * scale, 16 * scale, alpha, false, false, 0, r, g, b);
            cx += (gGlyphW[c] + 1.f) * scale;
        }
    }
}

// ---------------- Atlas Sparrow ----------------
static bool xmlAttr(const std::string& tag, const char* key, std::string& out) {
    std::string pat = std::string(" ") + key + "=\"";
    size_t p = tag.find(pat);
    if (p == std::string::npos) return false;
    p += pat.size();
    size_t e = tag.find('"', p);
    if (e == std::string::npos) return false;
    out = tag.substr(p, e - p);
    return true;
}
static int xmlInt(const std::string& tag, const char* key, int def = 0) {
    std::string v;
    if (!xmlAttr(tag, key, v)) return def;
    return atoi(v.c_str());
}

bool Atlas::load(const std::string& xmlPath, const std::string& baseImage, int pageCount) {
    std::vector<uint8_t> d = readFile(xmlPath);
    if (d.empty()) {
        SDL_Log("Atlas no encontrado: %s", xmlPath.c_str());
        return false;
    }
    std::string xml((const char*)d.data(), d.size());
    size_t pos = 0;
    while ((pos = xml.find("<SubTexture", pos)) != std::string::npos) {
        size_t end = xml.find('>', pos);
        if (end == std::string::npos) break;
        std::string tag = xml.substr(pos, end - pos);
        pos = end;
        Frame f;
        xmlAttr(tag, "name", f.name);
        f.x = xmlInt(tag, "x");
        f.y = xmlInt(tag, "y");
        f.w = xmlInt(tag, "width");
        f.h = xmlInt(tag, "height");
        f.fx = xmlInt(tag, "frameX");
        f.fy = xmlInt(tag, "frameY");
        f.fw = xmlInt(tag, "frameWidth", f.w);
        f.fh = xmlInt(tag, "frameHeight", f.h);
        f.page = xmlInt(tag, "page", 0);
        if (f.fw <= 0) f.fw = f.w;
        if (f.fh <= 0) f.fh = f.h;
        frames.push_back(f);
    }
    // paginas: base.png, base_P1.png ... (las extensiones/mayusculas vienen del ISO en minuscula)
    std::string stem = baseImage;
    size_t dot = stem.rfind('.');
    std::string ext = dot == std::string::npos ? ".png" : stem.substr(dot);
    if (dot != std::string::npos) stem = stem.substr(0, dot);
    pages.assign(std::max(1, pageCount), nullptr);
    pages[0] = getTex(stem + ext);
    for (int i = 1; i < pageCount; i++) pages[i] = getTex(stem + "_p" + std::to_string(i) + ext);
    return pages[0] != nullptr;
}

static void splitNum(const std::string& s, std::string& base, int& num) {
    size_t e = s.size();
    while (e > 0 && isdigit((unsigned char)s[e - 1])) e--;
    base = s.substr(0, e);
    num = e < s.size() ? atoi(s.c_str() + e) : 0;
}

std::vector<const Frame*> Atlas::anim(const std::string& prefix, const std::vector<int>& indices) const {
    auto collect = [&](bool ci) {
        std::vector<const Frame*> v;
        auto low = [](std::string s) {
            for (auto& c : s) c = (char)tolower((unsigned char)c);
            return s;
        };
        std::string pf = ci ? low(prefix) : prefix;
        for (const Frame& f : frames) {
            const std::string& n = ci ? low(f.name) : f.name;
            if (n.compare(0, pf.size(), pf) == 0) v.push_back(&f);
        }
        return v;
    };
    std::vector<const Frame*> v = collect(false);
    if (v.empty()) v = collect(true);
    std::stable_sort(v.begin(), v.end(), [](const Frame* a, const Frame* b) {
        std::string ba, bb;
        int na, nb;
        splitNum(a->name, ba, na);
        splitNum(b->name, bb, nb);
        if (ba != bb) return ba < bb;
        return na < nb;
    });
    if (indices.empty()) return v;
    std::vector<const Frame*> out;
    for (int i : indices)
        if (i >= 0 && i < (int)v.size()) out.push_back(v[i]);
    return out;
}
