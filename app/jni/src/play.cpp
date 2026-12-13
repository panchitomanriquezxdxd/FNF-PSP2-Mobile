#include "play.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

#include "input.h"
#include "mods.h"
#include "script.h"
#include "third_party/json.hpp"

using nlohmann::json;

static const char* DN4[4] = {"LEFT", "DOWN", "UP", "RIGHT"};
static const SDL_Color LANE_COL[4] = {{194, 75, 153, 255}, {0, 255, 255, 255}, {18, 250, 5, 255}, {249, 57, 63, 255}};

// ------------------------------------------------------------ sonidos globales
extern Pcm *sfxMiss, *sfxTick, *sfxIntro1, *sfxIntro2, *sfxGo;

// ------------------------------------------------------------ iconos
static std::map<std::string, Tex*> gIconCache;
void clearIconCache() { gIconCache.clear(); }

Tex* findIcon(const std::string& n) {
    std::string key = modCurrent() + "|" + n;
    auto it = gIconCache.find(key);
    if (it != gIconCache.end()) return it->second;
    Tex* t = nullptr;
    for (std::string c : {"images/icons/icon-" + n + ".png", "images/icons/icon_" + n + ".png", "images/icons/" + n + ".png"}) {
        std::string p = modFind(c);
        if (!p.empty() && (t = getTex(p))) break;
    }
    if (!t) t = getTex("assets/gfx/icons/icon_" + n + ".png");
    gIconCache[key] = t;
    return t;
}

// ------------------------------------------------------------ escenarios
static void readPair(const json& j, const char* k, float& x, float& y) {
    if (j.contains(k) && j[k].is_array() && j[k].size() >= 2 && j[k][0].is_number() && j[k][1].is_number()) {
        x = j[k][0].get<float>();
        y = j[k][1].get<float>();
    }
}

StageDef stageDef(const std::string& n) {
    bool hideGf = false;
    // 1) stage de un mod. Con "layers" usa posiciones de pantalla (formato propio);
    //    sin "layers" (formato Psych Engine) o con stages/<n>.lua usa coordenadas de mundo con camara.
    std::string sp = modFind("stages/" + n + ".json");
    bool hasLua = !modFind("stages/" + n + ".lua").empty();
    json j;
    if (!sp.empty()) {
        std::vector<uint8_t> d = readFile(sp);
        j = json::parse(d.begin(), d.end(), nullptr, false);
    }
    if (j.is_object()) {
        try {
            hideGf = j.value("hide_girlfriend", false);
            if (j.contains("layers") && j["layers"].is_array() && !j["layers"].empty()) {
                StageDef sd;
                sd.gf = !hideGf;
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
                readPair(j, "bf", sd.bfX, sd.bfY);
                readPair(j, "opponent", sd.oppX, sd.oppY);
                readPair(j, "girlfriend", sd.gfX, sd.gfY);
                if (!sd.layers.empty()) return sd;
            }
        } catch (...) {
        }
    }
    if (hasLua || (j.is_object() && !j.contains("layers"))) {
        StageDef sd;
        sd.world = true;
        sd.bfX = 770, sd.bfY = 100, sd.gfX = 400, sd.gfY = 130, sd.oppX = 100, sd.oppY = 100;
        sd.zoom = 0.9f;
        if (j.is_object()) {
            try {
                sd.zoom = j.value("defaultZoom", 0.9f);
                sd.speed = j.value("camera_speed", 1.0f);
                hideGf = j.value("hide_girlfriend", false);
                readPair(j, "boyfriend", sd.bfX, sd.bfY);
                readPair(j, "girlfriend", sd.gfX, sd.gfY);
                readPair(j, "opponent", sd.oppX, sd.oppY);
                readPair(j, "camera_boyfriend", sd.camBf[0], sd.camBf[1]);
                readPair(j, "camera_opponent", sd.camOpp[0], sd.camOpp[1]);
                readPair(j, "camera_girlfriend", sd.camGf[0], sd.camGf[1]);
            } catch (...) {
            }
        }
        if (sd.zoom <= 0.05f) sd.zoom = 0.9f;
        sd.gf = !hideGf;
        return sd;
    }
    StageDef sd;
    if (n == "spooky") sd.layers = {"spooky_l0", "spooky_l1"}, sd.fg = "spooky_fg";
    else if (n == "rooftop") sd.layers = {"rooftop_l0", "rooftop_l1", "rooftop_l2", "rooftop_l3"};
    else if (n == "carlos") sd.layers = {"carlos_l0", "carlos_l1", "carlos_l2"}, sd.fg = "carlos_fg", sd.gf = false;
    else sd.layers = {"theater_l0", "theater_l1"}, sd.fg = "theater_fg";
    for (auto& l : sd.layers) l = "assets/gfx/stage_" + l + ".png";
    if (!sd.fg.empty()) sd.fg = "assets/gfx/stage_" + sd.fg + ".png";
    if (hideGf) sd.gf = false;
    return sd;
}

// ------------------------------------------------------------ objetos de Lua
void LuaObj::play(const std::string& n, bool force) {
    auto it = anims.find(n);
    if (it == anims.end()) return;
    if (!force && cur == n && !finished()) return;
    cur = n;
    t = 0;
}
bool LuaObj::finished() const {
    auto it = anims.find(cur);
    if (it == anims.end()) return true;
    return !it->second.loop && (int)(t * it->second.fps) >= (int)it->second.frames.size();
}

// ------------------------------------------------------------ texturas de nota
const NoteSkin* Play::noteSkin(const std::string& image) {
    if (image.empty()) return nullptr;
    auto it = noteSkins.find(image);
    if (it != noteSkins.end()) return it->second.get();
    auto& slot = noteSkins[image];
    std::string png = modFind("images/" + image + ".png"), xml = modFind("images/" + image + ".xml");
    if (png.empty() || xml.empty()) return nullptr;
    std::unique_ptr<NoteSkin> s(new NoteSkin());
    if (!s->atlas.load(xml, png, 1)) return nullptr;
    static const char* C[4] = {"purple", "blue", "green", "red"};
    auto first = [&](const std::string& prefix) -> const Frame* {
        auto v = s->atlas.anim(prefix, {});
        return v.empty() ? nullptr : v[0];
    };
    for (int i = 0; i < 4; i++) {
        std::string c = C[i];
        s->head[i] = first(c + "0");
        s->body[i] = first(c + " hold piece");
        s->tail[i] = first(c + " hold end");
        if (!s->tail[i] && i == 0) s->tail[i] = first("pruple end hold");  // errata del NOTE_assets original
    }
    slot = std::move(s);
    return slot.get();
}

// ------------------------------------------------------------ partida
Play::Play() = default;

Play::~Play() {
    if (scripts) scripts->call("onDestroy");
    scripts.reset();
    audioSoundStopAll();  // sonidos en bucle de los scripts
    audioStopSong();  // bloquea el mezclador antes de liberar la musica
    delete inst;
    delete voices;
    if (hudTarget) SDL_DestroyTexture(hudTarget);
}

double Play::beatAt(double t) const {
    const Seg* s = &segs[0];
    for (auto& g : segs)
        if (g.startMs <= t) s = &g;
    return s->startBeat + (t - s->startMs) * s->bpm / 60000.0;
}
double Play::bpmAt(double t) const {
    const Seg* s = &segs[0];
    for (auto& g : segs)
        if (g.startMs <= t) s = &g;
    return s->bpm;
}

// --- chart
static double num(const json& j, const char* k, double def) {
    return (j.contains(k) && j[k].is_number()) ? j[k].get<double>() : def;
}
static bool flag(const json& j, const char* k, bool def) {
    return (j.contains(k) && j[k].is_boolean()) ? j[k].get<bool>() : def;
}
static std::string jstr(const json& v) {
    if (v.is_string()) return v.get<std::string>();
    if (v.is_number() || v.is_boolean()) return v.dump();
    return "";
}

static void addEvents(std::vector<ChartEvent>& out, const json& sg) {
    if (!sg.contains("events") || !sg["events"].is_array()) return;
    for (auto& e : sg["events"]) {
        // [tiempo, [[nombre, v1, v2], ...]]
        if (!e.is_array() || e.size() < 2 || !e[0].is_number() || !e[1].is_array()) continue;
        for (auto& s : e[1]) {
            if (!s.is_array() || s.empty()) continue;
            out.push_back({e[0].get<double>(), jstr(s[0]), s.size() > 1 ? jstr(s[1]) : "", s.size() > 2 ? jstr(s[2]) : ""});
        }
    }
}

bool Play::load(const SongInfo& si, const std::string& d) {
    info = si;
    diff = d;
    modSetCurrent(si.modRoot);
    auto ci = si.charts.find(d);
    if (ci == si.charts.end()) return false;
    std::vector<uint8_t> data = readFile(ci->second);
    if (data.empty()) return false;
    json j = json::parse(data.begin(), data.end(), nullptr, false);
    if (j.is_discarded() || !j.is_object()) return false;
    json& sg = (j.contains("song") && j["song"].is_object()) ? j["song"] : j;
    if (!sg.contains("notes") || !sg["notes"].is_array()) return false;
    // Psych Engine 1.0: las lineas 0..3 son siempre del jugador, sin importar mustHitSection
    bool psychV1 = sg.contains("format") && sg["format"].is_string() &&
                   sg["format"].get<std::string>().rfind("psych_v1", 0) == 0;
    speed = num(sg, "speed", 1.0);
    if (speed <= 0.05) speed = 1.0;
    pxPerMs = 0.45 * speed;
    needsVoices = flag(sg, "needsVoices", true);
    double bpm = num(sg, "bpm", si.bpm);
    if (bpm <= 0) bpm = si.bpm > 0 ? si.bpm : 100;
    double time = 0, beat = 0;
    segs.push_back({0, bpm, 0});
    for (auto& sec : sg["notes"]) {
        if (!sec.is_object()) continue;
        double nb = num(sec, "bpm", 0.0);
        if (flag(sec, "changeBPM", false) && nb > 0 && nb != bpm) {
            bpm = nb;
            if (time == 0) segs[0].bpm = bpm;
            else segs.push_back({time, bpm, beat});
        }
        bool must = flag(sec, "mustHitSection", true);
        bool gfSec = flag(sec, "gfSection", false);
        bool altSec = flag(sec, "altAnim", false);
        sectionMustHit.push_back(must);
        sectionStart.push_back(time);
        if (sec.contains("sectionNotes") && sec["sectionNotes"].is_array()) {
            for (auto& n : sec["sectionNotes"]) {
                if (!n.is_array() || n.size() < 2 || !n[0].is_number() || !n[1].is_number()) continue;
                int lane = n[1].get<int>();
                if (lane == -1) {  // evento en formato antiguo
                    events.push_back({n[0].get<double>(), n.size() > 2 ? jstr(n[2]) : "", n.size() > 3 ? jstr(n[3]) : "",
                                      n.size() > 4 ? jstr(n[4]) : ""});
                    continue;
                }
                if (lane < 0 || lane > 7) continue;
                Note nt;
                nt.t = n[0].get<double>();
                nt.lane = lane % 4;
                nt.player = psychV1 ? lane < 4 : (lane < 4) == must;
                nt.len = n.size() > 2 && n[2].is_number() ? std::max(0.0, n[2].get<double>()) : 0;
                if (nt.len < 60) nt.len = 0;
                if (n.size() > 3 && n[3].is_string()) nt.type = n[3].get<std::string>();
                else if (n.size() > 3 && n[3].is_boolean() && n[3].get<bool>()) nt.type = "Alt Animation";
                if (nt.type.empty() && altSec && !nt.player) nt.type = "Alt Animation";
                nt.gfNote = nt.type == "GF Sing" || (gfSec && nt.player == must);
                nt.noAnim = nt.type == "No Animation";
                if (nt.type == "Hurt Note") {
                    nt.ignore = true;
                    nt.len = 0;
                }
                notes.push_back(nt);
            }
        }
        double steps = sec.contains("lengthInSteps") ? num(sec, "lengthInSteps", 16.0) : num(sec, "sectionBeats", 4.0) * 4.0;
        if (steps <= 0) steps = 16;
        time += steps / 4.0 * 60000.0 / bpm;
        beat += steps / 4.0;
    }
    std::stable_sort(notes.begin(), notes.end(), [](const Note& a, const Note& b) { return a.t < b.t; });
    // quitar notas duplicadas (mismo instante, misma linea): antes una de las dos siempre se fallaba
    {
        std::vector<Note> out;
        out.reserve(notes.size());
        for (auto& n : notes) {
            bool dup = false;
            for (size_t k = out.size(); k > 0 && n.t - out[k - 1].t < 2.0; k--)
                if (out[k - 1].lane == n.lane && out[k - 1].player == n.player) {
                    out[k - 1].len = std::max(out[k - 1].len, n.len);
                    dup = true;
                    break;
                }
            if (!dup) out.push_back(n);
        }
        notes.swap(out);
    }
    for (auto& n : notes) lastNoteEnd = std::max(lastNoteEnd, n.t + n.len);

    // eventos del chart y de events.json
    addEvents(events, sg);
    {
        std::string ev;
        std::string dir = ci->second.substr(0, ci->second.find_last_of('/') + 1);
        for (const char* nm : {"events.json", "Events.json"})
            if (ev.empty() && fileExists(dir + nm)) ev = dir + nm;
        if (!ev.empty()) {
            std::vector<uint8_t> ed = readFile(ev);
            json ej = json::parse(ed.begin(), ed.end(), nullptr, false);
            if (ej.is_object()) addEvents(events, (ej.contains("song") && ej["song"].is_object()) ? ej["song"] : ej);
        }
    }
    std::stable_sort(events.begin(), events.end(), [](const ChartEvent& a, const ChartEvent& b) { return a.t < b.t; });

    inst = audioOk() ? audioLoadOgg(si.inst) : nullptr;
    voices = (audioOk() && needsVoices && !si.voices.empty()) ? audioLoadOgg(si.voices) : nullptr;
    notesTex = getTex("assets/gfx/notes.png");
    uiTex = getTex("assets/gfx/ui.png");

    stage = stageDef(si.stage);
    for (auto& l : stage.layers) layerTex.push_back(getTex(l));
    if (!stage.fg.empty()) fgTex = getTex(stage.fg);
    defaultCamZoom = stage.zoom;
    cam[CAM_GAME].zoom = stage.zoom;
    camSpeed = stage.speed;

    if (!bf.load(si.p1, true)) {
        bf = Character();
        bf.load("bf", true);
    }
    if (!opp.load(si.p2, false)) {
        opp = Character();
        opp.load("dad", false);
    }
    bool oppIsGf = si.p2 == si.gfName || si.p2 == "gf";
    if (stage.gf && !oppIsGf) {
        hasGf = gf.load(si.gfName, false);
        if (!hasGf) {
            gf = Character();
            hasGf = gf.load("gf", false);
        }
    }
    placeCharacter(bf, 0);
    placeCharacter(opp, 1);
    if (hasGf) placeCharacter(gf, 2);
    iconBf = findIcon(bf.icon);
    iconOpp = findIcon(opp.icon);
    songPos = -crochet() * 4;

    for (int i = 0; i < 8; i++) strums[i] = {(i < 4 ? 40.f : 790.f) + (i % 4) * 112.f, strumY(), i < 4 ? 0.85f : 1.f, 0.f};
    worldOrder = {"~layers", "~gf", "~dad", "~bf", "~fg"};

    // camara inicial en mundo: sobre quien canta primero
    if (stage.world) {
        updateCamera(1000.f);
        scrollX = camTargetX - GW / 2.f;
        scrollY = camTargetY - GH / 2.f;
    }

    scripts.reset(new Scripts(*this));
    scripts->loadForSong();
    scripts->call("onCreate");
    for (auto& e : events)
        if (!e.name.empty()) scripts->call("onEventPushed", {e.name, e.v1, e.v2, e.t});
    bool moved = false;
    for (auto& e : events) {
        if (e.name.empty()) continue;
        double early = scripts->callNumber("eventEarlyTrigger", {e.name, e.v1, e.v2, e.t});
        if (early != 0) e.t -= early, moved = true;
    }
    if (moved) std::stable_sort(events.begin(), events.end(), [](const ChartEvent& a, const ChartEvent& b) { return a.t < b.t; });
    scripts->call("onCreatePost");
    return true;
}

void Play::placeCharacter(Character& c, int which) {
    // gf como oponente (tutorial) se coloca donde va gf
    bool oppIsGf = which == 1 && (info.p2 == info.gfName || info.p2 == "gf");
    if (stage.world) {
        float px = which == 0 ? stage.bfX : (which == 1 && !oppIsGf) ? stage.oppX : stage.gfX;
        float py = which == 0 ? stage.bfY : (which == 1 && !oppIsGf) ? stage.oppY : stage.gfY;
        // Psych: x,y = esquina superior izquierda del frame de reposo, mas "position" del personaje
        c.ax = px + c.posX + c.refW / 2;
        c.ay = py + c.posY + c.refH;
    } else {
        c.ax = which == 0 ? stage.bfX : (which == 1 && !oppIsGf) ? stage.oppX : stage.gfX;
        c.ay = which == 0 ? stage.bfY : (which == 1 && !oppIsGf) ? stage.oppY : stage.gfY;
    }
}

Character& Play::charByName(const std::string& n) {
    std::string s = n;
    for (auto& c : s) c = (char)tolower((unsigned char)c);
    if (s == "dad" || s == "opponent" || s == "1") return opp;
    if (s == "gf" || s == "girlfriend" || s == "2") return gf;
    return bf;
}

bool Play::changeCharacter(int which, const std::string& name) {
    Character& c = which == 0 ? bf : which == 1 ? opp : gf;
    if (which == 2 && !hasGf) return false;
    Character probe;
    if (!probe.load(name, which == 0)) return false;
    float alpha = c.alpha;
    bool vis = c.visible;
    c = Character();
    c.load(name, which == 0);
    c.alpha = alpha;
    c.visible = vis;
    placeCharacter(c, which);
    if (which == 0) iconBf = findIcon(c.icon);
    if (which == 1) iconOpp = findIcon(c.icon);
    return true;
}

LuaObj* Play::obj(const std::string& tag) {
    auto it = objs.find(tag);
    return it == objs.end() ? nullptr : it->second.get();
}
void Play::removeObj(const std::string& tag) {
    objs.erase(tag);
    for (auto* v : {&worldOrder, &hudOrder, &otherOrder}) v->erase(std::remove(v->begin(), v->end(), tag), v->end());
}

void Play::debugPrint(const std::string& s) {
    SDL_Log("[lua] %s", s.c_str());
    debugLines.push_back({s, 6.f});
    if (debugLines.size() > 8) debugLines.erase(debugLines.begin());
}

// --- entrada
double Play::predictPos() const {
    if (state != PState::PLAYING && state != PState::COUNTDOWN) return songPos;
    double e = (double)(SDL_GetPerformanceCounter() - frameStart) / SDL_GetPerformanceFrequency() * 1000.0;
    return songPos + std::min(e, 40.0);
}

void Play::addRating(int k) {
    ratings.push_back({k, 0.f, combo});
    if (ratings.size() > 4) ratings.erase(ratings.begin());
}

void Play::hitNote(Note& n, double d) {
    int lane = n.lane;
    int id = (int)(&n - notes.data());
    n.hit = true;
    if (n.type == "Hurt Note") {
        health = std::max(0.f, health - (n.missHealth > -99.f ? n.missHealth : 0.3f));
        combo = 0;
        misses++;
        score -= 100;
        if (sfxMiss) audioPlaySfx(sfxMiss, 0.6f);
        bf.play("hurt");
        scripts->call("goodNoteHit", {id, lane, n.type, false});
        updateScore(true);
        return;
    }
    int k = d <= 45 ? 0 : d <= 90 ? 1 : d <= 135 ? 2 : 3;
    static const int sc[4] = {350, 200, 100, 50};
    static const float hp[4] = {0.045f, 0.025f, 0.0f, -0.02f};
    static const double ac[4] = {1.0, 0.75, 0.5, 0.25};
    n.holding = n.len > 0;
    cnt[k]++;
    hits++;
    score += sc[k];
    health = std::max(0.f, std::min(2.f, health + (n.hitHealth > -99.f ? n.hitHealth : hp[k])));
    accSum += ac[k];
    accTotal++;
    combo++;
    maxCombo = std::max(maxCombo, combo);
    addRating(k);
    strumAnim[4 + lane] = 2;
    strumAnimT[4 + lane] = 0.16f;
    if (!n.noAnim) {
        Character& c = (n.gfNote && hasGf) ? gf : bf;
        std::string a = std::string("sing") + DN4[lane];
        if (n.type == "Alt Animation" && c.has(a + "-alt")) a += "-alt";
        c.play(a);
        if (n.type == "Hey!") {
            bf.playSpecial("hey", 0.6f);
            if (hasGf) gf.playSpecial("cheer", 0.6f);
        }
    }
    audioSetVoiceVolume(1.f);
    scripts->call("goodNoteHit", {id, lane, n.type, false});
    scripts->call("onRecalculateRating");
    updateScore(false);
}

void Play::press(int lane) {
    held[lane] = true;
    if (state != PState::PLAYING || substatePause || !dialogue.empty()) return;
    if (scripts->call("onKeyPressPre", {lane})) return;
    scripts->call("onKeyPress", {lane});
    double now = predictPos();
    Note *best = nullptr, *hurt = nullptr;
    for (auto& n : notes) {
        if (n.t - now > 170) break;
        if (!n.player || n.lane != lane || n.hit || n.miss) continue;
        if (std::fabs(n.t - now) <= 170) {
            if (n.type == "Hurt Note") {
                if (!hurt) hurt = &n;
                continue;
            }
            best = &n;
            break;
        }
    }
    if (!best) best = hurt;
    if (best) {
        scripts->call("goodNoteHitPre", {(int)(best - notes.data()), best->lane, best->type, false});
        hitNote(*best, std::fabs(best->t - now));
    } else {
        strumAnim[4 + lane] = 1;
        scripts->call("onGhostTap", {lane});
        if (!gSet.ghost) {
            health = std::max(0.f, health - 0.04f);
            score -= 10;
            combo = 0;
            misses++;
            audioSetVoiceVolume(0.f);
            if (sfxMiss) audioPlaySfx(sfxMiss, 0.5f);
            scripts->call("noteMissPress", {lane});
        }
    }
}
void Play::release(int lane) {
    bool was = held[lane];
    held[lane] = false;
    if (strumAnim[4 + lane] == 1) strumAnim[4 + lane] = 0;
    if (was && state == PState::PLAYING && !substatePause && !scripts->call("onKeyReleasePre", {lane}))
        scripts->call("onKeyRelease", {lane});
}
void Play::releaseAll() {
    for (int i = 0; i < 4; i++) {
        held[i] = false;
        if (strumAnim[4 + i] == 1) strumAnim[4 + i] = 0;
    }
}

void Play::doMiss(Note& n) {
    n.miss = true;
    n.holding = false;
    combo = 0;
    misses++;
    accTotal++;
    score -= 10;
    health = std::max(0.f, health - (n.missHealth > -99.f ? n.missHealth : 0.06f));
    audioSetVoiceVolume(0.f);
    if (sfxMiss) audioPlaySfx(sfxMiss, 0.6f);
    if (!n.noAnim) {
        Character& c = (n.gfNote && hasGf) ? gf : bf;
        std::string a = std::string("sing") + DN4[n.lane] + "miss";
        if (c.has(a)) c.play(a);
        else c.play(std::string("sing") + DN4[n.lane]);
    }
    scripts->call("noteMiss", {(int)(&n - notes.data()), n.lane, n.type, false});
    scripts->call("onRecalculateRating");
    updateScore(true);
}

void Play::opponentHit(Note& n) {
    scripts->call("opponentNoteHitPre", {(int)(&n - notes.data()), n.lane, n.type, false});
    n.hit = true;
    n.holding = n.len > 0;
    if (!n.noAnim) {
        Character& c = (n.gfNote && hasGf) ? gf : opp;
        std::string a = std::string("sing") + DN4[n.lane];
        if (n.type == "Alt Animation" && c.has(a + "-alt")) a += "-alt";
        c.play(a);
    }
    strumAnim[n.lane] = 2;
    strumAnimT[n.lane] = 0.16f;
    audioSetVoiceVolume(1.f);
    scripts->call("opponentNoteHit", {(int)(&n - notes.data()), n.lane, n.type, false});
}

void Play::onBeat(int beat) {
    auto danceIf = [&](Character& c, int every) {
        if (!c.ok || c.special > 0) return;
        if (c.singing() && c.holdTimer < c.singDur * (float)(crochet() / 4000.0)) return;
        if (c.hasDanceLR) c.dance();
        else if (beat % every == 0) c.dance();
    };
    danceIf(bf, 2);
    danceIf(opp, 2);
    if (hasGf && gfSpeed > 0 && beat % gfSpeed == 0) danceIf(gf, 1);
    iconBump = 1.f;
    if (beat > 0 && beat % 4 == 0 && !stage.world) camZoom = 1.03f;
    if (beat > 0 && beat % 4 == 0 && stage.world) cam[CAM_GAME].zoom += 0.015f;
}

void Play::triggerEvent(const std::string& name, const std::string& v1, const std::string& v2, double t) {
    auto f = [](const std::string& s, double def) {
        char* end = nullptr;
        double v = strtod(s.c_str(), &end);
        return end == s.c_str() ? def : v;
    };
    if (name == "Hey!") {
        double dur = f(v2, 0.6);
        std::string who = v1;
        for (auto& c : who) c = (char)tolower((unsigned char)c);
        if (who != "bf" && who != "boyfriend" && who != "0" && hasGf) gf.playSpecial("cheer", (float)dur);
        if (who != "gf" && who != "girlfriend" && who != "1") bf.playSpecial("hey", (float)dur);
    } else if (name == "Set GF Speed") {
        gfSpeed = std::max(1, (int)f(v1, 1));
    } else if (name == "Add Camera Zoom") {
        float zg = (float)f(v1, 0.015), zh = (float)f(v2, 0.03);
        if (stage.world) cam[CAM_GAME].zoom += zg;
        else camZoom += zg;
        cam[CAM_HUD].zoom += zh;
    } else if (name == "Play Animation") {
        Character& c = v2.empty() ? opp : charByName(v2);
        if (c.has(v1)) c.playSpecial(v1, c.animLength(v1));
    } else if (name == "Screen Shake") {
        const std::string* vals[2] = {&v1, &v2};
        for (int i = 0; i < 2; i++) {
            size_t comma = vals[i]->find(',');
            if (comma == std::string::npos) continue;
            float dur = (float)f(vals[i]->substr(0, comma), 0), in = (float)f(vals[i]->substr(comma + 1), 0);
            if (dur > 0 && in != 0) cam[i == 0 ? CAM_GAME : CAM_HUD].shake(in, dur);
        }
    } else if (name == "Change Scroll Speed") {
        double target = speed * f(v1, 1), dur = f(v2, 0);
        speedFrom = pxPerMs / 0.45;
        speedTo = target;
        speedDur = std::max(0.0, dur);
        speedT = 0;
        if (speedDur <= 0) pxPerMs = 0.45 * target;
    } else if (name == "Change Character") {
        std::string who = v1;
        for (auto& c : who) c = (char)tolower((unsigned char)c);
        int which = (who == "gf" || who == "girlfriend" || who == "2") ? 2 : (who == "dad" || who == "opponent" || who == "1") ? 1 : 0;
        changeCharacter(which, v2);
    } else if (name == "Camera Follow Pos") {
        camLocked = !v1.empty() || !v2.empty();
        if (camLocked) camTargetX = (float)f(v1, 0), camTargetY = (float)f(v2, 0);
    }
    scripts->call("onEvent", {name, v1, v2, t});
}

void Play::startCountdown() {
    if (countdownStarted) return;
    countdownStarted = true;
    countdownHeld = false;
    lastCountBeat = -100;
    songPos = -crochet() * 4;
    scripts->call("onCountdownStarted");
}

void Play::endSong() {
    if (state == PState::DONE) return;
    endRequested = true;
}

void Play::updateCamera(float dt) {
    if (!stage.world) return;
    // seccion actual -> a quien sigue la camara
    int sec = 0;
    while (sec + 1 < (int)sectionStart.size() && sectionStart[sec + 1] <= songPos) sec++;
    if (!camLocked && !sectionMustHit.empty()) {
        if (sectionMustHit[sec]) {
            camTargetX = bf.ax - 100 - bf.camX + stage.camBf[0];
            camTargetY = bf.ay - bf.refH / 2 - 100 + bf.camY + stage.camBf[1];
        } else {
            camTargetX = opp.ax + 150 + opp.camX + stage.camOpp[0];
            camTargetY = opp.ay - opp.refH / 2 - 100 + opp.camY + stage.camOpp[1];
        }
    }
    float k = std::min(1.f, dt * 2.4f * camSpeed);
    scrollX += (camTargetX - GW / 2.f - scrollX) * k;
    scrollY += (camTargetY - GH / 2.f - scrollY) * k;
}

// tweens, temporizadores, efectos de camara y objetos de los scripts
void Play::updateScripted(float dt) {
    if (!tweens.empty()) scripts->updateTweens(dt);
    for (size_t i = 0; i < timers.size();) {
        LuaTimer& tm = timers[i];
        tm.t += dt;
        if (tm.t < tm.dur) {
            i++;
            continue;
        }
        tm.t -= tm.dur;
        tm.done++;
        std::string tag = tm.tag;
        int done = tm.done, loops = tm.loops;
        int left = loops > 0 ? loops - done : -1;
        auto fn = tm.fn;
        if (loops > 0 && done >= loops) timers.erase(timers.begin() + i);
        else i++;
        // el callback puede crear o cancelar temporizadores
        if (fn) fn(done);
        else scripts->call("onTimerCompleted", {tag, done, left});
    }
    for (auto& it : objs)
        if (!it.second->cur.empty()) it.second->t += dt;
    for (int i = 0; i < 3; i++) {
        Camera& c = cam[i];
        if (c.shakeT > 0) c.shakeT -= dt;
        if (c.flashT > 0) c.flashT -= dt;
        if (c.fadeT > 0) c.fadeT -= dt;
        float base = i == CAM_GAME ? defaultCamZoom : 1.f;
        bool tweened = false;
        for (auto& tw : tweens)
            if (tw.prop == "zoom" && tw.obj == (i == 0 ? "camGame" : i == 1 ? "camHUD" : "camOther")) tweened = true;
        if (!tweened && i != CAM_OTHER) c.zoom += (base - c.zoom) * std::min(1.f, dt * 3.f);
    }
    if (speedDur > 0) {
        speedT += dt;
        double k = std::min(1.0, speedT / speedDur);
        pxPerMs = 0.45 * (speedFrom + (speedTo - speedFrom) * k);
        if (k >= 1.0) speedDur = 0;
    }
    std::vector<std::string> ended;
    for (auto& s : sounds)
        if (!audioSoundAlive(s.second)) ended.push_back(s.first);
    for (auto& tag : ended) sounds.erase(tag);
    for (auto& tag : ended) scripts->call("onSoundFinished", {tag});
    for (auto& l : debugLines) l.second -= dt;
    debugLines.erase(std::remove_if(debugLines.begin(), debugLines.end(),
                                    [](const std::pair<std::string, float>& l) { return l.second <= 0; }),
                     debugLines.end());
}

void Play::update(float dt) {
    frameStart = SDL_GetPerformanceCounter();
    if (state == PState::PAUSED || state == PState::DONE || state == PState::DEAD) return;
    lastDt = dt;
    if (pendingResume) {
        pendingResume = false;
        resumeAfterCutscene();
    }
    if (!substate.empty()) {
        std::string name = substate;
        scripts->call("onCustomSubstateUpdate", {name, (double)dt});
        if (substate == name) scripts->call("onCustomSubstateUpdatePost", {name, (double)dt});
        if (substatePause) {
            updateScripted(dt);
            return;
        }
    }
    if (!dialogue.empty()) updateDialogue(dt);
    if (!countdownStarted && !countdownHeld) {
        if (scripts->call("onStartCountdown")) countdownHeld = true;  // cinematica: espera startCountdown()
        else startCountdown();
    }
    scripts->frameStart(dt);
    scripts->call("onUpdate", {(double)dt});
    updateScripted(dt);
    for (Character* c : {&bf, &opp, &gf})
        if (c->ok) c->update(dt);
    for (auto& r : ratings) r.age += dt;
    camZoom += (1.f - camZoom) * std::min(1.f, dt * 5.f);
    iconBump = std::max(0.f, iconBump - dt * 4.f);
    updateCamera(dt);
    if (countdownShow > 0) countdownShow -= dt;
    if (resumeGrace > 0) resumeGrace -= dt;

    if (!countdownStarted) {  // esperando a que el script arranque la cuenta
        if (endRequested) {
            state = PState::DONE;
            finished = true;
            return;
        }
        scripts->call("onUpdatePost", {(double)dt});
        return;
    }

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
            for (Character* c : {&bf, &opp, &gf}) if (c->ok && c->special <= 0) c->dance();
            scripts->call("onCountdownTick", {k});
        }
        if (songPos >= 0) {
            state = PState::PLAYING;
            if (audioOk() && !gHeadless && inst) {
                audioPlaySong(inst, voices);
                audioStarted = true;
            } else {
                audioStarted = false;
            }
            scripts->call("onSongStart");
        }
    }
    if (state == PState::PLAYING) {
        int step = (int)std::floor(beatAt(songPos) * 4.0);
        if (step != lastStep) {
            lastStep = step;
            scripts->setGlobal("curStep", step);
            scripts->setGlobal("curBpm", bpmAt(songPos));
            scripts->setGlobal("crochet", crochet());
            scripts->setGlobal("stepCrochet", crochet() / 4.0);
            int sec = 0;
            while (sec + 1 < (int)sectionStart.size() && sectionStart[sec + 1] <= songPos) sec++;
            if (sec != lastSection) {
                lastSection = sec;
                scripts->setGlobal("curSection", sec);
                scripts->setGlobal("mustHitSection", !sectionMustHit.empty() && sectionMustHit[sec]);
                scripts->call("onSectionHit");
                scripts->call("onMoveCamera", {std::string(!sectionMustHit.empty() && sectionMustHit[sec] ? "boyfriend" : "dad")});
            }
            scripts->call("onStepHit");
            int beat = step >= 0 ? step / 4 : -((-step + 3) / 4);
            if (beat != lastBeat) {
                lastBeat = beat;
                onBeat(beat);
                scripts->setGlobal("curBeat", beat);
                scripts->call("onBeatHit");
            }
        }
        for (size_t i = 0; i < events.size(); i++) {
            if (events[i].t > songPos) break;
            if (events[i].fired) continue;
            events[i].fired = true;
            triggerEvent(events[i].name, events[i].v1, events[i].v2, events[i].t);
        }

        while (spawnIndex < notes.size() && notes[spawnIndex].t - songPos < 2000.0 / std::max(0.05, pxPerMs / 0.45)) {
            const Note& n = notes[spawnIndex];
            scripts->call("onSpawnNote", {(int)spawnIndex, n.lane, n.type, n.len > 0, n.t});
            spawnIndex++;
        }
        for (auto& n : notes) {
            if (n.t - songPos > 200) break;
            if (n.player) {
                if (autoplay && !n.ignore && !n.hit && !n.miss && songPos >= n.t) {
                    held[n.lane] = true;
                    scripts->call("goodNoteHitPre", {(int)(&n - notes.data()), n.lane, n.type, false});
                    hitNote(n, 0);
                    if (n.len <= 0) held[n.lane] = false;
                }
                if (!n.hit && !n.miss && songPos - n.t > 170) {
                    if (n.ignore) n.miss = true;
                    else doMiss(n);
                }
                if (n.hit && n.holding) {
                    if (songPos >= n.t + n.len - 30) {
                        n.holding = false;
                        n.done = true;
                        if (autoplay) held[n.lane] = false;
                        strumAnim[4 + n.lane] = held[n.lane] ? 1 : 0;
                    } else if (held[n.lane]) {
                        strumAnim[4 + n.lane] = 2;
                        strumAnimT[4 + n.lane] = 0.1f;
                        Character& c = (n.gfNote && hasGf) ? gf : bf;
                        if (!n.noAnim) {
                            c.play(std::string("sing") + DN4[n.lane], false);
                            c.holdTimer = 0;
                        }
                        health = std::min(2.f, health + 0.1f * dt);
                        audioSetVoiceVolume(1.f);
                    } else if (resumeGrace <= 0) {
                        n.holding = false;  // soltado antes de tiempo
                        health = std::max(0.f, health - 0.03f);
                        combo = 0;
                        audioSetVoiceVolume(0.f);
                    }
                }
            } else {
                if (!n.hit && !n.ignore && songPos >= n.t) opponentHit(n);
                if (n.hit && n.holding) {
                    if (songPos >= n.t + n.len) n.holding = false, n.done = true;
                    else {
                        ((n.gfNote && hasGf) ? gf : opp).holdTimer = 0;
                        strumAnimT[n.lane] = 0.1f;
                        strumAnim[n.lane] = 2;
                    }
                }
            }
        }
        // volver a reposo tras cantar
        float unit = (float)(crochet() / 4000.0);
        bool anyHeld = held[0] || held[1] || held[2] || held[3];
        if (bf.singing() && bf.holdTimer > unit * bf.singDur && !anyHeld) bf.dance();
        if (opp.singing() && opp.holdTimer > unit * opp.singDur) opp.dance();
        if (hasGf && gf.singing() && gf.holdTimer > unit * gf.singDur) gf.dance();
        if (health <= 0.f && !autoplay) {
            if (!scripts->call("onGameOver")) {
                state = PState::DEAD;
                releaseAll();
                audioPauseSong(true);
                for (auto& s : sounds) audioSoundPause(s.second, true);
                if (sfxMiss) audioPlaySfx(sfxMiss);
                scripts->call("onGameOverStart");
                return;
            }
        }
        // con audio, la cancion termina cuando termina la pista (antes se cortaba 2.5 s tras la ultima nota)
        bool songEnded = audioStarted ? audioSongFinished() : songPos > lastNoteEnd + 2500;
        if (!endHeld && (songEnded || endRequested)) {
            audioStopSong();
            audioStarted = false;
            if (scripts->call("onEndSong") && !endRequested) {
                endHeld = true;  // cinematica final: espera endSong()
            } else {
                endRequested = true;
            }
        }
        if (endRequested) {
            state = PState::DONE;
            audioStopSong();
            finished = true;
        }
    }
    for (int i = 0; i < 8; i++)
        if (strumAnimT[i] > 0 && (strumAnimT[i] -= dt) <= 0) strumAnim[i] = (i >= 4 && held[i - 4]) ? 1 : 0;
    scripts->call("onUpdatePost", {(double)dt});
}

void Play::updateScore(bool miss) {
    if (!scripts->call("preUpdateScore", {miss})) scripts->call("onUpdateScore", {miss});
}

std::string Play::ratingLabel() const {
    if (!ratingName.empty()) return ratingName;
    if (!accTotal) return "?";
    double p = ratingPct >= 0 ? ratingPct : accuracy() / 100.0;
    static const std::pair<double, const char*> t[] = {{0.2, "You Suck!"}, {0.4, "Shit"}, {0.5, "Bad"}, {0.6, "Bruh"},
        {0.69, "Meh"}, {0.7, "Nice"}, {0.8, "Good"}, {0.9, "Great"}, {1.0, "Sick!"}};
    for (auto& r : t)
        if (p < r.first) return r.second;
    return "Perfect!!";
}
std::string Play::ratingCombo() const {
    if (!ratingFC.empty()) return ratingFC;
    if (!hits) return "";
    if (misses) return misses < 10 ? "SDCB" : "Clear";
    if (cnt[2] || cnt[3]) return "FC";
    return cnt[1] ? "GFC" : "SFC";
}

void Play::resumeAfterCutscene() {
    if (endHeld) endSong();
    else startCountdown();
}

void Play::openSubstate(const std::string& name, bool pauseGame) {
    if (!substate.empty()) closeSubstate();
    substate = name;
    substatePause = pauseGame;
    if (pauseGame) {
        releaseAll();
        if (audioStarted) audioPauseSong(true);
    }
    scripts->setGlobal("customSubstateName", name);
    scripts->call("onCustomSubstateCreate", {name});
    if (substate == name) scripts->call("onCustomSubstateCreatePost", {name});
}
bool Play::closeSubstate() {
    if (substate.empty()) return false;
    std::string name = substate;
    substate.clear();  // antes del callback: evita reentrar
    if (substatePause) {
        substatePause = false;
        resumeGrace = 0.5f;
        if (audioStarted) audioPauseSong(false);
    }
    scripts->call("onCustomSubstateDestroy", {name});
    for (auto& tag : substateObjs) removeObj(tag);
    substateObjs.clear();
    scripts->setGlobal("customSubstateName", "");
    return true;
}

bool Play::startDialogue(const std::string& file) {
    if (file.find("..") != std::string::npos) return false;
    std::string path = modFind("data/" + info.slug + "/" + file + ".json");
    if (path.empty()) path = modFind(file + ".json");
    if (path.empty()) return false;
    std::vector<uint8_t> d = readFile(path);
    nlohmann::json j = nlohmann::json::parse(d.begin(), d.end(), nullptr, false, true);
    if (!j.is_object() || !j.contains("dialogue") || !j["dialogue"].is_array()) return false;
    std::vector<DialogueLine> lines;
    for (auto& it : j["dialogue"]) {
        if (!it.is_object() || lines.size() >= 500) continue;
        DialogueLine l;
        if (it.contains("portrait") && it["portrait"].is_string()) l.who = it["portrait"].get<std::string>();
        if (it.contains("text") && it["text"].is_string()) l.text = it["text"].get<std::string>().substr(0, 600);
        if (it.contains("speed") && it["speed"].is_number()) l.speed = (float)std::max(0.0, std::min(0.5, it["speed"].get<double>()));
        lines.push_back(l);
    }
    if (lines.empty()) return false;
    dialogue = std::move(lines);
    dialogueLine = 0;
    dialogueT = 0;
    if (!countdownStarted) countdownHeld = true;
    return true;
}

void Play::updateDialogue(float dt) {
    dialogueT += dt;
    auto pressed = [](const char* k) { return inputKeyJustPressed(k); };
    bool next = gTap.valid || pressed("return") || pressed("space") || pressed("z") || pressed("pad:a") || pressed("left") ||
                pressed("down") || pressed("up") || pressed("right");
    bool skip = pressed("backspace") || pressed("pad:b");
    if (skip) {
        scripts->call("onSkipDialogue", {(int)dialogueLine});
        dialogueLine = dialogue.size();
    } else if (next && dialogueT > 0.15f) {
        DialogueLine& l = dialogue[dialogueLine];
        if (l.speed > 0 && dialogueT / l.speed < l.text.size()) dialogueT = l.speed * l.text.size() + 0.16f;  // mostrar entera
        else {
            dialogueLine++;
            dialogueT = 0;
            if (dialogueLine < dialogue.size()) scripts->call("onNextDialogue", {(int)dialogueLine});
        }
    }
    if (dialogueLine >= dialogue.size()) {
        dialogue.clear();
        resumeAfterCutscene();
    }
}

void Play::drawDialogue() {
    if (dialogue.empty() || dialogueLine >= dialogue.size()) return;
    const DialogueLine& l = dialogue[dialogueLine];
    size_t n = l.speed > 0 ? std::min(l.text.size(), (size_t)(dialogueT / l.speed)) : l.text.size();
    fillRect(60, 430, GW - 120, 260, 0, 0, 0, 215);
    strokeRect(60, 430, GW - 120, 260, 4, 255, 255, 255, 230);
    drawText(l.who, 90, 450, 2.2f, 255, 220, 90, 1, 0);
    // ajuste de linea por palabras
    std::string line, word;
    float y = 500;
    for (size_t i = 0; i <= n; i++) {
        char c = i < n ? l.text[i] : '\n';
        if (c != ' ' && c != '\n') {
            word += c;
            continue;
        }
        if (!line.empty() && textWidth(line + " " + word, 1.9f) > GW - 190) {
            drawText(line, 90, y, 1.9f);
            y += 36;
            line = word;
        } else line += (line.empty() ? "" : " ") + word;
        word.clear();
        if (c == '\n' && !line.empty()) {
            drawText(line, 90, y, 1.9f);
            y += 36;
            line.clear();
        }
        if (y > 650) break;
    }
}

void Play::pause(bool p) {
    if (p && (state == PState::PLAYING || state == PState::COUNTDOWN)) {
        if (scripts->call("onPause")) return;
        releaseAll();
        prevState = state;
        pausedDownscroll = gSet.downscroll;
        state = PState::PAUSED;
        optionsOpen = false;
        if (audioStarted) audioPauseSong(true);
        audioSoundPauseAll(true);
    } else if (!p && state == PState::PAUSED) {
        audioSoundPauseAll(false);
        state = prevState;
        if (audioStarted && !substatePause) audioPauseSong(false);
        // el modo downscroll pudo cambiar desde la pausa
        resumeGrace = 0.5f;
        if (pausedDownscroll != gSet.downscroll)
            for (int i = 0; i < 8; i++) strums[i].y = strumY();
        scripts->setGlobal("downscroll", gSet.downscroll);
        scripts->call("onResume");
    }
}

// ---------------------------------------------------------------- dibujo
void Play::drawStrum(int idx) {
    const Strum& s = strums[idx];
    SDL_Rect src{(idx % 4) * 64, strumAnim[idx] * 64, 64, 64};
    drawTex(notesTex, &src, s.x, s.y, 112, 112, s.alpha, false, false, s.angle);
}

// orden: primero todas las colas y encima todas las flechas (las notas largas tambien llevan flecha)
void Play::drawNotes() {
    bool down = gSet.downscroll;
    for (int pass = 0; pass < 2; pass++) {
        for (auto& n : notes) {
            int si = (n.player ? 4 : 0) + n.lane;
            const Strum& s = strums[si];
            double dist = (n.t - songPos) * pxPerMs;
            if (dist > (GH + 200) * 4) break;  // margen para notas con multSpeed < 1
            if (n.done || (n.hit && n.len <= 0)) continue;
            if (n.hit && !n.holding && songPos > n.t + n.len) continue;
            float alpha = n.alpha * std::min(1.f, s.alpha / (n.player ? 1.f : 0.85f));
            float x = s.x + n.offsetX;
            auto noteY = [&](double t) {
                float d = scrollDist(n, t);
                return s.y + n.offsetY + (down ? -d : d);
            };
            Uint8 cr = 255, cg = 255, cb = 255;
            if (n.type == "Hurt Note") cr = 120, cg = 20, cb = 20;
            if (pass == 0) {
                if (n.len <= 0) continue;
                double endT = n.t + n.len;
                double startT = (n.hit && n.holding) ? std::max(n.t, songPos) : n.t;
                float y0 = noteY(startT) + 56, y1 = noteY(endT) + 56;
                float top = std::min(y0, y1), bot = std::max(y0, y1);
                if (bot < -50 || top > GH + 50) continue;
                float a = alpha * (n.miss || (n.hit && !n.holding) ? 0.35f : 0.9f);
                float capH = std::min(22 * 1.75f, bot - top);
                float bw = 17 * 1.75f;
                float cx = x + 56 - bw / 2;
                const NoteSkin* sk = n.skin;
                if (sk && sk->body[n.lane] && sk->tail[n.lane]) {
                    const Frame *b = sk->body[n.lane], *t = sk->tail[n.lane];
                    float tw = b->w * 0.7f, th = std::min(t->h * 0.7f, bot - top), tx = x + 56 - tw / 2;
                    float bh = std::max(0.f, bot - top - th);
                    drawSkinNote(n, b, tx, down ? top + th : top, tw, bh, a, down);
                    drawSkinNote(n, t, tx, down ? top : bot - th, t->w * 0.7f, th, a, down);
                    continue;
                }
                // cada linea tiene su columna de color; la punta empieza en y=320 (318-319 es el borde del cuerpo)
                SDL_Rect body{n.lane * 64 + 23, 262, 17, 48}, cap{n.lane * 64 + 23, 320, 17, 22};
                float bodyH = std::max(0.f, bot - top - capH);
                if (!down) {
                    drawTex(notesTex, &body, cx, top, bw, bodyH, a, false, false, 0, cr, cg, cb);
                    drawTex(notesTex, &cap, cx, bot - capH, bw, capH, a, false, false, 0, cr, cg, cb);
                } else {
                    drawTex(notesTex, &body, cx, top + capH, bw, bodyH, a, false, false, 0, cr, cg, cb);
                    drawTex(notesTex, &cap, cx, top, bw, capH, a, false, true, 0, cr, cg, cb);
                }
            } else if (!n.hit) {
                float y = noteY(n.t);
                if (y < -130 || y > GH + 20) continue;
                float a = alpha * (n.miss ? 0.3f : 1.f);
                if (n.skin && n.skin->head[n.lane]) {
                    const Frame* f = n.skin->head[n.lane];
                    float w = f->w * 0.7f, h = f->h * 0.7f;
                    drawSkinNote(n, f, x + 56 - w / 2, y + 56 - h / 2, w, h, a, false);
                    continue;
                }
                SDL_Rect src{n.lane * 64, 192, 64, 64};
                drawTex(notesTex, &src, x, y, 112, 112, a, false, false, s.angle + n.angle, cr, cg, cb);
            }
        }
    }
}

void Play::drawSkinNote(const Note& n, const Frame* f, float x, float y, float w, float h, float alpha, bool flipY) {
    if (n.skin->atlas.pages.empty()) return;
    SDL_Rect src{f->x, f->y, f->w, f->h};
    double rot = n.len > 0 ? 0 : strums[(n.player ? 4 : 0) + n.lane].angle + n.angle;
    drawTex(n.skin->atlas.pages[0], &src, x, y, w, h, alpha, false, flipY, rot);
}

void Play::drawHud() {
    for (int i = 0; i < 8; i++) drawStrum(i);
    drawNotes();
    // barra de vida
    float bw = 600, bh = 20, bx = (GW - bw) / 2, by = gSet.downscroll ? 70.f : GH - 205.f;
    if (!showTouch && !gSet.downscroll) by = GH - 90.f;  // sin botones tactiles la barra baja
    float pos = bx + bw * (1.f - health / 2.f);
    if (healthBarVisible && healthBarAlpha > 0) {
        Uint8 a = (Uint8)(255 * std::min(1.f, healthBarAlpha));
        fillRect(bx - 6, by - 6, bw + 12, bh + 12, 0, 0, 0, a);
        fillRect(bx, by, bw, bh, opp.color.r, opp.color.g, opp.color.b, a);
        fillRect(pos, by, bx + bw - pos, bh, bf.color.r, bf.color.g, bf.color.b, a);
    }
    float isz = 96 * (1.f + 0.2f * iconBump);
    float cy = by + bh / 2;
    auto icon = [&](Tex* t, float cx, bool lose, bool flip, float a) {
        if (!t) return;
        int fs = t->h;
        SDL_Rect src{(lose && t->w >= 2 * fs) ? fs : 0, 0, fs, fs};
        drawTex(t, &src, cx - isz / 2, cy - isz / 2, isz, isz, a, flip);
    };
    if (iconVisible[0]) icon(iconBf, pos + 28, health < 0.4f, false, iconAlpha[0]);
    if (iconVisible[1]) icon(iconOpp, pos - 28, health > 1.6f, false, iconAlpha[1]);
    if (scoreVisible) {
        char buf[160];
        snprintf(buf, sizeof buf, "Puntos: %d   Fallos: %d   Precision: %.1f%%%s%.40s", score, misses,
                 ratingPct >= 0 ? ratingPct * 100.0 : accuracy(), ratingName.empty() ? "" : "   ", ratingName.c_str());
        drawText(hasScoreOverride ? scoreOverride : std::string(buf), GW / 2.f, by + (gSet.downscroll ? -52.f : 34.f), 1.7f,
                 255, 255, 255, 1, 1);
    }
    // calificaciones
    static const SDL_Rect rr[4] = {{8, 3, 144, 58}, {170, 3, 140, 58}, {356, 3, 88, 58}, {31, 67, 98, 58}};
    for (auto& r : ratings) {
        float a = r.age < 0.5f ? 1.f : std::max(0.f, 1.f - (r.age - 0.5f) / 0.4f);
        float rise = std::min(r.age, 0.25f) * 40.f;
        drawTex(uiTex, &rr[r.kind], 860, 300 - rise, rr[r.kind].w * 1.2f, rr[r.kind].h * 1.2f, a);
        if (r.combo >= 5) {
            std::string s = std::to_string(r.combo);
            float x0 = 860 + 20;
            static const int dx[10] = {167, 218, 264, 311, 359, 169, 216, 264, 312, 360};
            for (size_t i = 0; i < s.size(); i++) {
                int d = s[i] - '0';
                SDL_Rect src{dx[d], d < 5 ? 396 : 459, 34, 42};
                drawTex(uiTex, &src, x0 + i * 40, 372 - rise, 34, 42, a);
            }
        }
    }
    // cuenta regresiva
    if (countdownShow > 0 && countdownSprite >= 0) {
        static const SDL_Rect cr[3] = {{179, 67, 121, 58}, {337, 67, 126, 58}, {45, 132, 66, 58}};
        float a = std::min(1.f, countdownShow / 0.3f);
        drawTex(uiTex, &cr[countdownSprite], GW / 2.f - cr[countdownSprite].w * 1.5f, 250,
                cr[countdownSprite].w * 3.f, cr[countdownSprite].h * 3.f, a);
    }
}

void Play::drawTouchZones() {
    if (autoplay || !showTouch) return;
    float h = 140, y = GH - h;
    for (int i = 0; i < 4; i++) {
        SDL_Color c = LANE_COL[i];
        fillRect(i * 320.f, y, 320, h, c.r, c.g, c.b, held[i] ? 110 : 40);
        strokeRect(i * 320.f, y, 320, h, 2, 255, 255, 255, 70);
        if (gSet.downscroll) continue;  // ahi abajo ya estan los receptores
        SDL_Rect src{i * 64, held[i] ? 128 : 0, 64, 64};
        drawTex(notesTex, &src, i * 320.f + 115, y + 25, 90, 90, held[i] ? 1.f : 0.7f);
    }
}

void Play::drawTouchButtons() {
    if (autoplay || !showTouch) return;
    fillRect(GW - 100, 10, 90, 64, 0, 0, 0, 120);
    strokeRect(GW - 100, 10, 90, 64, 3, 255, 255, 255, 200);
    fillRect(GW - 72, 26, 14, 32, 255, 255, 255, 230);
    fillRect(GW - 48, 26, 14, 32, 255, 255, 255, 230);
    if (touchSpace) {
        fillRect(10, 250, 150, 150, 0, 0, 0, 110);
        strokeRect(10, 250, 150, 150, 3, 255, 255, 255, 180);
        drawText("SPACE", 85, 310, 2.2f, 255, 255, 255, 1, 1);
    }
}

// --- camaras
struct CamXf {
    float zoom, ox, oy;  // pantalla = (mundo - scroll*factor - centro)*zoom + centro + sacudida
};

static void shakeOffset(const Camera& c, float& x, float& y) {
    x = y = 0;
    if (c.shakeT <= 0) return;
    x = ((rand() % 2001) / 1000.f - 1.f) * c.shakeI * GW;
    y = ((rand() % 2001) / 1000.f - 1.f) * c.shakeI * GH;
}

void Play::drawLayer(Tex* t, float) {
    if (!t) return;
    float z = camZoom * cam[CAM_GAME].zoom / std::max(0.05f, stage.zoom);
    float sx, sy;
    shakeOffset(cam[CAM_GAME], sx, sy);
    drawTex(t, nullptr, (0 - GW / 2.f) * z + GW / 2.f + sx, (0 - GH / 2.f) * z + GH / 2.f + sy, GW * z, GH * z,
            cam[CAM_GAME].alpha);
}

void Play::drawChar(Character& c) {
    if (!c.ok || !c.visible) return;
    float sx, sy;
    shakeOffset(cam[CAM_GAME], sx, sy);
    float z = stage.world ? cam[CAM_GAME].zoom : camZoom * cam[CAM_GAME].zoom;
    float ox = c.ax, oy = c.ay;
    c.ax += sx / z - scrollX * (c.scrollFactor - 1.f) - scrollX;
    c.ay += sy / z - scrollY * (c.scrollFactor - 1.f) - scrollY;
    float a = c.alpha;
    c.alpha *= cam[CAM_GAME].alpha;
    c.draw(z);
    c.alpha = a;
    c.ax = ox;
    c.ay = oy;
}

void Play::drawObj(const LuaObj& o) {
    if (!o.visible || o.alpha <= 0) return;
    float zoom = 1, sx = 0, sy = 0, camA = 1;
    if (o.cam == CAM_GAME) {
        zoom = stage.world ? cam[CAM_GAME].zoom : camZoom * cam[CAM_GAME].zoom;
        shakeOffset(cam[CAM_GAME], sx, sy);
        sx -= scrollX * o.scrollX * zoom;
        sy -= scrollY * o.scrollY * zoom;
        camA = cam[CAM_GAME].alpha;
        if (!cam[CAM_GAME].visible) return;
    }
    auto X = [&](float x) { return o.cam == CAM_GAME ? (x - GW / 2.f) * zoom + GW / 2.f + sx : x; };
    auto Y = [&](float y) { return o.cam == CAM_GAME ? (y - GH / 2.f) * zoom + GH / 2.f + sy : y; };
    float a = o.alpha * camA;
    if (o.isText) {
        float sc = o.size / 16.f;
        std::vector<std::string> lines;
        std::string cur;
        for (char ch : o.text + "\n") {
            if (ch != '\n') {
                cur += ch;
                continue;
            }
            // ajuste de linea al ancho pedido
            while (o.width > 0 && textWidth(cur, sc) > o.width) {
                size_t cut = cur.size();
                while (cut > 1 && textWidth(cur.substr(0, cut), sc) > o.width) cut--;
                size_t sp = cur.rfind(' ', cut);
                if (sp != std::string::npos && sp > 0) cut = sp;
                lines.push_back(cur.substr(0, cut));
                cur.erase(0, cut + (cut < cur.size() && cur[cut] == ' ' ? 1 : 0));
            }
            lines.push_back(cur);
            cur.clear();
        }
        float tx = o.x;
        if (o.width > 0 && o.align == 1) tx += o.width / 2;
        if (o.width > 0 && o.align == 2) tx += o.width;
        for (size_t i = 0; i < lines.size(); i++)
            drawText(lines[i], X(tx), Y(o.y + i * o.size * 1.1f), sc * (o.cam == CAM_GAME ? zoom : 1.f), o.r, o.g, o.b, a, o.align,
                     o.border > 0);
        return;
    }
    const Frame* f = nullptr;
    Tex* tex = o.tex;
    float ax = 0, ay = 0;
    if (o.atlas) {
        auto it = o.anims.find(o.cur);
        if (it != o.anims.end() && !it->second.frames.empty()) {
            const LuaObj::Anim& an = it->second;
            int n = (int)an.frames.size(), fi = (int)(o.t * an.fps);
            fi = an.loop ? fi % n : std::min(fi, n - 1);
            f = an.frames[fi];
            ax = an.ox;
            ay = an.oy;
        } else if (!o.atlas->frames.empty()) {
            f = &o.atlas->frames[0];
        }
        int page = f ? f->page : 0;
        tex = page >= 0 && page < (int)o.atlas->pages.size() ? o.atlas->pages[page] : nullptr;
    }
    float fw = f ? (float)f->fw : o.w;
    float left = o.x - o.offX - ax, top = o.y - o.offY - ay;
    float dw = (f ? f->w : o.w) * std::fabs(o.scaleX), dh = (f ? f->h : o.h) * std::fabs(o.scaleY);
    bool flipX = o.flipX != (o.scaleX < 0), flipY = o.flipY != (o.scaleY < 0);
    float lx = 0, ly = 0;
    if (f) {
        lx = (flipX ? (fw + f->fx - f->w) : -f->fx) * std::fabs(o.scaleX);
        ly = -f->fy * std::fabs(o.scaleY);
    }
    float px = X(left + lx), py = Y(top + ly), pw = dw * zoom, ph = dh * zoom;
    if (px > GW + 200 || py > GH + 200 || px + pw < -200 || py + ph < -200) return;
    if (o.graphic) {
        Uint8 ga = (Uint8)(255 * std::min(1.f, a));
        if (o.blend == SDL_BLENDMODE_BLEND) fillRect(px, py, pw, ph, o.r, o.g, o.b, ga);
        else {
            SDL_SetRenderDrawBlendMode(gR, o.blend);
            SDL_SetRenderDrawColor(gR, o.r, o.g, o.b, ga);
            SDL_FRect rc{px, py, pw, ph};
            SDL_RenderFillRectF(gR, &rc);
        }
        return;
    }
    SDL_Rect src{f ? f->x : 0, f ? f->y : 0, f ? f->w : (tex ? tex->w : 0), f ? f->h : (tex ? tex->h : 0)};
    if (tex && tex->t) SDL_SetTextureBlendMode(tex->t, o.blend);
    drawTex(tex, &src, px, py, pw, ph, a, flipX, flipY, o.angle, o.r, o.g, o.b);
    if (tex && tex->t) SDL_SetTextureBlendMode(tex->t, SDL_BLENDMODE_BLEND);  // la textura se comparte
}

void Play::drawWorld() {
    if (!cam[CAM_GAME].visible) return;
    for (const std::string& id : worldOrder) {
        if (id == "~layers") {
            for (Tex* t : layerTex) drawLayer(t, 1);
        } else if (id == "~gf") {
            if (hasGf) drawChar(gf);
        } else if (id == "~dad") {
            drawChar(opp);
        } else if (id == "~bf") {
            drawChar(bf);
        } else if (id == "~fg") {
            drawLayer(fgTex, 1);
        } else if (LuaObj* o = obj(id)) {
            drawObj(*o);
        }
    }
}

void Play::drawCameraFx(const Camera& c) {
    if (c.fading) {
        float k = c.fadeDur > 0 ? 1.f - std::max(0.f, c.fadeT) / c.fadeDur : 1.f;
        float a = c.fadeIn ? 1.f - k : k;
        if (a > 0.004f) fillRect(0, 0, GW, GH, c.fadeColor.r, c.fadeColor.g, c.fadeColor.b, (Uint8)(255 * std::min(1.f, a)));
    }
    if (c.flashT > 0 && c.flashDur > 0)
        fillRect(0, 0, GW, GH, c.flash.r, c.flash.g, c.flash.b, (Uint8)(255 * std::min(1.f, c.flashT / c.flashDur)));
}

void Play::draw() {
    drawWorld();
    drawCameraFx(cam[CAM_GAME]);

    drawTouchZones();
    Camera& h = cam[CAM_HUD];
    auto hud = [&]() {
        for (const std::string& id : hudOrder) {
            LuaObj* o = id == "~hud" ? nullptr : obj(id);
            if (id == "~hud") drawHud();
            else if (o) drawObj(*o);
        }
        if (std::find(hudOrder.begin(), hudOrder.end(), "~hud") == hudOrder.end()) drawHud();
    };
    if (h.visible && h.alpha > 0) {
        float sx, sy;
        shakeOffset(h, sx, sy);
        bool transform = std::fabs(h.zoom - 1.f) > 0.002f || h.alpha < 0.999f || std::fabs(h.angle) > 0.01f || sx != 0 || sy != 0;
        if (transform && !hudTarget) {
            hudTarget = SDL_CreateTexture(gR, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, GW, GH);
            if (hudTarget) SDL_SetTextureBlendMode(hudTarget, SDL_BLENDMODE_BLEND);
        }
        SDL_Texture* prev = SDL_GetRenderTarget(gR);
        if (transform && hudTarget && SDL_SetRenderTarget(gR, hudTarget) == 0) {
            SDL_SetRenderDrawBlendMode(gR, SDL_BLENDMODE_NONE);
            SDL_SetRenderDrawColor(gR, 0, 0, 0, 0);
            SDL_RenderClear(gR);
            hud();
            SDL_SetRenderTarget(gR, prev);
            SDL_SetTextureAlphaMod(hudTarget, (Uint8)(255 * std::min(1.f, h.alpha)));
            SDL_FRect dst{GW / 2.f * (1 - h.zoom) + sx, GH / 2.f * (1 - h.zoom) + sy, GW * h.zoom, GH * h.zoom};
            SDL_RenderCopyExF(gR, hudTarget, nullptr, &dst, h.angle, nullptr, SDL_FLIP_NONE);
        } else {
            hud();
        }
    }
    drawCameraFx(h);
    for (const std::string& id : otherOrder)
        if (LuaObj* o = obj(id)) drawObj(*o);
    for (const std::string& id : substateObjs)
        if (LuaObj* o = obj(id)) drawObj(*o);
    drawCameraFx(cam[CAM_OTHER]);
    drawDialogue();
    drawTouchButtons();
    float y = 90;
    for (auto& l : debugLines) {
        drawText(l.first.size() > 90 ? l.first.substr(0, 90) : l.first, 12, y, 1.3f, 255, 240, 160, std::min(1.f, l.second), 0);
        y += 24;
    }
}
