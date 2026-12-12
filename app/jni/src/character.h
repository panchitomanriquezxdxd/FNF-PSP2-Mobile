#pragma once
#include <map>
#include <string>
#include <vector>

#include "gfx.h"

struct Character {
    struct Anim {
        std::vector<const Frame*> frames;
        int fps = 24;
        bool loop = false;
        float ox = 0, oy = 0;
    };
    Atlas atlas;
    std::map<std::string, Anim> anims;
    float scale = 1.f;
    bool flipX = false;
    std::string cur;
    float t = 0.f;
    bool finished = false;
    float ax = 640, ay = 600;  // ancla: centro-abajo del frame de reposo
    float refW = 100, refH = 100;
    std::string icon = "bf";
    SDL_Color color{255, 0, 0, 255};
    float singDur = 4.f;  // en pasos
    float holdTimer = 0.f;
    bool hasDanceLR = false;
    bool danceLeftNext = true;
    bool isPlayer = false;
    bool ok = false;
    bool visible = true;
    float alpha = 1.f;
    float angle = 0.f;
    Uint8 tintR = 255, tintG = 255, tintB = 255;
    float scrollFactor = 1.f;
    float posX = 0, posY = 0, camX = 0, camY = 0;  // "position" y "camera_position" (Psych)
    float special = 0.f;  // segundos restantes de una animacion especial (hey, etc.)

    bool load(const std::string& name, bool player);
    static std::string peekIcon(const std::string& name);  // healthicon del json (mods primero)
    bool has(const std::string& n) const { return anims.count(n) > 0; }
    void play(const std::string& n, bool force = true);
    void update(float dt);
    void dance();  // idle / danceLeft / danceRight
    void playSpecial(const std::string& n, float seconds);  // no se interrumpe con el baile
    float animLength(const std::string& n) const;
    bool singing() const { return cur.compare(0, 4, "sing") == 0; }
    void draw(float zoom = 1.f) const;

private:
    bool loadUnsafe(const std::string& name, bool player);
};
