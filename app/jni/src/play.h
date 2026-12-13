// Logica de una partida: chart, notas, personajes, escenario, camaras y objetos que crean los scripts.
#pragma once
#include <SDL.h>

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "audio.h"
#include "character.h"
#include "gfx.h"

struct Settings {
    int offset = 0;
    bool downscroll = false;
    bool ghost = true;
};
extern Settings gSet;
extern bool gHeadless;

struct SongInfo {
    std::string slug, title, week, p1 = "bf", p2 = "dad", gfName = "gf", stage = "stage", icon;
    std::string mod;      // "" = juego base
    std::string modRoot;  // carpeta raiz del mod ("" = juego base)
    std::map<std::string, std::string> charts;  // easy/normal/hard -> ruta
    std::string inst, voices;
    int bpm = 100;
};

// textura propia para un tipo de nota (atlas Sparrow con nombres de Psych: "purple0", "purple hold piece"...)
struct NoteSkin {
    Atlas atlas;
    const Frame* head[4] = {nullptr, nullptr, nullptr, nullptr};
    const Frame* body[4] = {nullptr, nullptr, nullptr, nullptr};
    const Frame* tail[4] = {nullptr, nullptr, nullptr, nullptr};
};

struct Note {
    double t = 0;
    int lane = 0;
    bool player = false;
    double len = 0;
    bool hit = false, miss = false, holding = false;
    bool done = false;     // nota larga completada: ya no se dibuja
    // datos extra (Psych Engine)
    std::string type;
    bool ignore = false;   // no cuenta como fallo si no se toca
    bool noAnim = false;
    bool gfNote = false;
    float hitHealth = -100.f, missHealth = -100.f;  // -100 = valor normal
    float alpha = 1.f, offsetX = 0.f, offsetY = 0.f;
    float multSpeed = 1.f, angle = 0.f;
    const NoteSkin* skin = nullptr;
};

struct Rating {
    int kind;  // 0 sick 1 good 2 bad 3 shit
    float age;
    int combo;
};

struct Strum {
    float x = 0, y = 0, alpha = 1.f, angle = 0.f;
};

struct Camera {
    float zoom = 1.f, alpha = 1.f, angle = 0.f;
    bool visible = true;
    float shakeT = 0, shakeI = 0;
    float flashT = 0, flashDur = 0;
    float fadeT = 0, fadeDur = 0;  // cameraFade
    bool fading = false, fadeIn = false;
    SDL_Color fadeColor{0, 0, 0, 255};
    SDL_Color flash{255, 255, 255, 255};
    void shake(float intensity, float dur) { shakeI = intensity; shakeT = dur; }
};
enum { CAM_GAME = 0, CAM_HUD = 1, CAM_OTHER = 2 };

struct StageDef {
    std::vector<std::string> layers;
    std::string fg;
    float bfX = 1000, bfY = 650, oppX = 260, oppY = 650, gfX = 640, gfY = 600;
    bool gf = true;
    // escenario estilo Psych: coordenadas de mundo con camara (stages/<n>.json sin "layers" o stages/<n>.lua)
    bool world = false;
    float zoom = 1.f;
    float camBf[2] = {0, 0}, camOpp[2] = {0, 0}, camGf[2] = {0, 0};
    float speed = 1.f;
};

// sprite o texto creado desde Lua
struct LuaObj {
    bool isText = false;
    float x = 0, y = 0;
    float w = 0, h = 0;  // tamano sin escalar
    float scaleX = 1, scaleY = 1;
    float alpha = 1, angle = 0;
    float scrollX = 1, scrollY = 1;
    float offX = 0, offY = 0;
    bool visible = true, flipX = false, flipY = false, added = false;
    int cam = CAM_GAME;
    Uint8 r = 255, g = 255, b = 255;
    SDL_BlendMode blend = SDL_BLENDMODE_BLEND;
    // imagen
    Tex* tex = nullptr;
    bool graphic = false;  // rectangulo de color (makeGraphic)
    std::unique_ptr<Atlas> atlas;
    struct Anim {
        std::vector<const Frame*> frames;
        int fps = 24;
        bool loop = true;
        float ox = 0, oy = 0;
    };
    std::map<std::string, Anim> anims;
    std::string cur;
    float t = 0;
    // texto
    std::string text;
    float size = 16, width = 0;
    int align = 0;  // 0 izq, 1 centro, 2 der
    float border = 1.f;

    void play(const std::string& n, bool force);
    bool finished() const;
};

struct Tween {
    std::string tag, obj, prop;
    double from = 0, to = 0;
    double dur = 1, t = 0;
    std::string ease;
    bool isColor = false;
    bool notify = true;       // false en las propiedades extra de startTween (un solo aviso)
    std::string onComplete;   // funcion de startTween
    int noteStrum = -1;
    std::function<void(double)> step;  // FlxTween.num y similares (HScript)
    std::function<void()> done;        // onComplete de HScript
};
struct LuaTimer {
    std::string tag;
    double dur = 1, t = 0;
    int loops = 1, done = 0;
    std::function<void(int)> fn;  // FlxTimer de HScript (recibe las vueltas hechas)
};
struct DialogueLine {
    std::string who, text;
    float speed = 0.05f;  // segundos por letra
};
struct ChartEvent {
    double t;
    std::string name, v1, v2;
    bool fired = false;
};

class Scripts;

enum class PState { COUNTDOWN, PLAYING, PAUSED, DEAD, DONE };

struct Play {
    SongInfo info;
    std::string diff;
    std::vector<Note> notes;
    std::vector<ChartEvent> events;
    struct Seg {
        double startMs, bpm, startBeat;
    };
    std::vector<Seg> segs;
    std::vector<bool> sectionMustHit;
    std::vector<double> sectionStart;
    double speed = 1, pxPerMs = 0.45;
    bool needsVoices = true;
    Pcm *inst = nullptr, *voices = nullptr;
    Character bf, opp, gf;
    bool hasGf = false;
    StageDef stage;
    std::vector<Tex*> layerTex;
    Tex* fgTex = nullptr;
    Tex *iconBf = nullptr, *iconOpp = nullptr;
    Tex *notesTex = nullptr, *uiTex = nullptr;

    PState state = PState::COUNTDOWN;
    PState prevState = PState::PLAYING;
    bool optionsOpen = false;
    double songPos = 0;
    bool audioStarted = false;
    int lastBeat = -100, lastCountBeat = -100, lastStep = -1000, lastSection = -1;
    float camZoom = 1.f, iconBump = 0.f;
    bool held[4] = {false, false, false, false};
    int strumAnim[8] = {0};
    float strumAnimT[8] = {0};
    Strum strums[8];  // 0..3 oponente, 4..7 jugador
    float health = 1.f;
    int score = 0, combo = 0, maxCombo = 0, misses = 0, hits = 0, cnt[4] = {0, 0, 0, 0};
    double accSum = 0;
    int accTotal = 0;
    std::vector<Rating> ratings;
    Uint64 frameStart = 0;
    bool autoplay = false;
    float countdownShow = 0;
    float resumeGrace = 0;  // tras la pausa hay un margen para volver a pulsar las notas largas
    bool pausedDownscroll = false;
    int countdownSprite = -1;
    double lastNoteEnd = 0;
    bool finished = false;  // pide pasar a resultados
    bool wantQuit = false, wantRestart = false;
    bool showTouch = true;  // controles tactiles en pantalla

    // ---- estado que manipulan los scripts
    std::unique_ptr<Scripts> scripts;
    Camera cam[3];
    float defaultCamZoom = 1.f;
    float scrollX = 0, scrollY = 0;  // camara en escenarios de mundo
    float camTargetX = 640, camTargetY = 360;
    bool camLocked = false;
    int camSection = -1;
    float camSpeed = 1.f;
    std::map<std::string, std::unique_ptr<LuaObj>> objs;
    std::vector<std::string> worldOrder;  // ~layers ~gf ~dad ~bf ~fg + tags de sprites
    std::vector<std::string> hudOrder, otherOrder;
    std::vector<Tween> tweens;
    std::vector<LuaTimer> timers;
    bool countdownStarted = false, countdownHeld = false, endHeld = false, endRequested = false;
    float waitT = 0;
    bool healthBarVisible = true, iconVisible[2] = {true, true}, scoreVisible = true;
    float healthBarAlpha = 1.f, iconAlpha[2] = {1.f, 1.f};
    std::string scoreOverride;
    bool hasScoreOverride = false;
    int gfSpeed = 1;
    double speedFrom = 1, speedTo = 1, speedT = 0, speedDur = 0;
    std::vector<std::pair<std::string, float>> debugLines;
    std::map<std::string, std::unique_ptr<NoteSkin>> noteSkins;
    std::map<std::string, int> sounds;  // tag -> id de sonido
    size_t spawnIndex = 0;              // siguiente nota para onSpawnNote
    const NoteSkin* noteSkin(const std::string& image);  // nullptr si no existe
    float scrollDist(const Note& n, double t) const { return (float)((t - songPos) * pxPerMs * n.multSpeed); }

    Play();
    ~Play();
    Play(const Play&) = delete;

    double beatAt(double t) const;
    double bpmAt(double t) const;
    double crochet() const { return 60000.0 / bpmAt(songPos); }

    bool load(const SongInfo& si, const std::string& d);

    float strumX(bool player, int lane) const { return strums[(player ? 4 : 0) + lane].x; }
    float strumY() const { return gSet.downscroll ? GH - 50.f - 112.f : 50.f; }
    double predictPos() const;

    void press(int lane);
    void release(int lane);
    void releaseAll();
    void update(float dt);
    void pause(bool p);
    void draw();
    double accuracy() const { return accTotal ? accSum / accTotal * 100.0 : 100.0; }

    void startCountdown();  // llamada por el motor o por startCountdown() de Lua
    void endSong();         // termina la cancion ya
    bool changeCharacter(int which, const std::string& name);  // 0 bf, 1 dad, 2 gf
    Character& charByName(const std::string& n);
    void triggerEvent(const std::string& name, const std::string& v1, const std::string& v2, double t);
    LuaObj* obj(const std::string& tag);
    void removeObj(const std::string& tag);
    void debugPrint(const std::string& s);

    float lastDt = 0.016f;
    double ratingPct = -1;            // setRatingPercent (-1 = calculado)
    std::string ratingName, ratingFC;  // setRatingName / setRatingFC ("" = calculado)
    std::string ratingLabel() const;
    std::string ratingCombo() const;
    std::string wantSong, wantDiff;  // loadSong
    bool pendingResume = false;      // video o dialogo saltado: seguir en el proximo frame
    std::string substate;            // openCustomSubstate
    bool substatePause = false;
    std::vector<std::string> substateObjs;
    void openSubstate(const std::string& name, bool pauseGame);
    bool closeSubstate();
    std::vector<DialogueLine> dialogue;
    size_t dialogueLine = 0;
    float dialogueT = 0;
    bool startDialogue(const std::string& file);

    bool touchSpace = false;  // algun script usa la barra espaciadora: mostrar boton tactil

private:
    void addRating(int k);
    void hitNote(Note& n, double diffMs);
    void doMiss(Note& n);
    void onBeat(int beat);
    void opponentHit(Note& n);
    void updateScripted(float dt);
    void updateCamera(float dt);
    void placeCharacter(Character& c, int which);
    void drawStrum(int idx);
    void drawNotes();
    void drawSkinNote(const Note& n, const Frame* f, float x, float y, float w, float h, float alpha, bool flipY);
    void drawHud();
    void drawTouchZones();
    void drawTouchButtons();
    void drawWorld();
    void drawObj(const LuaObj& o);
    void drawLayer(Tex* t, float scroll);
    void drawChar(Character& c);
    void drawCameraFx(const Camera& c);
    void updateDialogue(float dt);
    void drawDialogue();
    void resumeAfterCutscene();
    void updateScore(bool miss);
    SDL_Texture* hudTarget = nullptr;
};

StageDef stageDef(const std::string& n);
Tex* findIcon(const std::string& n);
void clearIconCache();
