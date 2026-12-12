#include "character.h"

#include <algorithm>

#include "mods.h"
#include "third_party/json.hpp"

using nlohmann::json;

static std::string lower(std::string s) {
    for (auto& c : s) c = (char)tolower((unsigned char)c);
    return s;
}

// Localiza el json del personaje (mods primero) y su atlas. Devuelve false si no existe.
static bool locateChar(const std::string& name, std::string& jsonPath, std::string& xmlPath, std::string& pngPath,
                       json& j, bool& fromMod) {
    fromMod = false;
    std::string mp = modFind("characters/" + name + ".json");
    jsonPath = mp.empty() ? "assets/characters/" + name + ".json" : mp;
    std::vector<uint8_t> d = readFile(jsonPath);
    if (d.empty()) return false;
    j = json::parse(d.begin(), d.end(), nullptr, false);
    if (j.is_discarded() || !j.is_object()) return false;
    std::string image = j.value("image", std::string());
    if (!mp.empty()) {
        fromMod = true;
        xmlPath = modFind("images/" + image + ".xml");
        pngPath = modFind("images/" + image + ".png");
        return !xmlPath.empty() && !pngPath.empty();
    }
    image = lower(image);
    xmlPath = "assets/" + image + ".xml";
    pngPath = "assets/" + image + ".png";
    return true;
}

std::string Character::peekIcon(const std::string& name) {
    std::string mp = modFind("characters/" + name + ".json");
    std::vector<uint8_t> d = readFile(mp.empty() ? "assets/characters/" + name + ".json" : mp);
    if (d.empty()) return name;
    json j = json::parse(d.begin(), d.end(), nullptr, false);
    if (!j.is_object() || !j.contains("healthicon") || !j["healthicon"].is_string()) return name;
    return j["healthicon"].get<std::string>();
}

// un json de mod con tipos equivocados no debe tumbar la cancion: se usa el personaje por defecto
bool Character::load(const std::string& name, bool player) {
    try {
        return loadUnsafe(name, player);
    } catch (const std::exception& e) {
        SDL_Log("Personaje invalido %s: %s", name.c_str(), e.what());
        ok = false;
        return false;
    }
}

bool Character::loadUnsafe(const std::string& name, bool player) {
    isPlayer = player;
    std::string jsonPath, xmlPath, pngPath;
    json j;
    bool fromMod = false;
    if (!locateChar(name, jsonPath, xmlPath, pngPath, j, fromMod)) {
        SDL_Log("Personaje no encontrado o incompleto: %s", name.c_str());
        return false;
    }
    int pages = j.value("atlas_pages", 1);
    if (fromMod) pages = 1;
    if (!atlas.load(xmlPath, pngPath, pages)) return false;
    float as = j.value("atlas_scale", 1.0f);
    if (as <= 0.f) as = 1.f;
    scale = (1.f / as) * j.value("scale", 1.0f);
    flipX = j.value("flip_x", false);
    if (isPlayer) flipX = !flipX;
    singDur = j.value("sing_duration", 4.0f);
    icon = j.value("healthicon", std::string("bf"));
    if (j.contains("healthbar_colors") && j["healthbar_colors"].size() >= 3)
        color = SDL_Color{(Uint8)j["healthbar_colors"][0].get<int>(), (Uint8)j["healthbar_colors"][1].get<int>(),
                          (Uint8)j["healthbar_colors"][2].get<int>(), 255};
    auto pair = [&](const char* k, float& x, float& y) {
        if (j.contains(k) && j[k].is_array() && j[k].size() >= 2) x = j[k][0].get<float>(), y = j[k][1].get<float>();
    };
    pair("position", posX, posY);
    pair("camera_position", camX, camY);
    for (auto& a : j["animations"]) {
        Anim an;
        std::string aname = a.value("anim", std::string());
        std::vector<int> idx;
        if (a.contains("indices")) for (auto& i : a["indices"]) idx.push_back(i.get<int>());
        an.frames = atlas.anim(a.value("name", std::string()), idx);
        an.fps = std::max(1, a.value("fps", 24));
        an.loop = a.value("loop", false);
        if (a.contains("offsets") && a["offsets"].size() >= 2) {
            an.ox = a["offsets"][0].get<float>();
            an.oy = a["offsets"][1].get<float>();
        }
        if (an.frames.empty()) {
            SDL_Log("Anim sin frames: %s/%s", name.c_str(), aname.c_str());
            continue;
        }
        anims[aname] = an;
    }
    // intercambiar izquierda/derecha de un jugador que no es bf (como el motor original)
    if (isPlayer && name.compare(0, 2, "bf") != 0) {
        for (const char* suf : {"", "miss"}) {
            auto l = anims.find(std::string("singLEFT") + suf), r = anims.find(std::string("singRIGHT") + suf);
            if (l != anims.end() && r != anims.end()) std::swap(l->second, r->second);
        }
    }
    hasDanceLR = has("danceLeft") && has("danceRight");
    const char* ref = has("idle") ? "idle" : (hasDanceLR ? "danceLeft" : (anims.empty() ? "" : anims.begin()->first.c_str()));
    if (*ref) {
        const Frame* f = anims[ref].frames[0];
        refW = f->fw * scale;
        refH = f->fh * scale;
    }
    ok = !anims.empty();
    dance();
    return ok;
}

void Character::play(const std::string& n, bool force) {
    auto it = anims.find(n);
    if (it == anims.end()) return;
    if (!force && cur == n && !finished) return;
    cur = n;
    t = 0.f;
    finished = false;
    if (singing()) holdTimer = 0.f;
}

void Character::playSpecial(const std::string& n, float seconds) {
    if (!has(n)) return;
    play(n);
    special = seconds > 0 ? seconds : animLength(n);
}

float Character::animLength(const std::string& n) const {
    auto it = anims.find(n);
    if (it == anims.end()) return 0.f;
    return (float)it->second.frames.size() / it->second.fps;
}

void Character::update(float dt) {
    if (special > 0 && (special -= dt) <= 0) {
        special = 0;
        dance();
    }
    auto it = anims.find(cur);
    if (it == anims.end()) return;
    t += dt;
    const Anim& a = it->second;
    if (!a.loop && (int)(t * a.fps) >= (int)a.frames.size()) finished = true;
    if (singing()) holdTimer += dt;
}

void Character::dance() {
    if (hasDanceLR) {
        play(danceLeftNext ? "danceLeft" : "danceRight");
        danceLeftNext = !danceLeftNext;
    } else if (has("idle")) {
        play("idle");
    }
}

void Character::draw(float zoom) const {
    auto it = anims.find(cur);
    if (it == anims.end()) return;
    const Anim& a = it->second;
    int n = (int)a.frames.size();
    int fi = (int)(t * a.fps);
    if (a.loop) fi %= n;
    else fi = std::min(fi, n - 1);
    const Frame* f = a.frames[fi];
    Tex* tex = (f->page >= 0 && f->page < (int)atlas.pages.size()) ? atlas.pages[f->page] : nullptr;
    if (!tex) tex = atlas.pages[0];
    float originX = ax - refW / 2 - a.ox;
    float originY = ay - refH - a.oy;
    float lx = flipX ? (f->fw + f->fx - f->w) : -f->fx;
    float ly = -f->fy;
    float dx = originX + lx * scale, dy = originY + ly * scale;
    float dw = f->w * scale, dh = f->h * scale;
    float X = (dx - GW / 2.f) * zoom + GW / 2.f, Y = (dy - GH / 2.f) * zoom + GH / 2.f;
    SDL_Rect src{f->x, f->y, f->w, f->h};
    drawTex(tex, &src, X, Y, dw * zoom, dh * zoom, alpha, flipX, false, angle, tintR, tintG, tintB);
}
