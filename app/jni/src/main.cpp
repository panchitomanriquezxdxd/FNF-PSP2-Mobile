// FNF Mobile - motor para Android/SDL2 que lee los assets del ISO FNF_PS2.
// Este archivo: menus, opciones, controles y bucle principal. La partida esta en play.cpp.
#include <SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <sstream>

#include "audio.h"
#include "character.h"
#include "gfx.h"
#include "input.h"
#include "mods.h"
#include "play.h"
#include "script.h"
#include "third_party/json.hpp"

using nlohmann::json;

// ------------------------------------------------------------ ajustes
Settings gSet;
bool gHeadless = false;

static std::string settingsPath() {
    char* p = SDL_GetPrefPath("FNF", "FNFMobile");
    std::string s = p ? std::string(p) + "settings.cfg" : "settings.cfg";
    if (p) SDL_free(p);
    return s;
}
static void loadSettings() {
    bindingsDefault();
    FILE* f = fopen(settingsPath().c_str(), "r");
    if (!f) return;
    char k[64];
    int v;
    while (fscanf(f, "%63s %d", k, &v) == 2) {
        if (!strcmp(k, "offset")) gSet.offset = std::max(-300, std::min(300, v));
        else if (!strcmp(k, "downscroll")) gSet.downscroll = v != 0;
        else if (!strcmp(k, "ghost")) gSet.ghost = v != 0;
        else bindingsSet(k, v);
    }
    fclose(f);
}
static void saveSettings() {
    FILE* f = fopen(settingsPath().c_str(), "w");
    if (!f) return;
    fprintf(f, "offset %d\ndownscroll %d\nghost %d\n", gSet.offset, gSet.downscroll, gSet.ghost);
    bindingsSave(f);
    fclose(f);
}

// ------------------------------------------------------------ entrada de interfaz
static bool hit(float px, float py, float x, float y, float w, float h) {
    return px >= x && px <= x + w && py >= y && py <= y + h;
}
static bool tapIn(float x, float y, float w, float h) { return gTap.valid && hit(gTap.x, gTap.y, x, y, w, h); }

static bool gKeyNav = false;  // ultima entrada: teclado/mando (muestra el cursor y oculta lo tactil)
static std::vector<Nav> gNavQ;
static bool navPressed(Nav n) { return std::find(gNavQ.begin(), gNavQ.end(), n) != gNavQ.end(); }

// cursor de botones: cada boton dibujado se registra y las flechas saltan al mas cercano
struct Rc {
    float x, y, w, h;
};
static std::vector<Rc> gBtnPrev, gBtnCur;
static int gFocus = 0;
static bool gAccept = false;

static void moveFocus(Nav n) {
    if (gBtnPrev.empty()) return;
    gFocus = std::max(0, std::min((int)gBtnPrev.size() - 1, gFocus));
    const Rc& a = gBtnPrev[gFocus];
    float ax = a.x + a.w / 2, ay = a.y + a.h / 2, best = 1e9f;
    int pick = -1;
    for (int i = 0; i < (int)gBtnPrev.size(); i++) {
        const Rc& b = gBtnPrev[i];
        float dx = b.x + b.w / 2 - ax, dy = b.y + b.h / 2 - ay;
        float main = n == Nav::LEFT ? -dx : n == Nav::RIGHT ? dx : n == Nav::UP ? -dy : dy;
        float cross = std::fabs(n == Nav::LEFT || n == Nav::RIGHT ? dy : dx);
        if (main < 4) continue;
        float score = main + cross * 2.5f;
        if (score < best) best = score, pick = i;
    }
    if (pick >= 0) gFocus = pick;
}

// boton inmediato: dibuja y devuelve true si se toco o se acepto con teclado/mando
static bool button(const std::string& label, float x, float y, float w, float h, float scale = 2.4f,
                   bool sel = false) {
    int idx = (int)gBtnCur.size();
    gBtnCur.push_back({x, y, w, h});
    bool focus = gKeyNav && idx == gFocus;
    fillRect(x, y, w, h, 0, 0, 0, sel ? 200 : 140);
    if (focus) fillRect(x, y, w, h, 255, 220, 60, 90);
    strokeRect(x, y, w, h, focus ? 6 : 3, sel || focus ? 255 : 200, focus ? 255 : sel ? 220 : 200, focus ? 255 : sel ? 60 : 200, 255);
    drawText(label, x + w / 2, y + (h - 16 * scale) / 2, scale, 255, 255, 255, 1, 1);
    if (tapIn(x, y, w, h)) return true;
    if (focus && gAccept) {
        gAccept = false;
        return true;
    }
    return false;
}

// ------------------------------------------------------------ datos
static std::vector<SongInfo> gSongs;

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
    clearIconCache();
    modSetCurrent("");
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
        si.modRoot = ms.root;
        si.icon = ms.icon;
        si.charts = ms.charts;
        si.inst = ms.inst;
        si.voices = ms.voices;
        fillFromChart(si);
        gSongs.push_back(si);
    }
    for (auto& si : gSongs) {
        modSetCurrent(si.modRoot);
        if (si.icon.empty()) si.icon = Character::peekIcon(si.p2);
        si.title = asciiOnly(si.title);
        si.week = asciiOnly(si.week);
    }
    modSetCurrent("");
}

// ------------------------------------------------------------ sonidos globales
Pcm *sfxMiss, *sfxTick, *sfxIntro1, *sfxIntro2, *sfxGo;
static Pcm *sfxConfirm, *sfxCancel, *sfxScroll;

static void loadGlobals() {
    initFont();
    if (!audioOk()) return;
    sfxMiss = audioLoadWav("assets/sfx/miss.wav");
    sfxTick = audioLoadWav("assets/sfx/intro_tick.wav");
    sfxIntro1 = audioLoadWav("assets/sfx/intro1.wav");
    sfxIntro2 = audioLoadWav("assets/sfx/intro2.wav");
    sfxGo = audioLoadWav("assets/sfx/intro_go.wav");
    sfxConfirm = audioLoadWav("assets/sfx/confirm.wav");
    sfxCancel = audioLoadWav("assets/sfx/cancel.wav");
    sfxScroll = audioLoadWav("assets/sfx/scroll.wav");
}
static void sfx(Pcm* p) {
    if (p) audioPlaySfx(p);
}

// ------------------------------------------------------------ aplicacion
enum class Scene { TITLE, MENU, PLAY, RESULT };

static Scene gScene = Scene::TITLE;
static Play* gPlay = nullptr;
static int gSel = 0;
static int gDiffIdx = 1;
static bool gOptions = false;
static bool gControls = false;
static bool gModsOpen = false;
static int gModPage = 0;
static float gScroll = 0, gDragDy = 0, gPollT = 0;
static bool gEnsureVisible = true;
static float gTime = 0;
static std::vector<std::string> gDiffs;
static bool gRunning = true;
struct FInfo {
    float sx, sy, ly;
    bool list;
};
static std::map<SDL_FingerID, FInfo> gFInfo;
// resultados
static int rScore, rMiss, rCnt[4], rCombo;
static double rAcc;

// captura de una tecla/boton nuevo en la pantalla de controles
static struct {
    bool active = false, pad = false;
    int lane = 0, slot = 0;
} gCapture;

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

// ---- fuentes que mantienen pulsada una linea (dedo, tecla, boton): solo se suelta cuando no queda ninguna
struct Source {
    int lane;
    std::vector<std::string> names;  // nombres que ven los scripts
};
static std::map<long long, Source> gSources;
static const char* LANE_NAME[4] = {"left", "down", "up", "right"};
enum : long long { SRC_KEY = 1LL << 40, SRC_PAD = 2LL << 40, SRC_TOUCH = 3LL << 40 };

static void sourceUp(long long id) {
    auto it = gSources.find(id);
    if (it == gSources.end()) return;
    Source s = it->second;
    gSources.erase(it);
    for (auto& n : s.names) inputKeyEvent(n, false);
    if (s.lane < 0 || !gPlay) return;
    for (auto& o : gSources)
        if (o.second.lane == s.lane) return;
    gPlay->release(s.lane);
}
static void sourceDown(long long id, int lane, const std::string& name) {
    sourceUp(id);
    Source s{lane, {}};
    if (lane >= 0) s.names.push_back(LANE_NAME[lane]);
    if (!name.empty() && (s.names.empty() || s.names[0] != name)) s.names.push_back(name);
    gSources[id] = s;
    for (auto& n : s.names) inputKeyEvent(n, true);
    if (lane >= 0 && gPlay) gPlay->press(lane);
}
static void releaseSources() {
    while (!gSources.empty()) sourceUp(gSources.begin()->first);
    if (gPlay) gPlay->releaseAll();
}
static void pausePlay(bool p) {
    if (!gPlay) return;
    if (p) releaseSources();
    gPlay->pause(p);
}

static bool startPlay(int sel, const std::string& diff) {
    releaseSources();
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
        gScene = Scene::MENU;
        return false;
    }
    gPlay = p;
    gScene = Scene::PLAY;
    return true;
}

static void endPlay() {
    if (!gPlay) return;
    rScore = gPlay->score;
    rMiss = gPlay->misses;
    rCombo = gPlay->maxCombo;
    rAcc = gPlay->accuracy();
    for (int i = 0; i < 4; i++) rCnt[i] = gPlay->cnt[i];
    releaseSources();
    delete gPlay;  // libera la musica y los scripts
    gPlay = nullptr;
    modSetCurrent("");
}

static void leavePlay() {
    releaseSources();
    delete gPlay;
    gPlay = nullptr;
    modSetCurrent("");
    gScene = Scene::MENU;
    gEnsureVisible = true;
}

static void closeOptions() {
    gOptions = false;
    gControls = false;
    gCapture.active = false;
    if (gPlay) gPlay->optionsOpen = false;
    saveSettings();
}

static std::string keyLabel(SDL_Keycode k) {
    if (!k) return "-";
    std::string n = SDL_GetKeyName(k);
    for (auto& c : n) c = (char)toupper((unsigned char)c);
    return n.empty() ? "?" : n;
}

static void controlsPanel(float x, float y) {
    if (gCapture.active && gTap.valid) {  // un toque cancela la espera
        gCapture.active = false;
        gTap.valid = false;
    }
    fillRect(x, y, 1000, 560, 0, 0, 0, 225);
    strokeRect(x, y, 1000, 560, 4, 255, 255, 255, 230);
    drawText("CONTROLES", x + 500, y + 14, 3.f, 255, 220, 60, 1, 1);
    static const char* LN[4] = {"IZQUIERDA", "ABAJO", "ARRIBA", "DERECHA"};
    drawText("TECLADO", x + 385, y + 76, 1.6f, 200, 200, 200, 1, 1);
    drawText("MANDO", x + 770, y + 76, 1.6f, 200, 200, 200, 1, 1);
    for (int l = 0; l < 4; l++) {
        float ry = y + 105 + l * 70.f;
        drawText(LN[l], x + 24, ry + 18, 1.5f);
        for (int s = 0; s < 2; s++) {
            for (int pad = 0; pad < 2; pad++) {
                bool cap = gCapture.active && gCapture.lane == l && gCapture.slot == s && gCapture.pad == (pad == 1);
                std::string t = cap ? "..." : pad ? padName(gBind.pad[l][s]) : keyLabel(gBind.key[l][s]);
                float bx = x + 220 + pad * 385.f + s * 170.f;
                if (button(fitText(t, 150, 1.6f), bx, ry, 160, 56, 1.6f, cap) && !gCapture.active) {
                    gCapture.active = true;
                    gCapture.pad = pad == 1;
                    gCapture.lane = l;
                    gCapture.slot = s;
                }
            }
        }
    }
    drawText(gCapture.active ? (gCapture.pad ? "Pulsa un boton del mando (START o toque cancela)" : "Pulsa una tecla (ESC o toque cancela)")
                             : "El mando tambien usa sticks, LB/LT/RT/RB y START para pausar",
             x + 500, y + 400, 1.4f, 220, 220, 220, 1, 1);
    if (button("RESTAURAR", x + 180, y + 460, 300, 64, 2.2f) && !gCapture.active) bindingsDefault();
    if (button("VOLVER", x + 520, y + 460, 300, 64, 2.2f) && !gCapture.active) {
        gControls = false;
        saveSettings();
    }
}

static void optionsPanel(float x, float y) {
    if (gControls) {
        controlsPanel((GW - 1000) / 2.f, 80);
        return;
    }
    fillRect(x, y, 760, 500, 0, 0, 0, 215);
    strokeRect(x, y, 760, 500, 4, 255, 255, 255, 230);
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
    drawText("TECLADO / MANDO", x + 40, y + 340, 2.2f);
    if (button("CONTROLES", x + 510, y + 330, 220, 52, 2.f)) gControls = true;
    if (button("VOLVER", x + 230, y + 415, 300, 62, 2.4f)) closeOptions();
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
    drawText(gKeyNav ? "PULSA ENTER / A PARA EMPEZAR" : "TOCA LA PANTALLA PARA EMPEZAR", GW / 2.f, 610, 2.6f, 255, 255, 255, a, 1);
    drawText("Port Android - assets de FNF PS2", GW / 2.f, 680, 1.4f, 200, 200, 200, 1, 1);
    if (navPressed(Nav::BACK)) {
#ifdef __ANDROID__
        SDL_MinimizeWindow(SDL_RenderGetWindow(gR));
#else
        gRunning = false;
#endif
    }
    else if (gTap.valid || navPressed(Nav::ACCEPT) || navPressed(Nav::PAUSE)) {
        sfx(sfxConfirm);
        gScene = Scene::MENU;
        gEnsureVisible = true;
    }
}

static void selectSong(int i) {
    int n = (int)gSongs.size();
    gSel = ((i % n) + n) % n;
    refreshDiffs();
    gEnsureVisible = true;
    sfx(sfxScroll);
}
static void changeDiff(int d) {
    if (gDiffs.empty()) return;
    gDiffIdx = (gDiffIdx + d + (int)gDiffs.size()) % (int)gDiffs.size();
    sfx(sfxScroll);
}
static void playSelected() {
    if (!gDiffs.empty() && startPlay(gSel, gDiffs[gDiffIdx])) sfx(sfxConfirm);
}

static void openMods() {
    gModsOpen = true;
    gPollT = 0;
}

static void sceneMenu(float dt) {
    Tex* bg = getTex("assets/gfx/menu_bg.png");
    drawTex(bg, nullptr, 0, 0, GW, GH);
    fillRect(0, 0, GW, GH, 0, 0, 0, 90);
    if (gOptions) {
        optionsPanel((GW - 760) / 2.f, 120);
        return;
    }
    if (gModsOpen) {
        modsPanel(dt);
        return;
    }
    // teclado / mando
    for (Nav n : gNavQ) {
        if (n == Nav::UP) selectSong(gSel - 1);
        else if (n == Nav::DOWN) selectSong(gSel + 1);
        else if (n == Nav::LEFT) changeDiff(-1);
        else if (n == Nav::RIGHT) changeDiff(1);
        else if (n == Nav::OPTIONS) gOptions = true;
        else if (n == Nav::MODS) openMods();
        else if (n == Nav::BACK) {
            sfx(sfxCancel);
            gScene = Scene::TITLE;
        } else if (n == Nav::ACCEPT || n == Nav::PAUSE) {
            playSelected();
            return;
        }
    }
    drawText("MODO LIBRE", 60, 18, 3.f, 255, 255, 255);
    const float LX = 50, LY = 74, LW = 600, LH = 620, RH = 54;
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
                SDL_RenderSetClipRect(gR, nullptr);
                playSelected();
                return;
            }
            gSel = (int)i;
            refreshDiffs();
            sfx(sfxScroll);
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
    modSetCurrent(s.modRoot);
    Tex* ic = findIcon(s.icon);
    modSetCurrent("");
    if (ic) {
        int fs = ic->h;
        SDL_Rect src{0, 0, fs, fs};
        drawTex(ic, &src, 965 - 90, 90, 180, 180);
    }
    drawText(fitText(s.title, 520, 3.f), 965, 290, 3.f, 255, 255, 255, 1, 1);
    drawText(fitText(s.week, 330, 1.8f) + "  " + std::to_string(s.bpm) + " BPM", 965, 345, 1.8f, 220, 220, 220, 1, 1);
    std::string dn = gDiffs.empty() ? "N/D" : gDiffs[gDiffIdx];
    for (auto& c : dn) c = (char)toupper((unsigned char)c);
    // aqui los botones son solo tactiles: el teclado/mando usa las acciones de arriba
    bool keyNav = gKeyNav;
    gKeyNav = false;
    gAccept = false;
    if (button("<", 720, 410, 70, 60, 2.6f)) changeDiff(-1);
    if (button(">", 1140, 410, 70, 60, 2.6f)) changeDiff(1);
    drawText(dn, 965, 424, 2.8f, 255, 255, 255, 1, 1);
    bool play = button("JUGAR", 720, 500, 490, 80, 3.2f, true);
    if (button("OPCIONES", 720, 595, 157, 56, 1.5f)) gOptions = true;
    if (button("MODS", 887, 595, 157, 56, 1.8f)) openMods();
    if (button("TITULO", 1053, 595, 157, 56, 1.6f)) gScene = Scene::TITLE;
    gKeyNav = keyNav;
    if (gKeyNav)
        drawText("ENTER/A: jugar   < >: dificultad   O/Y: opciones   M/X: mods   ESC/B: titulo", GW / 2.f, 700, 1.1f, 255, 255, 255,
                 1, 1);
    if (play) playSelected();
}

// loadSong() de un script
static void switchSong(Play* p) {
    std::string name = p->wantSong, d = p->wantDiff, mod = p->info.mod;
    p->wantSong.clear();
    auto norm = [](std::string s) {
        for (char& c : s) c = c == ' ' ? '-' : (char)tolower((unsigned char)c);
        return s;
    };
    int found = -1;
    for (size_t i = 0; i < gSongs.size(); i++)
        if (norm(gSongs[i].slug) == norm(name) && (found < 0 || gSongs[i].mod == mod)) found = (int)i;
    if (found < 0) p->debugPrint("loadSong: no existe la cancion " + name);
    else {
        if (!gSongs[found].charts.count(d)) d = gSongs[found].charts.empty() ? p->diff : gSongs[found].charts.begin()->first;
        startPlay(found, d);
    }
}

static void scenePlay(float dt) {
    Play* p = gPlay;
    if (!p) { gScene = Scene::MENU; return; }
    p->showTouch = !gKeyNav;
    if (p->state == PState::PLAYING || p->state == PState::COUNTDOWN) {
        // boton de pausa
        if (tapIn(GW - 100, 10, 90, 64) && !p->autoplay) pausePlay(true);
        else if (navPressed(Nav::PAUSE)) pausePlay(true);
        else if (navPressed(Nav::RESET)) p->wantRestart = true;
    } else if (p->state == PState::PAUSED) {
        if (navPressed(Nav::BACK) || navPressed(Nav::PAUSE)) {
            if (gControls) {
                gControls = false;
                saveSettings();
            } else if (p->optionsOpen) closeOptions();
            else pausePlay(false);
            gNavQ.clear();
        }
    } else if (p->state == PState::DEAD) {
        if (navPressed(Nav::BACK)) p->wantQuit = true;
        if (navPressed(Nav::RESET)) p->wantRestart = true;
    }
    p->update(dt);
    p->draw();
    if (!p->wantSong.empty()) {
        switchSong(p);
        return;
    }
    if (p->finished) {
        endPlay();
        gScene = Scene::RESULT;
        return;
    }
    if (p->state == PState::PAUSED) {
        fillRect(0, 0, GW, GH, 0, 0, 0, 170);
        if (p->optionsOpen) {
            optionsPanel((GW - 760) / 2.f, 120);
        } else {
            drawText("PAUSA", GW / 2.f, 90, 5.f, 255, 255, 255, 1, 1);
            if (button("REANUDAR", GW / 2.f - 220, 220, 440, 76, 3.f, true)) pausePlay(false);
            if (button("REINICIAR", GW / 2.f - 220, 315, 440, 76, 3.f)) p->wantRestart = true;
            if (button("OPCIONES", GW / 2.f - 220, 410, 440, 76, 3.f)) p->optionsOpen = true;
            if (button("SALIR", GW / 2.f - 220, 505, 440, 76, 3.f)) p->wantQuit = true;
        }
    } else if (p->state == PState::DEAD) {
        fillRect(0, 0, GW, GH, 0, 0, 0, 190);
        drawText("GAME OVER", GW / 2.f, 120, 6.f, 255, 60, 60, 1, 1);
        if (button("REINTENTAR", GW / 2.f - 220, 300, 440, 80, 3.f, true)) p->wantRestart = true;
        if (button("SALIR", GW / 2.f - 220, 410, 440, 80, 3.f)) p->wantQuit = true;
    }
    if ((p->wantRestart || p->wantQuit) && p->state == PState::DEAD && p->scripts)
        p->scripts->call("onGameOverConfirm", {p->wantRestart});
    if (p->wantRestart) {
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
    if (button("CONTINUAR", GW / 2.f - 220, 560, 440, 80, 3.f, true) || navPressed(Nav::BACK)) leavePlay();
}

// ------------------------------------------------------------ eventos
static int laneAt(float x, float y) {
    if (hit(x, y, GW - 100, 10, 90, 64)) return -1;  // boton de pausa
    int l = (int)(x / 320.f);
    return std::max(0, std::min(3, l));
}

static bool inGame() {
    return gScene == Scene::PLAY && gPlay && (gPlay->state == PState::PLAYING || gPlay->state == PState::COUNTDOWN);
}

static void queueNav(Nav n) {
    if (gNavQ.size() < 16) gNavQ.push_back(n);
}

static void keyDown(const SDL_KeyboardEvent& k) {
    SDL_Keycode sym = k.keysym.sym;
    bool back = sym == SDLK_ESCAPE || sym == SDLK_AC_BACK;
    // volumen, multimedia y el gesto "atras" del telefono no son un teclado
    if (sym != SDLK_AC_BACK && sym != SDLK_VOLUMEUP && sym != SDLK_VOLUMEDOWN && sym != SDLK_MUTE && sym != SDLK_AUDIOMUTE &&
        sym != SDLK_AUDIOPLAY && sym != SDLK_AUDIONEXT && sym != SDLK_AUDIOPREV)
        gKeyNav = true;
    if (gCapture.active) {
        if (k.repeat) return;
        if (!back && !gCapture.pad) {
            SDL_Keycode old = gBind.key[gCapture.lane][gCapture.slot];
            for (auto& l : gBind.key)
                for (auto& s : l)
                    if (s == sym) s = old;  // intercambiar si ya estaba usada
            gBind.key[gCapture.lane][gCapture.slot] = sym;
        }
        if (back || !gCapture.pad) gCapture.active = false;
        return;
    }
    std::string name = SDL_GetKeyName(sym);
    for (auto& c : name) c = (char)tolower((unsigned char)c);
    if (inGame()) {
        if (k.repeat) return;
        int lane = back ? -1 : laneForKey(sym);
        sourceDown(SRC_KEY | (uint32_t)sym, lane, name);
        if (lane >= 0) return;
        bool dialogue = !gPlay->dialogue.empty();  // ahi ENTER pasa de linea y BORRAR lo salta
        if (back || (!dialogue && (sym == SDLK_RETURN || sym == SDLK_KP_ENTER || sym == SDLK_BACKSPACE))) queueNav(Nav::PAUSE);
        else if (sym == SDLK_r) queueNav(Nav::RESET);
        return;
    }
    bool dir = true;
    if (sym == SDLK_UP || sym == SDLK_w) queueNav(Nav::UP);
    else if (sym == SDLK_DOWN || sym == SDLK_s) queueNav(Nav::DOWN);
    else if (sym == SDLK_LEFT || sym == SDLK_a) queueNav(Nav::LEFT);
    else if (sym == SDLK_RIGHT || sym == SDLK_d) queueNav(Nav::RIGHT);
    else dir = false;
    if (dir || k.repeat) return;
    if (back || sym == SDLK_BACKSPACE) queueNav(Nav::BACK);
    else if (sym == SDLK_RETURN || sym == SDLK_KP_ENTER || sym == SDLK_SPACE) queueNav(Nav::ACCEPT);
    else if (sym == SDLK_o) queueNav(Nav::OPTIONS);
    else if (sym == SDLK_m) queueNav(Nav::MODS);
    else if (sym == SDLK_r) queueNav(Nav::RESET);
}

// direccion mantenida en los menus: repetir
static struct {
    int button = -1;
    Nav nav = Nav::UP;
    float t = 0;
} gRepeat;

static void padButton(int which, int b, bool down) {
    long long id = SRC_PAD | ((long long)(which & 0xFFFF) << 16) | b;
    if (*padScriptName(b)) inputKeyEvent(std::string("pad:") + padScriptName(b), down);  // gamepad* de los scripts
    if (!down) {
        sourceUp(id);
        if (gRepeat.button == b) gRepeat.button = -1;
        return;
    }
    gKeyNav = true;
    if (gCapture.active) {
        if (b == SDL_CONTROLLER_BUTTON_START) {
            gCapture.active = false;
        } else if (gCapture.pad) {
            int old = gBind.pad[gCapture.lane][gCapture.slot];
            for (auto& l : gBind.pad)
                for (auto& s : l)
                    if (s == b) s = old;
            gBind.pad[gCapture.lane][gCapture.slot] = b;
            gCapture.active = false;
        }
        return;
    }
    if (inGame()) {
        if (b == SDL_CONTROLLER_BUTTON_START) {
            queueNav(Nav::PAUSE);
            return;
        }
        // R3 / SELECT hacen de barra espaciadora para las mecanicas de los mods
        std::string name = (b == SDL_CONTROLLER_BUTTON_RIGHTSTICK || b == SDL_CONTROLLER_BUTTON_BACK) ? "space" : "";
        sourceDown(id, laneForPad(b), name);
        return;
    }
    Nav n;
    bool dir = true;
    switch (b) {
        case SDL_CONTROLLER_BUTTON_DPAD_UP: case PADV_LSTICK_UP: n = Nav::UP; break;
        case SDL_CONTROLLER_BUTTON_DPAD_DOWN: case PADV_LSTICK_DOWN: n = Nav::DOWN; break;
        case SDL_CONTROLLER_BUTTON_DPAD_LEFT: case PADV_LSTICK_LEFT: case SDL_CONTROLLER_BUTTON_LEFTSHOULDER: n = Nav::LEFT; break;
        case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: case PADV_LSTICK_RIGHT: case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: n = Nav::RIGHT; break;
        case SDL_CONTROLLER_BUTTON_A: n = Nav::ACCEPT, dir = false; break;
        case SDL_CONTROLLER_BUTTON_B: n = Nav::BACK, dir = false; break;
        case SDL_CONTROLLER_BUTTON_Y: n = Nav::OPTIONS, dir = false; break;
        case SDL_CONTROLLER_BUTTON_X: n = Nav::MODS, dir = false; break;
        case SDL_CONTROLLER_BUTTON_START: n = Nav::PAUSE, dir = false; break;
        default: return;
    }
    queueNav(n);
    if (dir) gRepeat = {b, n, 0.4f};
}

// sticks y gatillos como botones
static std::map<std::pair<int, int>, bool> gAxisState;
static void axisMotion(int which, int axis, int value) {
    auto set = [&](int button, int v) {
        bool& st = gAxisState[{which, button}];
        bool now = st ? v > 10000 : v > 18000;  // histeresis
        if (now != st) {
            st = now;
            padButton(which, button, now);
        }
    };
    if (axis <= SDL_CONTROLLER_AXIS_RIGHTY) inputPadAxisSet(axis, value / 32767.f);
    switch (axis) {
        case SDL_CONTROLLER_AXIS_LEFTX: set(PADV_LSTICK_LEFT, -value); set(PADV_LSTICK_RIGHT, value); break;
        case SDL_CONTROLLER_AXIS_LEFTY: set(PADV_LSTICK_UP, -value); set(PADV_LSTICK_DOWN, value); break;
        case SDL_CONTROLLER_AXIS_RIGHTX: set(PADV_RSTICK_LEFT, -value); set(PADV_RSTICK_RIGHT, value); break;
        case SDL_CONTROLLER_AXIS_RIGHTY: set(PADV_RSTICK_UP, -value); set(PADV_RSTICK_DOWN, value); break;
        case SDL_CONTROLLER_AXIS_TRIGGERLEFT: set(PADV_LTRIGGER, value); break;
        case SDL_CONTROLLER_AXIS_TRIGGERRIGHT: set(PADV_RTRIGGER, value); break;
    }
}

static void handleEvent(const SDL_Event& e) {
    switch (e.type) {
        case SDL_QUIT: gRunning = false; break;
        case SDL_APP_DIDENTERFOREGROUND:
            gPollT = 2.f;  // volver del selector de archivos: revisar zips nuevos enseguida
            break;
        case SDL_APP_WILLENTERBACKGROUND:
            if (gScene == Scene::PLAY) pausePlay(true);
            saveSettings();
            break;
        case SDL_WINDOWEVENT:
            if (e.window.event == SDL_WINDOWEVENT_FOCUS_LOST && !gAutoplay && !gHeadless) {
                if (gScene == Scene::PLAY) pausePlay(true);
                releaseSources();  // al perder el foco no llegan los "soltar"
            }
            break;
        // SDL ya entrega las coordenadas del dedo normalizadas al area logica del juego
        case SDL_FINGERDOWN: {
            float x = e.tfinger.x * GW, y = e.tfinger.y * GH;
            gKeyNav = false;
            gFInfo[e.tfinger.fingerId] = {x, y, y, gScene == Scene::MENU && !gOptions && !gModsOpen && x < 680 && y > 70};
            if (inGame()) {
                long long id = SRC_TOUCH | (e.tfinger.fingerId & 0xFFFFFFFFLL);
                if (gPlay->touchSpace && hit(x, y, 10, 250, 150, 150)) sourceDown(id, -1, "space");
                else {
                    int l = laneAt(x, y);
                    if (l >= 0) sourceDown(id, l, "");
                }
            }
            break;
        }
        case SDL_FINGERMOTION: {
            float x = e.tfinger.x * GW, y = e.tfinger.y * GH;
            auto fi = gFInfo.find(e.tfinger.fingerId);
            if (fi != gFInfo.end()) {
                if (fi->second.list && std::fabs(y - fi->second.sy) > 18.f) gDragDy += y - fi->second.ly;
                fi->second.ly = y;
            }
            long long id = SRC_TOUCH | (e.tfinger.fingerId & 0xFFFFFFFFLL);
            auto it = gSources.find(id);
            if (it != gSources.end() && it->second.lane >= 0 && inGame()) {
                int l = laneAt(x, y);
                if (l >= 0 && l != it->second.lane) sourceDown(id, l, "");
            }
            break;
        }
        case SDL_FINGERUP: {
            float x = e.tfinger.x * GW, y = e.tfinger.y * GH;
            sourceUp(SRC_TOUCH | (e.tfinger.fingerId & 0xFFFFFFFFLL));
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
        case SDL_MOUSEBUTTONUP:  // raton (pruebas en PC); el tactil ya llega como dedo
            if (e.button.which != SDL_TOUCH_MOUSEID && e.button.button == SDL_BUTTON_LEFT) {
                gKeyNav = false;
                gTap = {true, (float)e.button.x, (float)e.button.y};
            }
            break;
        case SDL_KEYDOWN: keyDown(e.key); break;
        case SDL_KEYUP: sourceUp(SRC_KEY | (uint32_t)e.key.keysym.sym); break;
        case SDL_CONTROLLERDEVICEADDED: SDL_GameControllerOpen(e.cdevice.which); break;
        case SDL_CONTROLLERDEVICEREMOVED: {
            if (SDL_GameController* c = SDL_GameControllerFromInstanceID(e.cdevice.which)) SDL_GameControllerClose(c);
            for (auto it = gAxisState.begin(); it != gAxisState.end();)
                it = it->first.first == e.cdevice.which ? gAxisState.erase(it) : std::next(it);
            gRepeat.button = -1;
            if (inGame()) pausePlay(true);
            releaseSources();
            break;
        }
        case SDL_CONTROLLERBUTTONDOWN:
        case SDL_CONTROLLERBUTTONUP:
            padButton(e.cbutton.which, e.cbutton.button, e.type == SDL_CONTROLLERBUTTONDOWN);
            break;
        case SDL_CONTROLLERAXISMOTION: axisMotion(e.caxis.which, e.caxis.axis, e.caxis.value); break;
    }
}

// identifica la pantalla visible para reiniciar el cursor al cambiar
static int screenId() {
    int id = (int)gScene * 100;
    if (gScene == Scene::MENU) id += gControls ? 3 : gOptions ? 2 : gModsOpen ? 1 : 0;
    if (gScene == Scene::PLAY && gPlay)
        id += gPlay->state == PState::PAUSED ? (gControls ? 3 : gPlay->optionsOpen ? 2 : 1)
              : gPlay->state == PState::DEAD ? 4 : 0;
    return id;
}

// pruebas: --input "30:k+:Return,32:k-:Return,60:p+:0,90:tap:640:360"
struct Injected {
    int frame;
    std::string kind, a, b;
};
static std::vector<Injected> gInjected;
static void parseInput(const std::string& s) {
    std::stringstream ss(s);
    std::string item;
    while (std::getline(ss, item, ',')) {
        std::stringstream is(item);
        std::string f;
        Injected in{0, "", "", ""};
        std::getline(is, f, ':');
        in.frame = atoi(f.c_str());
        std::getline(is, in.kind, ':');
        std::getline(is, in.a, ':');
        std::getline(is, in.b, ':');
        gInjected.push_back(in);
    }
}
static void inject(int frame) {
    for (auto& in : gInjected) {
        if (in.frame != frame) continue;
        SDL_Event e;
        SDL_zero(e);
        if (in.kind[0] == 'k') {
            e.type = in.kind == "k+" ? SDL_KEYDOWN : SDL_KEYUP;
            e.key.keysym.sym = SDL_GetKeyFromName(in.a.c_str());
        } else if (in.kind[0] == 'p') {
            e.type = in.kind == "p+" ? SDL_CONTROLLERBUTTONDOWN : SDL_CONTROLLERBUTTONUP;
            e.cbutton.button = (Uint8)atoi(in.a.c_str());
        } else {  // tap: dedo abajo y arriba en coordenadas de la ventana (0..1280, 0..720)
            int ww, wh;
            SDL_GetWindowSize(SDL_RenderGetWindow(gR), &ww, &wh);
            e.type = SDL_FINGERDOWN;
            e.tfinger.x = (float)atof(in.a.c_str()) / ww;
            e.tfinger.y = (float)atof(in.b.c_str()) / wh;
            SDL_PushEvent(&e);
            e.type = SDL_FINGERUP;
            e.tfinger.x = (float)atof(in.a.c_str()) / ww;
            e.tfinger.y = (float)atof(in.b.c_str()) / wh;
        }
        SDL_PushEvent(&e);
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
    int maxFrames = -1, winW = GW, winH = GH;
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
        else if (a == "--input" && i + 1 < argc) parseInput(argv[++i]);
        else if (a == "--size" && i + 1 < argc) sscanf(argv[++i], "%dx%d", &winW, &winH);
    }
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");
    SDL_SetHint(SDL_HINT_MOUSE_TOUCH_EVENTS, "0");
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
    SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");
    SDL_SetHint(SDL_HINT_ACCELEROMETER_AS_JOYSTICK, "0");  // que el acelerometro no cuente como mando
    SDL_SetHint(SDL_HINT_ANDROID_TRAP_BACK_BUTTON, "1");  // "atras" llega al juego en vez de cerrarlo
    Uint32 init = SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMECONTROLLER | SDL_INIT_TIMER;
    if (SDL_Init(init) != 0) {
        SDL_Log("SDL_Init: %s", SDL_GetError());
        if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER) != 0) return 1;
    }
    Uint32 wf = SDL_WINDOW_SHOWN;
#ifdef __ANDROID__
    wf |= SDL_WINDOW_FULLSCREEN;
#endif
    SDL_Window* win = SDL_CreateWindow("FNF", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, winW, winH, wf);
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
        gNavQ.clear();
        inject(frame);
        while (SDL_PollEvent(&e)) handleEvent(e);
        Uint64 now = SDL_GetPerformanceCounter();
        float dt = (float)((double)(now - last) / SDL_GetPerformanceFrequency());
        last = now;
        if (gHeadless) dt = 1.f / 60.f;
        dt = std::min(dt, 0.05f);
        gTime += dt;
        if (gRepeat.button >= 0 && !inGame() && (gRepeat.t -= dt) <= 0) {
            gRepeat.t = 0.11f;
            queueNav(gRepeat.nav);
        }
        // cursor de botones
        static int lastScreen = -1;
        if (screenId() != lastScreen) {
            lastScreen = screenId();
            gFocus = 0;
            gBtnPrev.clear();
        }
        gAccept = false;
        gBtnCur.clear();
        if (!inGame() && !gCapture.active) {
            bool menuList = gScene == Scene::MENU && !gOptions && !gModsOpen;
            if (!menuList)
                for (Nav n : gNavQ) {
                    if (n == Nav::UP || n == Nav::DOWN || n == Nav::LEFT || n == Nav::RIGHT) moveFocus(n);
                    else if (n == Nav::ACCEPT) gAccept = true;
                }
        }
        if (gScene == Scene::MENU && (gOptions || gModsOpen) && navPressed(Nav::BACK)) {
            if (gControls) {
                gControls = false;
                saveSettings();
            } else if (gOptions) closeOptions();
            else gModsOpen = false;
            sfx(sfxCancel);
            gNavQ.clear();
        }
        SDL_SetRenderDrawColor(gR, 0, 0, 0, 255);
        SDL_RenderClear(gR);
        switch (gScene) {
            case Scene::TITLE: sceneTitle(dt); break;
            case Scene::MENU: sceneMenu(dt); break;
            case Scene::PLAY: scenePlay(dt); break;
            case Scene::RESULT: sceneResult(dt); break;
        }
        gBtnPrev = gBtnCur;
        inputEndFrame();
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
    releaseSources();
    delete gPlay;
    gPlay = nullptr;
    audioShutdown();
    SDL_DestroyRenderer(gR);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}
