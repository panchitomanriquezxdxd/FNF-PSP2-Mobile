#include "input.h"

#include <cstdio>
#include <cstring>
#include <map>
#include <set>

Tap gTap;
Bindings gBind;

void bindingsDefault() {
    const SDL_Keycode k[4][2] = {{SDLK_d, SDLK_LEFT}, {SDLK_f, SDLK_DOWN}, {SDLK_j, SDLK_UP}, {SDLK_k, SDLK_RIGHT}};
    const int p[4][2] = {{SDL_CONTROLLER_BUTTON_DPAD_LEFT, SDL_CONTROLLER_BUTTON_X},
                         {SDL_CONTROLLER_BUTTON_DPAD_DOWN, SDL_CONTROLLER_BUTTON_A},
                         {SDL_CONTROLLER_BUTTON_DPAD_UP, SDL_CONTROLLER_BUTTON_Y},
                         {SDL_CONTROLLER_BUTTON_DPAD_RIGHT, SDL_CONTROLLER_BUTTON_B}};
    memcpy(gBind.key, k, sizeof k);
    memcpy(gBind.pad, p, sizeof p);
}

bool bindingsSet(const std::string& n, int v) {
    // formato: key<linea><ranura> / pad<linea><ranura>
    if (n.size() != 5 || (n.compare(0, 3, "key") && n.compare(0, 3, "pad"))) return false;
    int lane = n[3] - '0', slot = n[4] - '0';
    if (lane < 0 || lane > 3 || slot < 0 || slot > 1) return false;
    if (n[0] == 'k') gBind.key[lane][slot] = (SDL_Keycode)v;
    else gBind.pad[lane][slot] = v;
    return true;
}

void bindingsSave(FILE* f) {
    for (int l = 0; l < 4; l++)
        for (int s = 0; s < 2; s++) fprintf(f, "key%d%d %d\npad%d%d %d\n", l, s, (int)gBind.key[l][s], l, s, gBind.pad[l][s]);
}

std::string padName(int b) {
    static const char* names[] = {"A", "B", "X", "Y", "SELECT", "GUIDE", "START", "L3", "R3", "LB", "RB",
                                  "CRUZ ARRIBA", "CRUZ ABAJO", "CRUZ IZQ", "CRUZ DER"};
    static const char* virt[] = {"STICK IZQ <", "STICK IZQ v", "STICK IZQ ^", "STICK IZQ >", "STICK DER <",
                                 "STICK DER v", "STICK DER ^", "STICK DER >", "LT", "RT"};
    if (b >= 0 && b < 15) return names[b];
    if (b >= 100 && b <= PADV_RTRIGGER) return virt[b - 100];
    return b < 0 ? "-" : "BOTON " + std::to_string(b);
}

int laneForKey(SDL_Keycode k) {
    for (int l = 0; l < 4; l++)
        if (gBind.key[l][0] == k || gBind.key[l][1] == k) return l;
    return -1;
}

int laneForPad(int b) {
    for (int l = 0; l < 4; l++)
        if (gBind.pad[l][0] == b || gBind.pad[l][1] == b) return l;
    // por defecto tambien valen gatillos y sticks (si no se asignaron a otra cosa)
    switch (b) {
        case SDL_CONTROLLER_BUTTON_LEFTSHOULDER: case PADV_LSTICK_LEFT: case PADV_RSTICK_LEFT: return 0;
        case PADV_LTRIGGER: case PADV_LSTICK_DOWN: case PADV_RSTICK_DOWN: return 1;
        case PADV_RTRIGGER: case PADV_LSTICK_UP: case PADV_RSTICK_UP: return 2;
        case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: case PADV_LSTICK_RIGHT: case PADV_RSTICK_RIGHT: return 3;
    }
    return -1;
}

static std::map<std::string, int> gHeld;  // contador: varias fuentes pueden mantener la misma tecla
static std::set<std::string> gDown, gUp;

void inputKeyEvent(const std::string& name, bool down) {
    int& c = gHeld[name];
    if (down) {
        if (c++ == 0) gDown.insert(name);
    } else if (c > 0 && --c == 0) {
        gUp.insert(name);
    }
}
bool inputKeyHeld(const std::string& n) { return gHeld.count(n) && gHeld[n] > 0; }
bool inputKeyJustPressed(const std::string& n) { return gDown.count(n) > 0; }
bool inputKeyJustReleased(const std::string& n) { return gUp.count(n) > 0; }
void inputEndFrame() {
    gDown.clear();
    gUp.clear();
}

static float gAxis[4];
void inputPadAxisSet(int a, float v) {
    if (a >= 0 && a < 4) gAxis[a] = v < -1 ? -1 : v > 1 ? 1 : v;
}
float inputPadAxis(int a) { return a >= 0 && a < 4 ? gAxis[a] : 0; }

const char* padScriptName(int b) {
    static const char* names[] = {"a", "b", "x", "y", "back", "guide", "start", "left_stick_click", "right_stick_click",
                                  "left_shoulder", "right_shoulder", "dpad_up", "dpad_down", "dpad_left", "dpad_right"};
    static const char* virt[] = {"left_stick_digital_left", "left_stick_digital_down", "left_stick_digital_up",
                                 "left_stick_digital_right", "right_stick_digital_left", "right_stick_digital_down",
                                 "right_stick_digital_up", "right_stick_digital_right", "left_trigger", "right_trigger"};
    if (b >= 0 && b < 15) return names[b];
    if (b >= 100 && b <= PADV_RTRIGGER) return virt[b - 100];
    return "";
}
