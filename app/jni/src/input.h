// Entrada unificada: tactil, teclado y gamepad.
#pragma once
#include <SDL.h>

#include <string>

enum class Nav { UP, DOWN, LEFT, RIGHT, ACCEPT, BACK, PAUSE, RESET, OPTIONS, MODS };

struct Tap {
    bool valid = false;
    float x = 0, y = 0;
};
extern Tap gTap;

// ---- asignaciones (2 teclas y 2 botones de mando por linea), se guardan en settings.cfg
struct Bindings {
    SDL_Keycode key[4][2];
    int pad[4][2];
};
extern Bindings gBind;
void bindingsDefault();
bool bindingsSet(const std::string& name, int value);  // lee una linea de settings.cfg
void bindingsSave(FILE* f);
std::string padName(int button);

// botones virtuales para sticks y gatillos (despues de los de SDL_GameController)
enum {
    PADV_LSTICK_LEFT = 100, PADV_LSTICK_DOWN, PADV_LSTICK_UP, PADV_LSTICK_RIGHT,
    PADV_RSTICK_LEFT, PADV_RSTICK_DOWN, PADV_RSTICK_UP, PADV_RSTICK_RIGHT,
    PADV_LTRIGGER, PADV_RTRIGGER
};
int laneForKey(SDL_Keycode k);
int laneForPad(int button);

// ---- estado consultable por los scripts de Lua
void inputKeyEvent(const std::string& name, bool down);  // nombres en minuscula: "left", "space", "a"...
bool inputKeyHeld(const std::string& name);
bool inputKeyJustPressed(const std::string& name);
bool inputKeyJustReleased(const std::string& name);
void inputEndFrame();
// sticks analogicos (-1..1): 0 izq X, 1 izq Y, 2 der X, 3 der Y
void inputPadAxisSet(int axis, float v);
float inputPadAxis(int axis);
const char* padScriptName(int button);  // nombre que usa Psych Engine ("a", "dpad_left"...)
