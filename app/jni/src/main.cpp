// FNF Mobile - motor para Android/SDL2 que lee los assets del ISO FNF_PS2.
#include <SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <sstream>
#include <unordered_map>

#include "audio.h"
#include "character.h"
#include "gfx.h"
#include "mods.h"
#include "third_party/json.hpp"

using nlohmann::json;

// ------------------------------------------------------------ ajustes
struct Settings {
    int offset = 0;
    bool downscroll = false;
    bool ghost = true;
} gSet;

static std::string settingsPath() {
    char* p = SDL_GetPrefPath("FNF", "FNFMobile");
    std::string s = p ? std::string(p) + "settings.cfg" : "settings.cfg";
    if (p) SDL_free(p);
    return s;
}
static void loadSettings() {
    FILE* f = fopen(settingsPath().c_str(), "r");
    if (!f) return;
    char k[64];
    int v;
    while (fscanf(f, "%63s %d", k, &v) == 2) {
        if (!strcmp(k, "offset")) gSet.offset = std::max(-300, std::min(300, v));
        else if (!strcmp(k, "downscroll")) gSet.downscroll = v != 0;
        else if (!strcmp(k, "ghost")) gSet.ghost = v != 0;
    }
    fclose(f);
}
static void saveSettings() {
    FILE* f = fopen(settingsPath().c_str(), "w");
    if (!f) return;
    fprintf(f, "offset %d\ndownscroll %d\nghost %d\n", gSet.offset, gSet.downscroll, gSet.ghost);
    fclose(f);
}

// ------------------------------------------------------------ entrada
struct Tap {
    bool valid = false;
    float x = 0, y = 0;
} gTap;
static bool gHeadless = false;

static bool hit(float px, float py, float x, float y, float w, float h) {
    return px >= x && px <= x + w && py >= y && py <= y + h;
}
static bool tapIn(float x, float y, float w, float h) { return gTap.valid && hit(gTap.x, gTap.y, x, y, w, h); }

static void toLogical(float nx, float ny, float& lx, float& ly) {
    int ww, wh;
    SDL_GetWindowSize(SDL_RenderGetWindow(gR), &ww, &wh);
    SDL_RenderWindowToLogical(gR, (int)(nx * ww), (int)(ny * wh), &lx, &ly);
}

// boton inmediato: dibuja y devuelve true si se toco
static bool button(const std::string& label, float x, float y, float w, float h, float scale = 2.4f,
                   bool sel = false) {
    fillRect(x, y, w, h, 0, 0, 0, sel ? 200 : 140);
    strokeRect(x, y, w, h, 3, sel ? 255 : 200, sel ? 220 : 200, sel ? 60 : 200, 255);
    drawText(label, x + w / 2, y + (h - 16 * scale) / 2, scale, 255, 255, 255, 1, 1);
    return tapIn(x, y, w, h);
}

// ------------------------------------------------------------ datos
struct SongInfo {
    std::string slug, title, week, p1 = "bf", p2 = "dad", gfName = "gf", stage = "stage", icon;
    std::string mod;  // "" = juego base
    std::map<std::string, std::string> charts;  // easy/normal/hard -> ruta
    std::string inst, voices;
    int bpm = 100;
};
static std::vector<SongInfo> gSongs;
static std::map<std::string, Tex*> gIconCache;

static std::string asciiOnly(const std::string& s) {
    std::string r;
    for (unsigned char c : s)
        if (c >= 32 && c < 127) r += (char)c;
    return r.empty() ? "?" : r;
}
static std::string fitText(std::string s, float maxW, float scale) {
    s = asciiOnly(s);
    if (textWidth(s, scale) <= maxW) return s;
    while (s.size() > 1 && textWidth(s + "..", scale) > maxW) s.pop_back();
    return s + "..";
}

static Tex* findIcon(const std::string& n) {
    auto it = gIconCache.find(n);
    if (it != gIconCache.end()) return it->second;
    Tex* t = nullptr;
    for (std::string c : {"images/icons/icon-" + n + ".png", "images/icons/icon_" + n + ".png", "images/icons/" + n + ".png"}) {
        std::string p = modFind(c);
        if (!p.empty() && (t = getTex(p))) break;
    }
    if (!t) t = getTex("assets/gfx/icons/icon_" + n + ".png");
    gIconCache[n] = t;
    return t;
}

static void fillFromChart(SongInfo& si) {
    try {
        std::string path = si.charts.count("normal") ? si.charts["normal"] : si.charts.begin()->second;
        std::vector<uint8_t> d = readFile(path);
        json j = json::parse(d.begin(), d.end(), nullptr, false);
        if (j.is_discarded() || !j.is_object()) return;
        json& sg = (j.contains("song") && j["song"].is_object()) ? j["song"] : j;
        auto str = [&](const char* k, const std::string& def) {
            return (sg.contains(k) && sg[k].is_string()) ? sg[k].get<std::string>() : def;
        };
        si.p1 = str("player1", "bf");
        si.p2 = str("player2", "dad");
        si.gfName = str("gfVersion", str("player3", "gf"));
        si.stage = str("stage", "stage");
        if (sg.contains("bpm") && sg["bpm"].is_number()) si.bpm = (int)sg["bpm"].get<double>();
    } catch (...) {
    }
}

static void buildSongList() {
    gSongs.clear();
    gIconCache.clear();
    std::vector<uint8_t> d = readFile("songs/songs.txt");
    std::string s(d.begin(), d.end());
    std::istringstream is(s);
    std::string line;
    while (std::getline(is, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        std::vector<std::string> f;
        std::stringstream ls(line);
        std::string c;
        while (std::getline(ls, c, '|')) f.push_back(c);
        if (f.size() < 6) continue;
        SongInfo si;
        si.slug = f[0];
        si.title = f[1];
        si.week = f[2];
        si.bpm = atoi(f[3].c_str());
        si.p2 = f[4];
        si.stage = f[5];
        std::string dir = "songs/" + si.slug + "/";
        for (const char* df : {"easy", "normal", "hard"})
            if (fileExists(dir + df + ".json")) si.charts[df] = dir + df + ".json";
        si.inst = dir + "inst.ogg";
        si.voices = dir + "voices.ogg";
        gSongs.push_back(si);
    }
    for (const ModSong& ms : modsSongs()) {
        SongInfo si;
        si.slug = ms.slug;
        si.title = ms.title;
        si.week = ms.modName;
        si.mod = ms.modName;
        si.icon = ms.icon;
        si.charts = ms.charts;
        si.inst = ms.inst;
        si.voices = ms.voices;
        fillFromChart(si);
        gSongs.push_back(si);
    }
    for (auto& si : gSongs) {
        if (si.icon.empty()) si.icon = Character::peekIcon(si.p2);
        si.title = asciiOnly(si.title);
        si.week = asciiOnly(si.week);
    }
}

struct StageDef {
    std::vector<std::string> layers;
    std::string fg;
    float bfX, bfY, oppX, oppY, gfX, gfY;
    bool gf;
};
static StageDef stageDef(const std::string& n) {
    bool hideGf = false;
    // stage propio de un mod: stages/<n>.json con "layers" (rutas relativas a images/), "fg",
    // "bf", "opponent", "girlfriend" = [x, y] (pies, centro) y "hide_girlfriend"
    std::string sp = modFind("stages/" + n + ".json");
    if (!sp.empty()) {
        try {
            std::vector<uint8_t> d = readFile(sp);
            json j = json::parse(d.begin(), d.end(), nullptr, false);
            if (j.is_object()) {
                hideGf = j.value("hide_girlfriend", false);
                if (j.contains("layers") && j["layers"].is_array() && !j["layers"].empty()) {
                    StageDef sd{{}, "", 1000, 650, 260, 650, 640, 600, !hideGf};
                    auto path = [](std::string r) {
                        if (r.size() < 4 || r.compare(r.size() - 4, 4, ".png") != 0) r += ".png";
                        return modFind("images/" + r);
                    };
                    for (auto& l : j["layers"])
                        if (l.is_string()) {
                            std::string p = path(l.get<std::string>());
                            if (!p.empty()) sd.layers.push_back(p);
                        }
                    if (j.contains("fg") && j["fg"].is_string()) sd.fg = path(j["fg"].get<std::string>());
                    auto pos = [&](const char* k, float& x, float& y) {
                        if (j.contains(k) && j[k].is_array() && j[k].size() >= 2) {
                            x = j[k][0].get<float>();
                            y = j[k][1].get<float>();
                        }
                    };
                    pos("bf", sd.bfX, sd.bfY);
                    pos("opponent", sd.oppX, sd.oppY);
                    pos("girlfriend", sd.gfX, sd.gfY);
                    if (!sd.layers.empty()) return sd;
                }
            }
        } catch (...) {
        }
    }
    StageDef sd;
    if (n == "spooky") sd = {{"spooky_l0", "spooky_l1"}, "spooky_fg", 1000, 650, 260, 650, 640, 600, true};
    else if (n == "rooftop")
        sd = {{"rooftop_l0", "rooftop_l1", "rooftop_l2", "rooftop_l3"}, "", 1000, 650, 260, 650, 640, 600, true};
    else if (n == "carlos") sd = {{"carlos_l0", "carlos_l1", "carlos_l2"}, "carlos_fg", 1000, 650, 260, 650, 640, 600, false};
    else sd = {{"theater_l0", "theater_l1"}, "theater_fg", 1000, 650, 260, 650, 640, 600, true};
    for (auto& l : sd.layers) l = "assets/gfx/stage_" + l + ".png";
    if (!sd.fg.empty()) sd.fg = "assets/gfx/stage_" + sd.fg + ".png";
    if (hideGf) sd.gf = false;
    return sd;
}

// ------------------------------------------------------------ sonidos / recursos globales
static Pcm *sfxMiss[1], *sfxTick, *sfxIntro1, *sfxIntro2, *sfxGo, *sfxConfirm, *sfxCancel, *sfxScroll;
static Tex *gNotes, *gUI;

static void loadGlobals() {
    initFont();
    gNotes = getTex("assets/gfx/notes.png");
    gUI = getTex("assets/gfx/ui.png");
    if (!audioOk()) return;
    sfxMiss[0] = audioLoadWav("assets/sfx/miss.wav");
    sfxTick = audioLoadWav("assets/sfx/intro_tick.wav");
    sfxIntro1 = audioLoadWav("assets/sfx/intro1.wav");
    sfxIntro2 = audioLoadWav("assets/sfx/intro2.wav");
    sfxGo = audioLoadWav("assets/sfx/intro_go.wav");
    sfxConfirm = audioLoadWav("assets/sfx/confirm.wav");
    sfxCancel = audioLoadWav("assets/sfx/cancel.wav");
    sfxScroll = audioLoadWav("assets/sfx/scroll.wav");
}

static const char* DN4[4] = {"LEFT", "DOWN", "UP", "RIGHT"};
static const SDL_Color LANE_COL[4] = {{194, 75, 153, 255}, {0, 255, 255, 255}, {18, 250, 5, 255}, {249, 57, 63, 255}};

// ------------------------------------------------------------ juego
struct Note {
    double t;
    int lane;
    bool player;
    double len;
    bool hit = false, miss = false, holding = false;
};
struct Rating {
    int kind;  // 0 sick 1 good 2 bad 3 shit
    float age;
    int combo;
};

enum class PState { COUNTDOWN, PLAYING, PAUSED, DEAD, DONE };

struct Play {
    SongInfo info;
    std::string diff;
    std::vector<Note> notes;
    struct Seg {
        double startMs, bpm, startBeat;
    };
    std::vector<Seg> segs;
    double speed = 1, pxPerMs = 0.45;
    bool needsVoices = true;
    Pcm *inst = nullptr, *voices = nullptr;
    Character bf, opp, gf;
    bool hasGf = false;
    StageDef stage;
    std::vector<Tex*> layerTex;
    Tex* fgTex = nullptr;
    Tex *iconBf = nullptr, *iconOpp = nullptr;

    PState state = PState::COUNTDOWN;
    bool optionsOpen = false;
    double songPos = 0;
    bool audioStarted = false;
    int lastBeat = -100, lastCountBeat = -100;
    float camZoom = 1.f, iconBump = 0.f;
    bool held[4] = {false, false, false, false};
    int strumPlayer[4] = {0, 0, 0, 0}, strumOpp[4] = {0, 0, 0, 0};
    float strumPlayerT[4] = {0, 0, 0, 0}, strumOppT[4] = {0, 0, 0, 0};
    float health = 1.f;
    int score = 0, combo = 0, maxCombo = 0, misses = 0, cnt[4] = {0, 0, 0, 0};
    double accSum = 0;
    int accTotal = 0;
    std::vector<Rating> ratings;
    Uint64 frameStart = 0;
    bool autoplay = false;
    float countdownShow = 0;
    int countdownSprite = -1;
    float endTimer = 0;
    double lastNoteEnd = 0;
    bool finished = false;  // pide pasar a resultados
    bool wantQuit = false, wantRestart = false;

    double beatAt(double t) const {
        const Seg* s = &segs[0];
        for (auto& g : segs)
            if (g.startMs <= t) s = &g;
        return s->startBeat + (t - s->startMs) * s->bpm / 60000.0;
    }
    double crochet() const { return 60000.0 / segs[0].bpm; }

    bool load(const SongInfo& si, const std::string& d) {
        info = si;
        diff = d;
        auto ci = si.charts.find(d);
        if (ci == si.charts.end()) return false;
        std::vector<uint8_t> data = readFile(ci->second);
        if (data.empty()) return false;
        json j = json::parse(data.begin(), data.end(), nullptr, false);
        if (j.is_discarded()) return false;
        json& sg = (j.contains("song") && j["song"].is_object()) ? j["song"] : j;
        if (!sg.contains("notes")) return false;
        speed = sg.value("speed", 1.0);
        pxPerMs = 0.45 * speed;
        needsVoices = sg.value("needsVoices", true);
        double bpm = sg.value("bpm", (double)si.bpm);
        if (bpm <= 0) bpm = si.bpm;
        double time = 0, beat = 0;
        segs.push_back({0, bpm, 0});
        for (auto& sec : sg["notes"]) {
            if (sec.value("changeBPM", false) && sec.value("bpm", 0.0) > 0 && sec["bpm"].get<double>() != bpm) {
                bpm = sec["bpm"].get<double>();
                if (time == 0) segs[0].bpm = bpm;
                else segs.push_back({time, bpm, beat});
            }
            bool must = sec.value("mustHitSection", true);
            for (auto& n : sec["sectionNotes"]) {
                if (n.size() < 2) continue;
                Note nt;
                nt.t = n[0].get<double>();
                int lane = n[1].get<int>();
                if (lane < 0 || lane > 7) continue;
                nt.lane = lane % 4;
                nt.player = (lane < 4) == must;
                nt.len = n.size() > 2 && n[2].is_number() ? std::max(0.0, n[2].get<double>()) : 0;
                if (nt.len < 60) nt.len = 0;
                notes.push_back(nt);
            }
            double steps = sec.contains("lengthInSteps") ? sec.value("lengthInSteps", 16.0) : sec.value("sectionBeats", 4.0) * 4.0;
            double dur = steps / 4.0 * 60000.0 / bpm;
            time += dur;
            beat += steps / 4.0;
        }
        std::sort(notes.begin(), notes.end(), [](const Note& a, const Note& b) { return a.t < b.t; });
        for (auto& n : notes) lastNoteEnd = std::max(lastNoteEnd, n.t + n.len);
        inst = audioOk() ? audioLoadOgg(si.inst) : nullptr;
        voices = (audioOk() && needsVoices && !si.voices.empty()) ? audioLoadOgg(si.voices) : nullptr;
        stage = stageDef(si.stage);
        for (auto& l : stage.layers) layerTex.push_back(getTex(l));
        if (!stage.fg.empty()) fgTex = getTex(stage.fg);
        if (!bf.load(si.p1, true)) {
            bf = Character();
            bf.load("bf", true);
        }
        bf.ax = stage.bfX;
        bf.ay = stage.bfY;
        if (!opp.load(si.p2, false)) {
            opp = Character();
            opp.load("dad", false);
        }
        bool oppIsGf = si.p2 == si.gfName || si.p2 == "gf";
        if (oppIsGf) {
            opp.ax = stage.gfX;
            opp.ay = stage.gfY;
        } else {
            opp.ax = stage.oppX;
            opp.ay = stage.oppY;
        }
        if (stage.gf && !oppIsGf) {
            hasGf = gf.load(si.gfName, false);
            if (!hasGf) {
                gf = Character();
                hasGf = gf.load("gf", false);
            }
            gf.ax = stage.gfX;
            gf.ay = stage.gfY;
        }
        iconBf = findIcon(bf.icon);
        iconOpp = findIcon(opp.icon);
        songPos = -crochet() * 4;
        return true;
    }

    // --- estrellas / receptores
    float strumX(bool player, int lane) const { return (player ? 790.f : 40.f) + lane * 112.f; }
    float strumY() const { return gSet.downscroll ? GH - 50.f - 112.f : 50.f; }
    float noteY(double t) const {
        double d = (t - songPos) * pxPerMs;
        return gSet.downscroll ? strumY() - (float)d : strumY() + (float)d;
    }

    double predictPos() const {
        if (state != PState::PLAYING && state != PState::COUNTDOWN) return songPos;
        double e = (double)(SDL_GetPerformanceCounter() - frameStart) / SDL_GetPerformanceFrequency() * 1000.0;
        return songPos + std::min(e, 40.0);
    }

    void addRating(int k) {
        ratings.push_back({k, 0.f, combo});
        if (ratings.size() > 4) ratings.erase(ratings.begin());
    }

    void press(int lane) {
        held[lane] = true;
        if (state != PState::PLAYING) return;
        double now = predictPos();
        Note* best = nullptr;
        for (auto& n : notes) {
            if (n.t - now > 170) break;
            if (!n.player || n.lane != lane || n.hit || n.miss) continue;
            if (std::fabs(n.t - now) <= 170) {
                best = &n;
                break;
            }
        }
        if (best) {
            double d = std::fabs(best->t - now);
            int k = d <= 45 ? 0 : d <= 90 ? 1 : d <= 135 ? 2 : 3;
            static const int sc[4] = {350, 200, 100, 50};
            static const float hp[4] = {0.045f, 0.025f, 0.0f, -0.02f};
            static const double ac[4] = {1.0, 0.75, 0.5, 0.25};
            best->hit = true;
            best->holding = best->len > 0;
            cnt[k]++;
            score += sc[k];
            health = std::min(2.f, health + hp[k]);
            accSum += ac[k];
            accTotal++;
            combo++;
            maxCombo = std::max(maxCombo, combo);
            addRating(k);
            strumPlayer[lane] = 2;
            strumPlayerT[lane] = 0.16f;
            bf.play(std::string("sing") + DN4[lane]);
            audioSetVoiceVolume(1.f);
        } else {
            strumPlayer[lane] = 1;
            if (!gSet.ghost) {
                health = std::max(0.f, health - 0.04f);
                score -= 10;
                combo = 0;
                misses++;
                audioSetVoiceVolume(0.f);
                if (sfxMiss[0]) audioPlaySfx(sfxMiss[0], 0.5f);
            }
        }
    }
    void release(int lane) {
        held[lane] = false;
        if (strumPlayer[lane] == 1) strumPlayer[lane] = 0;
    }

    void doMiss(Note& n) {
        n.miss = true;
        n.holding = false;
        combo = 0;
        misses++;
        accTotal++;
        score -= 10;
        health = std::max(0.f, health - 0.06f);
        audioSetVoiceVolume(0.f);
        if (sfxMiss[0]) audioPlaySfx(sfxMiss[0], 0.6f);
                std::string a = std::string("sing") + DN4[n.lane] + "miss";
        if (bf.has(a)) bf.play(a);
        else bf.play(std::string("sing") + DN4[n.lane]);
    }

    void onBeat(int beat) {
        bf.holdTimer = bf.holdTimer;  // sin cambios
        auto danceIf = [&](Character& c, int every) {
            if (!c.ok) return;
            if (c.singing() && c.holdTimer < c.singDur * (float)(crochet() / 4000.0)) return;
            if (c.hasDanceLR) c.dance();
            else if (beat % every == 0) c.dance();
        };
        danceIf(bf, 2);
        danceIf(opp, 2);
        if (hasGf) danceIf(gf, 1);
        iconBump = 1.f;
        if (beat > 0 && beat % 4 == 0) camZoom = 1.03f;
    }

    void update(float dt) {
        frameStart = SDL_GetPerformanceCounter();
        if (state == PState::PAUSED || state == PState::DONE) return;
        // reloj
        if (state == PState::COUNTDOWN || (state == PState::PLAYING && !(audioOk() && !gHeadless && audioStarted))) {
            songPos += dt * 1000.0;
        } else if (state == PState::PLAYING) {
            double target = audioSongTimeMs() - gSet.offset;
            songPos = std::max(songPos, target);
        }
        if (state == PState::COUNTDOWN) {
            int cb = (int)std::floor(beatAt(songPos));
            if (cb != lastCountBeat && cb < 0) {
                lastCountBeat = cb;
                int k = cb + 4;  // 0..3
                if (k == 0 && sfxTick) audioPlaySfx(sfxTick);
                if (k == 1) { if (sfxIntro1) audioPlaySfx(sfxIntro1); countdownSprite = 0; countdownShow = 0.6f; }
                if (k == 2) { if (sfxIntro2) audioPlaySfx(sfxIntro2); countdownSprite = 1; countdownShow = 0.6f; }
                if (k == 3) { if (sfxGo) audioPlaySfx(sfxGo); countdownSprite = 2; countdownShow = 0.6f; }
                for (Character* c : {&bf, &opp, &gf}) if (c->ok) c->dance();
            }
            if (songPos >= 0) {
                state = PState::PLAYING;
                if (audioOk() && !gHeadless && inst) {
                    audioPlaySong(inst, voices);
                    audioStarted = true;
                } else if (audioOk() && !gHeadless) {
                    audioStarted = false;
                }
            }
        }
        if (countdownShow > 0) countdownShow -= dt;
        int beat = (int)std::floor(beatAt(songPos));
        if (beat != lastBeat && state != PState::COUNTDOWN) {
            lastBeat = beat;
            onBeat(beat);
        } else if (state == PState::COUNTDOWN && beat != lastBeat && beat >= -4) {
            lastBeat = beat;
        }
        camZoom += (1.f - camZoom) * std::min(1.f, dt * 5.f);
        iconBump = std::max(0.f, iconBump - dt * 4.f);

        if (state == PState::PLAYING) {
            for (auto& n : notes) {
                if (n.t - songPos > 200) break;
                if (n.player) {
                    if (autoplay && !n.hit && !n.miss && songPos >= n.t) {
                        held[n.lane] = true;
                        press(n.lane);
                        if (n.len <= 0) held[n.lane] = false;
                    }
                    if (!n.hit && !n.miss && songPos - n.t > 170) doMiss(n);
                    if (n.hit && n.holding) {
                        if (songPos >= n.t + n.len - 30) {
                            n.holding = false;
                            if (autoplay) held[n.lane] = false;
                            strumPlayer[n.lane] = held[n.lane] ? 1 : 0;
                        } else if (held[n.lane]) {
                            strumPlayer[n.lane] = 2;
                            strumPlayerT[n.lane] = 0.1f;
                            bf.play(std::string("sing") + DN4[n.lane], false);
                            bf.holdTimer = 0;
                            health = std::min(2.f, health + 0.1f * dt);
                            audioSetVoiceVolume(1.f);
                        } else {
                            n.holding = false;  // soltado antes de tiempo
                            health = std::max(0.f, health - 0.03f);
                            combo = 0;
                            audioSetVoiceVolume(0.f);
                        }
                    }
                } else {
                    if (!n.hit && songPos >= n.t) {
                        n.hit = true;
                        n.holding = n.len > 0;
                                                opp.play(std::string("sing") + DN4[n.lane]);
                        strumOpp[n.lane] = 2;
                        strumOppT[n.lane] = 0.16f;
                        audioSetVoiceVolume(1.f);
                    }
                    if (n.hit && n.holding) {
                        if (songPos >= n.t + n.len) n.holding = false;
                        else {
                            opp.holdTimer = 0;
                            strumOppT[n.lane] = 0.1f;
                            strumOpp[n.lane] = 2;
                        }
                    }
                }
            }
            // volver a reposo tras cantar
            float hold = (float)(crochet() / 4000.0) * bf.singDur;
            bool anyHeld = false;
            for (int i = 0; i < 4; i++) anyHeld |= held[i];
            if (bf.singing() && bf.holdTimer > hold && !anyHeld) bf.dance();
            if (opp.singing() && opp.holdTimer > (float)(crochet() / 4000.0) * opp.singDur) opp.dance();
            if (health <= 0.f) {
                state = PState::DEAD;
                audioPauseSong(true);
                if (sfxMiss[0]) audioPlaySfx(sfxMiss[0]);
            }
            bool songEnded = audioStarted ? audioSongFinished() : false;
            if (songEnded || songPos > lastNoteEnd + 2500) {
                state = PState::DONE;
                audioStopSong();
                finished = true;
            }
        }
        for (int i = 0; i < 4; i++) {
            if (strumPlayerT[i] > 0 && (strumPlayerT[i] -= dt) <= 0) strumPlayer[i] = held[i] ? 1 : 0;
            if (strumOppT[i] > 0 && (strumOppT[i] -= dt) <= 0) strumOpp[i] = 0;
        }
        for (Character* c : {&bf, &opp, &gf}) if (c->ok) c->update(dt);
        for (auto& r : ratings) r.age += dt;
    }

    void pause(bool p) {
        if (p && (state == PState::PLAYING || state == PState::COUNTDOWN)) {
            prevState = state;
            state = PState::PAUSED;
            optionsOpen = false;
            if (audioStarted) audioPauseSong(true);
        } else if (!p && state == PState::PAUSED) {
            state = prevState;
            if (audioStarted) audioPauseSong(false);
        }
    }
    PState prevState = PState::PLAYING;

    double accuracy() const { return accTotal ? accSum / accTotal * 100.0 : 100.0; }

    // ---------------- dibujo
    void drawStrum(bool player, int lane, int st, float alpha = 1.f) {
        float x = strumX(player, lane), y = strumY();
        SDL_Rect src{lane * 64, st * 64, 64, 64};
        drawTex(gNotes, &src, x, y, 112, 112, alpha);
    }

    void drawNotes() {
        for (int pass = 0; pass < 2; pass++) {
            for (auto& n : notes) {
                float y = noteY(n.t);
                float x = strumX(n.player, n.lane);
                bool down = gSet.downscroll;
                if (!down && y > GH + 20 && n.t - songPos > 0) break;
                if (n.hit && n.len <= 0) continue;
                if (n.hit && !n.holding && n.len > 0 && songPos > n.t + n.len) continue;
                if (n.len > 0) {
                    if (pass != 0) continue;
                    double endT = n.t + n.len;
                    double startT = (n.hit && n.holding) ? std::max(n.t, songPos) : n.t;
                    float y0 = noteY(startT) + 56, y1 = noteY(endT) + 56;
                    float top = std::min(y0, y1), bot = std::max(y0, y1);
                    if (bot < -50 || top > GH + 50) continue;
                    float a = n.miss || (n.hit && !n.holding) ? 0.35f : 0.9f;
                    float capH = 24 * 1.75f;
                    float bw = 17 * 1.75f;
                    float cx = x + 56 - bw / 2;
                    SDL_Rect body{23, 262, 17, 48}, cap{23, 318, 17, 24};
                    if (!down) {
                        drawTex(gNotes, &body, cx, top, bw, std::max(0.f, bot - top - capH + 2), a);
                        drawTex(gNotes, &cap, cx, bot - capH, bw, capH, a);
                    } else {
                        drawTex(gNotes, &body, cx, top + capH - 2, bw, std::max(0.f, bot - top - capH + 2), a);
                        drawTex(gNotes, &cap, cx, top, bw, capH, a, false, true);
                    }
                } else if (pass == 1 && !n.hit) {
                    if (y < -130 || y > GH + 20) continue;
                    SDL_Rect src{n.lane * 64, 192, 64, 64};
                    drawTex(gNotes, &src, x, y, 112, 112, n.miss ? 0.3f : 1.f);
                }
            }
        }
    }

    void drawHud() {
        for (int i = 0; i < 4; i++) {
            drawStrum(false, i, strumOpp[i], 0.85f);
            drawStrum(true, i, strumPlayer[i]);
        }
        drawNotes();
        // barra de vida
        float bw = 600, bh = 20, bx = (GW - bw) / 2, by = gSet.downscroll ? 70.f : GH - 205.f;
        fillRect(bx - 6, by - 6, bw + 12, bh + 12, 0, 0, 0, 255);
        fillRect(bx, by, bw, bh, opp.color.r, opp.color.g, opp.color.b);
        float pos = bx + bw * (1.f - health / 2.f);
        fillRect(pos, by, bx + bw - pos, bh, bf.color.r, bf.color.g, bf.color.b);
        float isz = 96 * (1.f + 0.2f * iconBump);
        float cy = by + bh / 2;
        auto icon = [&](Tex* t, float cx, bool lose, bool flip) {
            if (!t) return;
            int fs = t->h;
            SDL_Rect src{(lose && t->w >= 2 * fs) ? fs : 0, 0, fs, fs};
            drawTex(t, &src, cx - isz / 2, cy - isz / 2, isz, isz, 1.f, flip);
        };
        icon(iconBf, pos + 28, health < 0.4f, false);
        icon(iconOpp, pos - 28, health > 1.6f, false);
        char buf[160];
        snprintf(buf, sizeof buf, "Puntos: %d   Fallos: %d   Precision: %.1f%%", score, misses, accuracy());
        drawText(buf, GW / 2.f, by + (gSet.downscroll ? -52.f : 34.f), 1.7f, 255, 255, 255, 1, 1);
        // calificaciones
        static const SDL_Rect rr[4] = {{8, 3, 144, 58}, {170, 3, 140, 58}, {356, 3, 88, 58}, {31, 67, 98, 58}};
        for (auto& r : ratings) {
            float a = r.age < 0.5f ? 1.f : std::max(0.f, 1.f - (r.age - 0.5f) / 0.4f);
            float rise = std::min(r.age, 0.25f) * 40.f;
            drawTex(gUI, &rr[r.kind], 860, 300 - rise, rr[r.kind].w * 1.2f, rr[r.kind].h * 1.2f, a);
            if (r.combo >= 5) {
                std::string s = std::to_string(r.combo);
                float x0 = 860 + 20;
                static const int dx[10] = {167, 218, 264, 311, 359, 169, 216, 264, 312, 360};
                for (size_t i = 0; i < s.size(); i++) {
                    int d = s[i] - '0';
                    SDL_Rect src{dx[d], d < 5 ? 396 : 459, 34, 42};
                    drawTex(gUI, &src, x0 + i * 40, 372 - rise, 34, 42, a);
                }
            }
        }
        // cuenta regresiva
        if (countdownShow > 0 && countdownSprite >= 0) {
            static const SDL_Rect cr[3] = {{179, 67, 121, 58}, {337, 67, 126, 58}, {45, 132, 66, 58}};
            float a = std::min(1.f, countdownShow / 0.3f);
            drawTex(gUI, &cr[countdownSprite], GW / 2.f - cr[countdownSprite].w * 1.5f, 250,
                    cr[countdownSprite].w * 3.f, cr[countdownSprite].h * 3.f, a);
        }
    }

    void drawTouch() {
        if (autoplay || gHeadless) {
            if (!autoplay) return;
        }
        float h = 140, y = GH - h;
        static const char* names[4] = {"<", "v", "^", ">"};
        (void)names;
        for (int i = 0; i < 4; i++) {
            SDL_Color c = LANE_COL[i];
            fillRect(i * 320.f, y, 320, h, c.r, c.g, c.b, held[i] ? 110 : 40);
            strokeRect(i * 320.f, y, 320, h, 2, 255, 255, 255, 70);
            SDL_Rect src{i * 64, held[i] ? 128 : 0, 64, 64};
            drawTex(gNotes, &src, i * 320.f + 115, y + 25, 90, 90, held[i] ? 1.f : 0.7f);
        }
        fillRect(GW - 100, 10, 90, 64, 0, 0, 0, 120);
        strokeRect(GW - 100, 10, 90, 64, 3, 255, 255, 255, 200);
        fillRect(GW - 72, 26, 14, 32, 255, 255, 255, 230);
        fillRect(GW - 48, 26, 14, 32, 255, 255, 255, 230);
    }

    void draw() {
        // fondo
        float z = camZoom;
        for (Tex* t : layerTex)
            if (t) drawTex(t, nullptr, (0 - GW / 2.f) * z + GW / 2.f, (0 - GH / 2.f) * z + GH / 2.f, GW * z, GH * z);
        if (hasGf) gf.draw(z);
        opp.draw(z);
        bf.draw(z);
        if (fgTex) drawTex(fgTex, nullptr, (0 - GW / 2.f) * z + GW / 2.f, (0 - GH / 2.f) * z + GH / 2.f, GW * z, GH * z);
        drawHud();
        drawTouch();
    }
};

// ------------------------------------------------------------ aplicacion
enum class Scene { TITLE, MENU, PLAY, RESULT };

static Scene gScene = Scene::TITLE;
static Play* gPlay = nullptr;
static int gSel = 0;
static int gDiffIdx = 1;
static bool gOptions = false;
static bool gModsOpen = false;
static int gModPage = 0;
static float gScroll = 0, gDragDy = 0, gPollT = 0;
static bool gEnsureVisible = true;
static float gTime = 0;
static std::vector<std::string> gDiffs;
static std::unordered_map<SDL_FingerID, int> gFinger;
static bool gRunning = true;
struct FInfo {
    float sx, sy, ly;
    bool list;
};
static std::unordered_map<SDL_FingerID, FInfo> gFInfo;
// resultados
static int rScore, rMiss, rCnt[4], rCombo;
static double rAcc;
static bool rDead;

static std::vector<std::string> availDiffs(const SongInfo& s) {
    std::vector<std::string> v;
    for (const char* d : {"easy", "normal", "hard"})
        if (s.charts.count(d)) v.push_back(d);
    return v;
}
static void refreshDiffs() {
    gDiffs = availDiffs(gSongs[gSel]);
    if (gDiffs.empty()) gDiffIdx = 0;
    else {
        gDiffIdx = std::min(gDiffIdx, (int)gDiffs.size() - 1);
        for (size_t i = 0; i < gDiffs.size(); i++)
            if (gDiffs[i] == "normal") { gDiffIdx = (int)i; break; }
    }
}

static std::string gAutoStartSong, gAutoStartDiff;
static bool gAutoplay = false;

static std::string gToast;
static float gToastT = 0;
static void toast(const std::string& m) {
    gToast = m;
    gToastT = 3.5f;
}

static bool startPlay(int sel, const std::string& diff) {
    delete gPlay;
    gPlay = nullptr;
    Play* p = new Play();
    p->autoplay = gAutoplay;
    bool ok = false;
    try {
        ok = p->load(gSongs[sel], diff);
    } catch (const std::exception& e) {
        SDL_Log("Error cargando cancion: %s", e.what());
    }
    if (!ok) {
        delete p;
        toast("No se pudo cargar la cancion (revisa chart, personajes y audio .ogg)");
        return false;
    }
    gPlay = p;
    gScene = Scene::PLAY;
    return true;
}

static void endPlay(bool dead) {
    if (!gPlay) return;
    rScore = gPlay->score;
    rMiss = gPlay->misses;
    rCombo = gPlay->maxCombo;
    rAcc = gPlay->accuracy();
    for (int i = 0; i < 4; i++) rCnt[i] = gPlay->cnt[i];
    rDead = dead;
}

static void leavePlay() {
    audioStopSong();
    delete gPlay;
    gPlay = nullptr;
    gScene = Scene::MENU;
}

static void optionsPanel(float x, float y) {
    fillRect(x, y, 760, 440, 0, 0, 0, 215);
    strokeRect(x, y, 760, 440, 4, 255, 255, 255, 230);
    drawText("OPCIONES", x + 380, y + 16, 3.f, 255, 220, 60, 1, 1);
    char b[64];
    snprintf(b, sizeof b, "OFFSET: %+d ms", gSet.offset);
    drawText(b, x + 40, y + 94, 2.2f);
    if (button("-5", x + 560, y + 80, 80, 52, 2.2f)) gSet.offset = std::max(-300, gSet.offset - 5);
    if (button("+5", x + 650, y + 80, 80, 52, 2.2f)) gSet.offset = std::min(300, gSet.offset + 5);
    drawText("Sube si las notas llegan ANTES que la musica", x + 40, y + 140, 1.3f, 200, 200, 200);
    drawText(std::string("DOWNSCROLL: ") + (gSet.downscroll ? "SI" : "NO"), x + 40, y + 200, 2.2f);
    if (button(gSet.downscroll ? "SI" : "NO", x + 560, y + 190, 170, 52, 2.2f)) gSet.downscroll = !gSet.downscroll;
    drawText(std::string("GHOST TAP: ") + (gSet.ghost ? "SI" : "NO"), x + 40, y + 270, 2.2f);
    if (button(gSet.ghost ? "SI" : "NO", x + 560, y + 260, 170, 52, 2.2f)) gSet.ghost = !gSet.ghost;
    if (button("VOLVER", x + 230, y + 350, 300, 62, 2.4f)) {
        gOptions = false;
        if (gPlay) gPlay->optionsOpen = false;
        saveSettings();
    }
}

static void rebuildSongs() {
    std::string slug = gSongs.empty() ? "" : gSongs[gSel].slug, mod = gSongs.empty() ? "" : gSongs[gSel].mod;
    buildSongList();
    gSel = 0;
    for (size_t i = 0; i < gSongs.size(); i++)
        if (gSongs[i].slug == slug && gSongs[i].mod == mod) gSel = (int)i;
    gEnsureVisible = true;
    refreshDiffs();
}

static void modsPanel(float dt) {
    float x = (GW - 860) / 2.f, y = 50;
    fillRect(x, y, 860, 620, 0, 0, 0, 230);
    strokeRect(x, y, 860, 620, 4, 255, 255, 255, 230);
    drawText("MODS", x + 430, y + 12, 3.f, 255, 220, 60, 1, 1);
    std::string p = modsDir();
    while (p.size() > 8 && textWidth("Carpeta: " + p, 1.1f) > 800) p.erase(0, 1);
    drawText("Carpeta: " + p, x + 30, y + 66, 1.1f, 200, 200, 200);
    drawText("Pon mods (carpeta o .zip) ahi, o usa IMPORTAR ZIP. Solo audio .ogg.", x + 30, y + 90, 1.1f, 200, 200, 200);
    gPollT += dt;
    if (gPollT > 1.f) {
        gPollT = 0;
        if (modsPending()) {
            int n = modsImportZips();
            modsRescan();
            rebuildSongs();
            if (n > 0) toast("Mod importado: " + std::to_string(n));
        }
    }
    auto& mods = modsList();
    const int per = 5;
    int pages = std::max(1, ((int)mods.size() + per - 1) / per);
    gModPage = std::max(0, std::min(gModPage, pages - 1));
    if (mods.empty()) drawText("No hay mods instalados.", x + 430, y + 250, 2.2f, 220, 220, 220, 1, 1);
    for (int r = 0; r < per; r++) {
        int i = gModPage * per + r;
        if (i >= (int)mods.size()) break;
        float ry = y + 125 + r * 66.f;
        ModInfo& m = mods[i];
        fillRect(x + 25, ry, 810, 58, 30, 30, 30, 200);
        drawText(fitText(m.name, 560, 2.f), x + 40, ry + 6, 2.f, 255, 255, m.enabled ? 255 : 140);
        drawText(std::to_string(m.songCount) + " canciones", x + 40, ry + 36, 1.2f, 200, 200, 200);
        if (button(m.enabled ? "ACTIVO" : "NO", x + 650, ry + 3, 170, 52, 1.8f, m.enabled)) {
            m.enabled = !m.enabled;
            modsSaveEnabled();
            rebuildSongs();
        }
    }
    float by = y + 470;
    drawText("Pag " + std::to_string(gModPage + 1) + "/" + std::to_string(pages), x + 430, by + 14, 1.6f, 255, 255, 255, 1, 1);
    if (button("<", x + 30, by, 70, 50, 2.f)) gModPage = std::max(0, gModPage - 1);
    if (button(">", x + 760, by, 70, 50, 2.f)) gModPage = std::min(pages - 1, gModPage + 1);
    by = y + 540;
    if (button("IMPORTAR ZIP", x + 25, by, 280, 60, 2.f, true)) {
        if (!modsOpenPicker()) toast("El selector de archivos solo existe en Android");
    }
    if (button("RECARGAR", x + 325, by, 260, 60, 2.f)) {
        int n = modsImportZips();
        modsRescan();
        rebuildSongs();
        toast(n > 0 ? "Mods importados: " + std::to_string(n) : "Mods recargados");
    }
    if (button("VOLVER", x + 605, by, 230, 60, 2.f)) gModsOpen = false;
}

// --- escenas
static void sceneTitle(float dt) {
    (void)dt;
    Tex* bg = getTex("assets/gfx/menu_desat.png");
    drawTex(bg, nullptr, 0, 0, GW, GH, 1, false, false, 0, 90, 90, 140);
    Tex* logo = getTex("assets/gfx/logo.png");
    float bob = 1.f + 0.03f * std::sin(gTime * 6.f);
    SDL_Rect src{12, 24, 232, 145};
    float w = 232 * 3.4f * bob, h = 145 * 3.4f * bob;
    drawTex(logo, &src, GW / 2.f - w / 2, 60 + (145 * 3.4f - h) / 2, w, h);
    float a = 0.55f + 0.45f * std::sin(gTime * 4.f);
    drawText("TOCA LA PANTALLA PARA EMPEZAR", GW / 2.f, 610, 2.6f, 255, 255, 255, a, 1);
    drawText("Port Android - assets de FNF PS2", GW / 2.f, 680, 1.4f, 200, 200, 200, 1, 1);
    if (gTap.valid) {
        if (sfxConfirm) audioPlaySfx(sfxConfirm);
        gScene = Scene::MENU;
    }
}

static void sceneMenu(float dt) {
    Tex* bg = getTex("assets/gfx/menu_bg.png");
    drawTex(bg, nullptr, 0, 0, GW, GH);
    fillRect(0, 0, GW, GH, 0, 0, 0, 90);
    if (gOptions) {
        optionsPanel((GW - 760) / 2.f, 140);
        return;
    }
    if (gModsOpen) {
        modsPanel(dt);
        return;
    }
    drawText("MODO LIBRE", 60, 18, 3.f, 255, 255, 255);
    const float LX = 50, LY = 74, LW = 600, LH = 630, RH = 54;
    float maxScroll = std::max(0.f, gSongs.size() * RH - LH);
    gScroll -= gDragDy;
    gDragDy = 0;
    if (gEnsureVisible) {
        gEnsureVisible = false;
        float top = gSel * RH, bot = top + RH;
        if (top < gScroll) gScroll = top;
        if (bot > gScroll + LH) gScroll = bot - LH;
    }
    gScroll = std::max(0.f, std::min(gScroll, maxScroll));
    SDL_Rect clip{(int)LX, (int)LY, (int)LW, (int)LH};
    SDL_RenderSetClipRect(gR, &clip);
    for (size_t i = 0; i < gSongs.size(); i++) {
        float y = LY + i * RH - gScroll;
        if (y + RH < LY || y > LY + LH) continue;
        bool sel = (int)i == gSel;
        fillRect(LX, y, LW, 50, 0, 0, 0, sel ? 190 : 90);
        if (sel) strokeRect(LX, y, LW, 50, 3, 255, 230, 60);
        drawText(fitText(gSongs[i].title, 380, 2.2f), LX + 20, y + 8, 2.2f, 255, 255, sel ? 80 : 255);
        drawText(fitText(gSongs[i].week, 170, 1.3f), LX + LW - 20, y + 17, 1.3f, 200, 200, 200, 1, 2);
        if (tapIn(LX, y, LW, 50) && hit(gTap.x, gTap.y, LX, LY, LW, LH)) {
            if (gSel == (int)i) {
                if (!gDiffs.empty() && startPlay(gSel, gDiffs[gDiffIdx])) {
                    SDL_RenderSetClipRect(gR, nullptr);
                    if (sfxConfirm) audioPlaySfx(sfxConfirm);
                    return;
                }
            }
            gSel = (int)i;
            refreshDiffs();
            if (sfxScroll) audioPlaySfx(sfxScroll);
        }
    }
    SDL_RenderSetClipRect(gR, nullptr);
    if (maxScroll > 0) {  // barra de desplazamiento
        float th = LH * LH / (gSongs.size() * RH);
        fillRect(LX + LW + 6, LY + (LH - th) * (gScroll / maxScroll), 6, th, 255, 255, 255, 160);
    }
    const SongInfo& s = gSongs[gSel];
    fillRect(690, 74, 550, 590, 0, 0, 0, 150);
    strokeRect(690, 74, 550, 590, 3, 255, 255, 255, 200);
    Tex* ic = findIcon(s.icon);
    if (ic) {
        int fs = ic->h;
        SDL_Rect src{0, 0, fs, fs};
        drawTex(ic, &src, 965 - 90, 90, 180, 180);
    }
    drawText(fitText(s.title, 520, 3.f), 965, 290, 3.f, 255, 255, 255, 1, 1);
    drawText(fitText(s.week, 330, 1.8f) + "  " + std::to_string(s.bpm) + " BPM", 965, 345, 1.8f, 220, 220, 220, 1, 1);
    std::string dn = gDiffs.empty() ? "N/D" : gDiffs[gDiffIdx];
    for (auto& c : dn) c = (char)toupper((unsigned char)c);
    if (button("<", 720, 410, 70, 60, 2.6f) && !gDiffs.empty()) gDiffIdx = (gDiffIdx + (int)gDiffs.size() - 1) % gDiffs.size();
    if (button(">", 1140, 410, 70, 60, 2.6f) && !gDiffs.empty()) gDiffIdx = (gDiffIdx + 1) % gDiffs.size();
    drawText(dn, 965, 424, 2.8f, 255, 255, 255, 1, 1);
    if (button("JUGAR", 720, 500, 490, 80, 3.2f, true) && !gDiffs.empty()) {
        if (startPlay(gSel, gDiffs[gDiffIdx]) && sfxConfirm) audioPlaySfx(sfxConfirm);
        return;
    }
    if (button("OPCIONES", 720, 595, 157, 56, 1.5f)) gOptions = true;
    if (button("MODS", 887, 595, 157, 56, 1.8f)) {
        gModsOpen = true;
        gPollT = 0;
    }
    if (button("TITULO", 1053, 595, 157, 56, 1.6f)) gScene = Scene::TITLE;
}

static void scenePlay(float dt) {
    Play* p = gPlay;
    if (!p) { gScene = Scene::MENU; return; }
    if (p->state != PState::PAUSED && p->state != PState::DEAD) {
        // boton de pausa
        if (tapIn(GW - 100, 10, 90, 64) && !p->autoplay) p->pause(true);
    }
    p->update(dt);
    p->draw();
    if (p->finished) {
        endPlay(false);
        gScene = Scene::RESULT;
        return;
    }
    if (p->state == PState::PAUSED) {
        fillRect(0, 0, GW, GH, 0, 0, 0, 170);
        if (p->optionsOpen) {
            optionsPanel((GW - 760) / 2.f, 140);
            return;
        }
        drawText("PAUSA", GW / 2.f, 90, 5.f, 255, 255, 255, 1, 1);
        if (button("REANUDAR", GW / 2.f - 220, 220, 440, 76, 3.f, true)) p->pause(false);
        if (button("REINICIAR", GW / 2.f - 220, 315, 440, 76, 3.f)) p->wantRestart = true;
        if (button("OPCIONES", GW / 2.f - 220, 410, 440, 76, 3.f)) p->optionsOpen = true;
        if (button("SALIR", GW / 2.f - 220, 505, 440, 76, 3.f)) p->wantQuit = true;
    } else if (p->state == PState::DEAD) {
        fillRect(0, 0, GW, GH, 0, 0, 0, 190);
        drawText("GAME OVER", GW / 2.f, 120, 6.f, 255, 60, 60, 1, 1);
        if (button("REINTENTAR", GW / 2.f - 220, 300, 440, 80, 3.f, true)) p->wantRestart = true;
        if (button("SALIR", GW / 2.f - 220, 410, 440, 80, 3.f)) p->wantQuit = true;
    }
    if (p->wantRestart) {
        audioStopSong();
        int sel = gSel;
        std::string d = p->diff;
        // buscar indice de la cancion actual
        for (size_t i = 0; i < gSongs.size(); i++)
            if (gSongs[i].slug == p->info.slug && gSongs[i].mod == p->info.mod) sel = (int)i;
        startPlay(sel, d);
    } else if (p->wantQuit) {
        leavePlay();
    }
}

static void sceneResult(float dt) {
    (void)dt;
    Tex* bg = getTex("assets/gfx/menu_desat.png");
    drawTex(bg, nullptr, 0, 0, GW, GH, 1, false, false, 0, 120, 120, 170);
    drawText("RESULTADOS", GW / 2.f, 50, 4.5f, 255, 255, 255, 1, 1);
    char b[96];
    const char* nm[4] = {"SICK", "GOOD", "BAD", "SHIT"};
    for (int i = 0; i < 4; i++) {
        snprintf(b, sizeof b, "%s: %d", nm[i], rCnt[i]);
        drawText(b, GW / 2.f, 160 + i * 52.f, 2.8f, 255, 255, 255, 1, 1);
    }
    snprintf(b, sizeof b, "FALLOS: %d    COMBO MAX: %d", rMiss, rCombo);
    drawText(b, GW / 2.f, 390, 2.4f, 255, 230, 120, 1, 1);
    snprintf(b, sizeof b, "PUNTOS: %d    PRECISION: %.1f%%", rScore, rAcc);
    drawText(b, GW / 2.f, 450, 2.4f, 255, 255, 255, 1, 1);
    if (button("CONTINUAR", GW / 2.f - 220, 560, 440, 80, 3.f, true)) leavePlay();
}

// ------------------------------------------------------------ eventos
static const int KEYLANE[][2] = {{SDLK_d, 0}, {SDLK_f, 1}, {SDLK_j, 2}, {SDLK_k, 3}, {SDLK_LEFT, 0}, {SDLK_DOWN, 1}, {SDLK_UP, 2}, {SDLK_RIGHT, 3}};

static int laneAt(float x, float y) {
    if (hit(x, y, GW - 100, 10, 90, 64)) return -1;  // boton de pausa
    int l = (int)(x / 320.f);
    return std::max(0, std::min(3, l));
}

static void handleEvent(const SDL_Event& e) {
    bool playing = gScene == Scene::PLAY && gPlay && gPlay->state == PState::PLAYING;
    switch (e.type) {
        case SDL_QUIT: gRunning = false; break;
        case SDL_APP_DIDENTERFOREGROUND:
            gPollT = 2.f;  // volver del selector de archivos: revisar zips nuevos enseguida
            break;
        case SDL_APP_WILLENTERBACKGROUND:
            if (gScene == Scene::PLAY && gPlay) gPlay->pause(true);
            break;
        case SDL_WINDOWEVENT:
            if (e.window.event == SDL_WINDOWEVENT_FOCUS_LOST && !gAutoplay && gScene == Scene::PLAY && gPlay) gPlay->pause(true);
            break;
        case SDL_FINGERDOWN: {
            float x, y;
            toLogical(e.tfinger.x, e.tfinger.y, x, y);
            gFInfo[e.tfinger.fingerId] = {x, y, y, gScene == Scene::MENU && !gOptions && !gModsOpen && x < 680 && y > 70};
            if (playing) {
                int l = laneAt(x, y);
                if (l >= 0) { gFinger[e.tfinger.fingerId] = l; gPlay->press(l); }
            }
            break;
        }
        case SDL_FINGERMOTION: {
            float x, y;
            toLogical(e.tfinger.x, e.tfinger.y, x, y);
            auto fi = gFInfo.find(e.tfinger.fingerId);
            if (fi != gFInfo.end()) {
                if (fi->second.list && std::fabs(y - fi->second.sy) > 18.f) gDragDy += y - fi->second.ly;
                fi->second.ly = y;
            }
            auto it = gFinger.find(e.tfinger.fingerId);
            if (it != gFinger.end() && playing) {
                int l = laneAt(x, y);
                if (l >= 0 && l != it->second) {
                    gPlay->release(it->second);
                    it->second = l;
                    gPlay->press(l);
                }
            }
            break;
        }
        case SDL_FINGERUP: {
            float x, y;
            toLogical(e.tfinger.x, e.tfinger.y, x, y);
            auto it = gFinger.find(e.tfinger.fingerId);
            if (it != gFinger.end()) {
                if (gPlay) gPlay->release(it->second);
                gFinger.erase(it);
            }
            bool moved = false;
            auto fi = gFInfo.find(e.tfinger.fingerId);
            if (fi != gFInfo.end()) {
                moved = std::fabs(x - fi->second.sx) > 24.f || std::fabs(y - fi->second.sy) > 24.f;
                gFInfo.erase(fi);
            }
            if (!moved) gTap = {true, x, y};
            break;
        }
        case SDL_MOUSEWHEEL:
            if (gScene == Scene::MENU) gDragDy -= e.wheel.y * 40.f;
            break;
        case SDL_MOUSEBUTTONDOWN:
            if (e.button.which == SDL_TOUCH_MOUSEID) break;
            break;
        case SDL_KEYDOWN:
            if (e.key.repeat) break;
            if (e.key.keysym.sym == SDLK_ESCAPE || e.key.keysym.sym == SDLK_AC_BACK) {
                if (gScene == Scene::PLAY && gPlay) {
                    if (gPlay->state == PState::PAUSED) gPlay->pause(false);
                    else gPlay->pause(true);
                } else if (gScene == Scene::MENU) {
                    if (gOptions) gOptions = false;
                    else if (gModsOpen) gModsOpen = false;
                    else gScene = Scene::TITLE;
                } else if (gScene == Scene::RESULT) leavePlay();
                break;
            }
            for (auto& k : KEYLANE)
                if (e.key.keysym.sym == k[0] && playing) gPlay->press(k[1]);
            if (e.key.keysym.sym == SDLK_RETURN || e.key.keysym.sym == SDLK_SPACE) {
                if (gScene == Scene::TITLE) gScene = Scene::MENU;
                else if (gScene == Scene::MENU && !gOptions && !gModsOpen && !gDiffs.empty()) startPlay(gSel, gDiffs[gDiffIdx]);
            }
            if (gScene == Scene::MENU && !gOptions && !gModsOpen) {
                if (e.key.keysym.sym == SDLK_DOWN) { gSel = (gSel + 1) % gSongs.size(); refreshDiffs(); gEnsureVisible = true; }
                if (e.key.keysym.sym == SDLK_UP) { gSel = (gSel + (int)gSongs.size() - 1) % gSongs.size(); refreshDiffs(); gEnsureVisible = true; }
            }
            break;
        case SDL_KEYUP:
            for (auto& k : KEYLANE)
                if (e.key.keysym.sym == k[0] && gPlay) gPlay->release(k[1]);
            break;
        case SDL_CONTROLLERDEVICEADDED: SDL_GameControllerOpen(e.cdevice.which); break;
        case SDL_CONTROLLERBUTTONDOWN:
        case SDL_CONTROLLERBUTTONUP: {
            int l = -1;
            switch (e.cbutton.button) {
                case SDL_CONTROLLER_BUTTON_DPAD_LEFT: case SDL_CONTROLLER_BUTTON_X: l = 0; break;
                case SDL_CONTROLLER_BUTTON_DPAD_DOWN: case SDL_CONTROLLER_BUTTON_A: l = 1; break;
                case SDL_CONTROLLER_BUTTON_DPAD_UP: case SDL_CONTROLLER_BUTTON_Y: l = 2; break;
                case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: case SDL_CONTROLLER_BUTTON_B: l = 3; break;
                case SDL_CONTROLLER_BUTTON_START:
                    if (e.type == SDL_CONTROLLERBUTTONDOWN && gScene == Scene::PLAY && gPlay)
                        gPlay->pause(gPlay->state != PState::PAUSED);
                    break;
            }
            if (l >= 0 && gPlay) {
                if (e.type == SDL_CONTROLLERBUTTONDOWN) { if (playing) gPlay->press(l); }
                else gPlay->release(l);
            }
            break;
        }
    }
}

// ------------------------------------------------------------ main
static void saveShot(const std::string& path) {
    int w = GW, h = GH;
    SDL_Surface* s = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ARGB8888);
    SDL_Rect vp;
    SDL_RenderGetViewport(gR, &vp);
    SDL_RenderReadPixels(gR, nullptr, SDL_PIXELFORMAT_ARGB8888, s->pixels, s->pitch);
    SDL_SaveBMP(s, path.c_str());
    SDL_FreeSurface(s);
}

int main(int argc, char** argv) {
    std::string shotDir, startScene;
    std::vector<int> shotFrames;
    int maxFrames = -1;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        if (a == "--headless") gHeadless = true;
        else if (a == "--auto") gAutoplay = true;
        else if (a == "--song" && i + 1 < argc) gAutoStartSong = argv[++i];
        else if (a == "--diff" && i + 1 < argc) gAutoStartDiff = argv[++i];
        else if (a == "--shots" && i + 1 < argc) {
            std::stringstream ss(argv[++i]);
            std::string t;
            while (std::getline(ss, t, ',')) shotFrames.push_back(atoi(t.c_str()));
        } else if (a == "--shotdir" && i + 1 < argc) shotDir = argv[++i];
        else if (a == "--frames" && i + 1 < argc) maxFrames = atoi(argv[++i]);
        else if (a == "--scene" && i + 1 < argc) startScene = argv[++i];
    }
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");
    SDL_SetHint(SDL_HINT_MOUSE_TOUCH_EVENTS, "0");
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
    SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");
    Uint32 init = SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMECONTROLLER | SDL_INIT_TIMER;
    if (SDL_Init(init) != 0) {
        SDL_Log("SDL_Init: %s", SDL_GetError());
        if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER) != 0) return 1;
    }
    Uint32 wf = SDL_WINDOW_SHOWN;
#ifdef __ANDROID__
    wf |= SDL_WINDOW_FULLSCREEN;
#endif
    SDL_Window* win = SDL_CreateWindow("FNF", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, GW, GH, wf);
    if (!win) return 1;
    Uint32 rf = gHeadless ? SDL_RENDERER_SOFTWARE : (SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    gR = SDL_CreateRenderer(win, -1, rf);
    if (!gR) gR = SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE);
    if (!gR) return 1;
    SDL_RenderSetLogicalSize(gR, GW, GH);
    loadSettings();
    if (!gHeadless) audioInit();
    modsInit();
    buildSongList();
    loadGlobals();
    if (gSongs.empty()) {
        SDL_Log("No hay canciones (songs/songs.txt)");
        return 1;
    }
    refreshDiffs();
    if (!gAutoStartSong.empty()) {
        for (size_t i = 0; i < gSongs.size(); i++)
            if (gSongs[i].slug == gAutoStartSong) gSel = (int)i;
        refreshDiffs();
        std::string d = gAutoStartDiff.empty() ? (gDiffs.empty() ? "normal" : gDiffs[gDiffIdx]) : gAutoStartDiff;
        startPlay(gSel, d);
    } else if (startScene == "menu") gScene = Scene::MENU;
    else if (startScene == "options") { gScene = Scene::MENU; gOptions = true; }

    Uint64 last = SDL_GetPerformanceCounter();
    int frame = 0;
    while (gRunning) {
        SDL_Event e;
        gTap.valid = false;
        while (SDL_PollEvent(&e)) handleEvent(e);
        Uint64 now = SDL_GetPerformanceCounter();
        float dt = (float)((double)(now - last) / SDL_GetPerformanceFrequency());
        last = now;
        if (gHeadless) dt = 1.f / 60.f;
        dt = std::min(dt, 0.05f);
        gTime += dt;
        SDL_SetRenderDrawColor(gR, 0, 0, 0, 255);
        SDL_RenderClear(gR);
        switch (gScene) {
            case Scene::TITLE: sceneTitle(dt); break;
            case Scene::MENU: sceneMenu(dt); break;
            case Scene::PLAY: scenePlay(dt); break;
            case Scene::RESULT: sceneResult(dt); break;
        }
        if (gToastT > 0) {
            gToastT -= dt;
            std::string tt = asciiOnly(gToast);
            float w = std::min(1240.f, textWidth(tt, 1.6f) + 50);
            fillRect(GW / 2.f - w / 2, 648, w, 48, 0, 0, 0, 215);
            strokeRect(GW / 2.f - w / 2, 648, w, 48, 3, 255, 220, 60, 255);
            drawText(tt, GW / 2.f, 661, 1.6f, 255, 255, 255, 1, 1);
        }
        if (!shotDir.empty() && std::find(shotFrames.begin(), shotFrames.end(), frame) != shotFrames.end())
            saveShot(shotDir + "/f" + std::to_string(frame) + ".bmp");
        SDL_RenderPresent(gR);
        frame++;
        if (maxFrames >= 0 && frame >= maxFrames) break;
    }
    saveSettings();
    audioShutdown();
    SDL_DestroyRenderer(gR);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}
