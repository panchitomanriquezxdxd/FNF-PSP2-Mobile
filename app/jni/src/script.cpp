// API de Lua estilo Psych Engine sobre el motor. Lua se compila como C++ (ver third_party/lua/lua_all.cpp).
#include "script.h"

#include <dirent.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <map>

#include "input.h"
#include "mods.h"
#include "play.h"
#include "third_party/json.hpp"
#include "third_party/lua/lauxlib.h"
#include "third_party/lua/lua.h"
#include "third_party/lua/lualib.h"

static const char* FSTOP = "##PSYCHLUA_FUNCTIONSTOP";
static const char* FCONT = "##PSYCHLUA_FUNCTIONCONTINUE";
static const size_t MEM_LIMIT = 96u * 1024u * 1024u;

// ================================================================ utilidades
static std::string lower(std::string s) {
    for (auto& c : s) c = (char)tolower((unsigned char)c);
    return s;
}
static Script& S(lua_State* L) { return **static_cast<Script**>(lua_getextraspace(L)); }
static Play& P(lua_State* L) { return *S(L).play; }

static std::string argS(lua_State* L, int i, const char* def = "") {
    if (lua_isnoneornil(L, i)) return def;
    if (lua_isboolean(L, i)) return lua_toboolean(L, i) ? "true" : "false";
    const char* s = lua_tostring(L, i);
    return s ? s : def;
}
static double argN(lua_State* L, int i, double def = 0) {
    int ok = 0;
    double v = lua_tonumberx(L, i, &ok);
    return ok && std::isfinite(v) ? v : def;
}
static bool argB(lua_State* L, int i, bool def = false) {
    if (lua_isnoneornil(L, i)) return def;
    if (lua_isstring(L, i) && !lua_isnumber(L, i)) return lower(lua_tostring(L, i)) == "true";
    return lua_toboolean(L, i) != 0;
}
static void pushNum(lua_State* L, double v) {
    // los enteros se pasan como enteros para que "texto" .. n no muestre "1.0"
    if (std::fabs(v) < 1e9) v = std::round(v * 1e6) / 1e6;
    if (std::floor(v) == v && std::fabs(v) < 2e9) lua_pushinteger(L, (lua_Integer)v);
    else lua_pushnumber(L, v);
}
static void push(lua_State* L, const LVal& v) {
    switch (v.type) {
        case LVal::NUM: pushNum(L, v.n); break;
        case LVal::BOOL: lua_pushboolean(L, v.b); break;
        case LVal::STR: lua_pushlstring(L, v.s.data(), v.s.size()); break;
        default: lua_pushnil(L);
    }
}
static LVal toVal(lua_State* L, int i) {
    switch (lua_type(L, i)) {
        case LUA_TBOOLEAN: return LVal((bool)lua_toboolean(L, i));
        case LUA_TNUMBER: return LVal(argN(L, i));
        case LUA_TSTRING: return LVal(std::string(lua_tostring(L, i)));
        default: return LVal();
    }
}
static double toNum(const LVal& v) {
    if (v.type == LVal::NUM) return v.n;
    if (v.type == LVal::BOOL) return v.b ? 1 : 0;
    if (v.type == LVal::STR) return strtod(v.s.c_str(), nullptr);
    return 0;
}
static bool toBool(const LVal& v) {
    if (v.type == LVal::BOOL) return v.b;
    if (v.type == LVal::STR) return lower(v.s) == "true";
    return v.type == LVal::NUM && v.n != 0;
}

static uint32_t parseColor(std::string s) {
    s = lower(s);
    static const std::map<std::string, uint32_t> named = {
        {"white", 0xFFFFFF}, {"black", 0x000000}, {"red", 0xFF0000}, {"green", 0x008000}, {"lime", 0x00FF00}, {"blue", 0x0000FF},
        {"yellow", 0xFFFF00}, {"orange", 0xFFA500}, {"purple", 0x800080}, {"pink", 0xFFC0CB}, {"magenta", 0xFF00FF},
        {"cyan", 0x00FFFF}, {"brown", 0x8B4513}, {"gray", 0x808080}, {"grey", 0x808080}, {"transparent", 0}};
    auto it = named.find(s);
    if (it != named.end()) return it->second;
    if (!s.empty() && s[0] == '#') s.erase(0, 1);
    if (s.rfind("0x", 0) == 0) s.erase(0, 2);
    return (uint32_t)strtoul(s.c_str(), nullptr, 16);
}
static SDL_Color argColor(lua_State* L, int i) {
    uint32_t c = lua_type(L, i) == LUA_TNUMBER ? (uint32_t)(long long)argN(L, i) : parseColor(argS(L, i, "FFFFFF"));
    return SDL_Color{(Uint8)(c >> 16), (Uint8)(c >> 8), (Uint8)c, 255};
}

static double ease(const std::string& name, double x) {
    std::string e = lower(name);
    if (e.empty() || e == "linear") return x;
    bool io = e.size() > 5 && e.compare(e.size() - 5, 5, "inout") == 0;
    bool out = !io && e.size() > 3 && e.compare(e.size() - 3, 3, "out") == 0;
    std::string base = e.substr(0, e.size() - (io ? 5 : out ? 3 : (e.size() > 2 && e.compare(e.size() - 2, 2, "in") == 0) ? 2 : 0));
    auto in = [&](double t) -> double {
        const double PI = 3.14159265358979323846;
        if (base == "quad") return t * t;
        if (base == "cube") return t * t * t;
        if (base == "quart") return t * t * t * t;
        if (base == "quint") return t * t * t * t * t;
        if (base == "sine") return 1 - std::cos(t * PI / 2);
        if (base == "circ") return 1 - std::sqrt(std::max(0.0, 1 - t * t));
        if (base == "expo") return t <= 0 ? 0 : std::pow(2, 10 * (t - 1));
        if (base == "back") return t * t * (2.70158 * t - 1.70158);
        if (base == "elastic") return t <= 0 || t >= 1 ? t : -std::pow(2, 10 * t - 10) * std::sin((t * 10 - 10.75) * 2 * PI / 3);
        if (base == "bounce") {
            double u = 1 - t, r;
            if (u < 1 / 2.75) r = 7.5625 * u * u;
            else if (u < 2 / 2.75) u -= 1.5 / 2.75, r = 7.5625 * u * u + .75;
            else if (u < 2.5 / 2.75) u -= 2.25 / 2.75, r = 7.5625 * u * u + .9375;
            else u -= 2.625 / 2.75, r = 7.5625 * u * u + .984375;
            return 1 - r;
        }
        return t;
    };
    if (io) return x < 0.5 ? in(x * 2) / 2 : 1 - in(2 - x * 2) / 2;
    if (out) return 1 - in(1 - x);
    return in(x);
}

// ================================================================ propiedades
static Character* charOf(Play& p, const std::string& n) {
    if (n == "boyfriend" || n == "boyfriendGroup" || n == "bf") return &p.bf;
    if (n == "dad" || n == "dadGroup") return &p.opp;
    if (n == "gf" || n == "gfGroup" || n == "girlfriend") return &p.gf;
    return nullptr;
}
static int camOf(const std::string& n) {
    std::string s = lower(n);
    if (s == "camhud" || s == "hud") return CAM_HUD;
    if (s == "camother" || s == "other") return CAM_OTHER;
    return CAM_GAME;
}
static bool isCamName(const std::string& n) {
    return n == "camGame" || n == "camHUD" || n == "camOther" || n == "camera" || n == "game" || n == "hud";
}

static void objSize(const LuaObj& o, float& w, float& h) {
    w = o.w, h = o.h;
    if (o.atlas && !o.atlas->frames.empty()) {
        auto it = o.anims.find(o.cur);
        const Frame* f = it != o.anims.end() && !it->second.frames.empty() ? it->second.frames[0] : &o.atlas->frames[0];
        w = (float)f->fw, h = (float)f->fh;
    }
    if (o.isText) w = o.width > 0 ? o.width : textWidth(o.text, o.size / 16.f), h = o.size;
}

#define RW(name, var)                \
    if (k == name) {                 \
        if (set) var = toNum(*set);  \
        else out = LVal((double)var); \
        return true;                 \
    }
#define RWB(name, var)               \
    if (k == name) {                 \
        if (set) var = toBool(*set); \
        else out = LVal((bool)var);  \
        return true;                 \
    }

static bool noteProp(Play& p, Note& n, const std::string& k, const LVal* set, LVal& out) {
    if (k == "strumTime") {
        if (!set) out = LVal(n.t);
        return true;
    }
    if (k == "noteData") {
        if (!set) out = LVal(n.lane);
        return true;
    }
    if (k == "noteType") {
        if (set) n.type = set->s;
        else out = LVal(n.type);
        return true;
    }
    if (k == "isSustainNote") {
        if (!set) out = LVal(n.len > 0);
        return true;
    }
    RWB("mustPress", n.player)
    RWB("ignoreNote", n.ignore)
    RWB("noAnimation", n.noAnim)
    RWB("noMissAnimation", n.noAnim)
    RWB("gfNote", n.gfNote)
    RW("sustainLength", n.len)
    RW("hitHealth", n.hitHealth)
    RW("missHealth", n.missHealth)
    RW("alpha", n.alpha)
    RW("multAlpha", n.alpha)
    RW("offsetX", n.offsetX)
    RW("offsetY", n.offsetY)
    RWB("wasGoodHit", n.hit)
    RW("multSpeed", n.multSpeed)
    RW("angle", n.angle)
    if (k == "texture") {
        if (set) {
            n.skin = p.noteSkin(set->s);
            if (!n.skin && !set->s.empty()) p.debugPrint("textura de nota no encontrada: images/" + set->s + " (.png y .xml)");
        } else out = LVal("");
        return true;
    }
    // efectos visuales de Psych que este motor no tiene: se aceptan sin avisar
    if (k.rfind("noteSplash", 0) == 0 || k.rfind("rgbShader", 0) == 0 || k == "copyX" || k == "copyY" || k == "copyAlpha" ||
        k == "lowPriority" || k == "hitCausesMiss" || k == "offsetAngle")
        return true;
    return false;
}

static bool strumProp(Play& p, int i, const std::string& k, const LVal* set, LVal& out) {
    Strum& s = p.strums[i];
    RW("x", s.x)
    RW("y", s.y)
    RW("alpha", s.alpha)
    RW("angle", s.angle)
    if (k == "downScroll") {
        if (!set) out = LVal(gSet.downscroll);
        return true;
    }
    return false;
}

static bool charProp(Play& p, Character& c, bool group, const std::string& k, const LVal* set, LVal& out) {
    // x,y = esquina superior izquierda del frame de reposo (como en Flixel)
    float ox = c.refW / 2 + (group && p.stage.world ? c.posX : 0);
    float oy = c.refH + (group && p.stage.world ? c.posY : 0);
    if (k == "x") {
        if (set) c.ax = (float)toNum(*set) + ox;
        else out = LVal(c.ax - ox);
        return true;
    }
    if (k == "y") {
        if (set) c.ay = (float)toNum(*set) + oy;
        else out = LVal(c.ay - oy);
        return true;
    }
    RW("alpha", c.alpha)
    RWB("visible", c.visible)
    RWB("flipX", c.flipX)
    RW("angle", c.angle)
    if (k == "color") {
        if (set) {
            uint32_t v = set->type == LVal::STR ? parseColor(set->s) : (uint32_t)(long long)set->n;
            c.tintR = v >> 16, c.tintG = v >> 8, c.tintB = v;
        } else out = LVal((double)(0xFF000000u | (c.tintR << 16) | (c.tintG << 8) | c.tintB));
        return true;
    }
    RW("scrollFactor.x", c.scrollFactor)
    RW("scrollFactor.y", c.scrollFactor)
    if (k == "scale.x" || k == "scale.y") {
        if (set) c.scale = std::fabs((float)toNum(*set));
        else out = LVal(c.scale);
        return true;
    }
    if (k == "curCharacter" || k == "healthIcon") {
        if (!set) out = LVal(c.icon);
        return true;
    }
    if (k == "animation.curAnim.name") {
        if (!set) out = LVal(c.cur);
        return true;
    }
    if (k == "animation.curAnim.finished") {
        if (!set) out = LVal(c.finished);
        return true;
    }
    RW("holdTimer", c.holdTimer)
    return false;
}

static bool objProp(Play&, LuaObj& o, const std::string& k, const LVal* set, LVal& out) {
    RW("x", o.x)
    RW("y", o.y)
    RW("alpha", o.alpha)
    RW("angle", o.angle)
    RWB("visible", o.visible)
    RWB("flipX", o.flipX)
    RWB("flipY", o.flipY)
    RW("offset.x", o.offX)
    RW("offset.y", o.offY)
    RW("scrollFactor.x", o.scrollX)
    RW("scrollFactor.y", o.scrollY)
    if (k == "scale.x" || k == "scale.y") {
        float& sc = k == "scale.x" ? o.scaleX : o.scaleY;
        if (set) {
            float w, h, v = (float)toNum(*set);
            objSize(o, w, h);
            // como en Flixel: cambiar scale crece desde el centro (updateHitbox lo corrige)
            (k == "scale.x" ? o.offX : o.offY) += (std::fabs(v) - std::fabs(sc)) * (k == "scale.x" ? w : h) / 2;
            sc = v;
        } else out = LVal(sc);
        return true;
    }
    if (k == "width" || k == "height") {
        float w, h;
        objSize(o, w, h);
        if (!set) out = LVal(k == "width" ? w * std::fabs(o.scaleX) : h * std::fabs(o.scaleY));
        return true;
    }
    if (k == "color") {
        if (set) {
            uint32_t c = set->type == LVal::STR ? parseColor(set->s) : (uint32_t)(long long)set->n;
            o.r = c >> 16, o.g = c >> 8, o.b = c;
        } else out = LVal((double)(0xFF000000u | (o.r << 16) | (o.g << 8) | o.b));
        return true;
    }
    if (k == "text" && o.isText) {
        if (set) o.text = set->type == LVal::NUM ? std::to_string((long long)set->n) : set->s;
        else out = LVal(o.text);
        return true;
    }
    if (k == "size" && o.isText) {
        if (set) o.size = (float)toNum(*set);
        else out = LVal(o.size);
        return true;
    }
    if (k == "animation.curAnim.name") {
        if (!set) out = LVal(o.cur);
        return true;
    }
    if (k == "animation.curAnim.finished") {
        if (!set) out = LVal(o.finished());
        return true;
    }
    if (k == "antialiasing" || k == "active") return true;
    return false;
}

// lee (set == nullptr) o escribe una propiedad "objeto.campo". false si no existe.
static bool groupProperty(Play&, const std::string&, int, const std::string&, const LVal*, LVal&);

static bool property(Play& p, const std::string& path, const LVal* set, LVal& out) {
    size_t br = path.find('[');
    if (br != std::string::npos) {  // grupo.members[i].campo o grupo[i].campo
        size_t end = path.find("].", br);
        std::string group = path.substr(0, br);
        if (group.size() > 8 && group.compare(group.size() - 8, 8, ".members") == 0) group.erase(group.size() - 8);
        if (end == std::string::npos) return false;
        return groupProperty(p, group, atoi(path.c_str() + br + 1), path.substr(end + 2), set, out);
    }
    size_t dot = path.find('.');
    std::string head = path.substr(0, dot), k = dot == std::string::npos ? "" : path.substr(dot + 1);
    if (LuaObj* o = p.obj(head)) return objProp(p, *o, k, set, out);
    if (Character* c = charOf(p, head)) return charProp(p, *c, head.find("Group") != std::string::npos, k, set, out);
    if (isCamName(head)) {
        Camera& c = p.cam[camOf(head)];
        RW("zoom", c.zoom)
        RW("alpha", c.alpha)
        RW("angle", c.angle)
        RWB("visible", c.visible)
        RW("scroll.x", p.scrollX)
        RW("scroll.y", p.scrollY)
        return false;
    }
    if (head == "camFollow" || head == "camFollowPos") {
        RW("x", p.camTargetX)
        RW("y", p.camTargetY)
        return false;
    }
    if (head == "iconP1" || head == "iconP2") {
        int i = head == "iconP1" ? 0 : 1;
        RWB("visible", p.iconVisible[i])
        RW("alpha", p.iconAlpha[i])
        return k == "x" || k == "scale.x" || k == "scale.y";
    }
    if (head == "healthBar" || head == "healthBarBG" || head == "healthBar.bg") {
        RWB("visible", p.healthBarVisible)
        RW("alpha", p.healthBarAlpha)
        return false;
    }
    if (head == "scoreTxt") {
        RWB("visible", p.scoreVisible)
        if (k == "text") {
            if (set) p.scoreOverride = set->s, p.hasScoreOverride = true;
            else out = LVal(p.scoreOverride);
            return true;
        }
        return k == "alpha";
    }
    if (head == "timeBar" || head == "timeBarBG" || head == "timeTxt" || head == "botplayTxt") return true;  // no existen aqui
    if (head == "unspawnNotes" || head == "notes" || head == "eventNotes") {
        if (k == "length") {
            if (!set) out = LVal((double)(head == "eventNotes" ? p.events.size() : p.notes.size()));
            return true;
        }
        return false;
    }
    k = path;
    RW("health", p.health)
    RW("songScore", p.score)
    RW("score", p.score)
    RW("songMisses", p.misses)
    RW("misses", p.misses)
    RW("songHits", p.hits)
    RW("hits", p.hits)
    RW("combo", p.combo)
    RW("defaultCamZoom", p.defaultCamZoom)
    RW("cameraSpeed", p.camSpeed)
    RW("gfSpeed", p.gfSpeed)
    RWB("cpuControlled", p.autoplay)
    if (k == "songSpeed") {
        if (set) p.pxPerMs = 0.45 * std::max(0.05, toNum(*set));
        else out = LVal(p.pxPerMs / 0.45);
        return true;
    }
    if (k == "songPosition") {
        if (!set) out = LVal(p.songPos);
        return true;
    }
    if (k == "songLength") {
        if (!set) out = LVal(p.inst ? p.inst->frames() / 44.1 : p.lastNoteEnd);
        return true;
    }
    if (k == "camZooming" || k == "inCutscene" || k == "skipCountdown" || k == "camZoomingMult" || k == "camZoomingDecay") {
        if (!set) out = LVal(false);
        return true;
    }
    return false;
}

static bool groupProperty(Play& p, const std::string& group, int i, const std::string& k, const LVal* set, LVal& out) {
    if (group == "unspawnNotes" || group == "notes")
        return i >= 0 && i < (int)p.notes.size() && noteProp(p, p.notes[i], k, set, out);
    if (group == "opponentStrums") return i >= 0 && i < 4 && strumProp(p, i, k, set, out);
    if (group == "playerStrums") return i >= 0 && i < 4 && strumProp(p, 4 + i, k, set, out);
    if (group == "strumLineNotes") return i >= 0 && i < 8 && strumProp(p, i, k, set, out);
    return false;
}

// clases estaticas de Psych (ClientPrefs, PlayState, Conductor...)
static bool classProperty(Play& p, const std::string& cls, const std::string& var, const LVal* set, LVal& out) {
    std::string c = lower(cls), v = var;
    if (c.find("clientprefs") != std::string::npos) {
        if (v.rfind("data.", 0) == 0) v.erase(0, 5);
        std::string l = lower(v);
        if (l == "downscroll") out = LVal(gSet.downscroll);
        else if (l == "ghosttapping") out = LVal(gSet.ghost);
        else if (l == "noteoffset") out = LVal(gSet.offset);
        else if (l == "middlescroll" || l == "lowquality") out = LVal(false);
        else if (l == "flashing" || l == "globalantialiasing" || l == "antialiasing" || l == "camzooms") out = LVal(true);
        else return false;
        return true;
    }
    if (c.find("conductor") != std::string::npos) {
        if (var == "songPosition") out = LVal(p.songPos);
        else if (var == "bpm") out = LVal(p.bpmAt(p.songPos));
        else if (var == "crochet") out = LVal(p.crochet());
        else if (var == "stepCrochet") out = LVal(p.crochet() / 4);
        else return false;
        return true;
    }
    if (c.find("playstate") != std::string::npos) {
        if (var == "isStoryMode" || var == "seenCutscene" || var == "chartingMode") {
            out = LVal(false);
            return true;
        }
        if (var.rfind("instance.", 0) == 0) return property(p, var.substr(9), set, out);
        return property(p, var, set, out);
    }
    if (c.find("flxg") != std::string::npos) {
        if (var == "width") out = LVal(GW);
        else if (var == "height") out = LVal(GH);
        else if (var == "mouse.x" || var == "mouse.screenX") out = LVal(gTap.x);
        else if (var == "mouse.y" || var == "mouse.screenY") out = LVal(gTap.y);
        else return false;
        return true;
    }
    return false;
}

// ================================================================ funciones de Lua
#define LUAFN(name) static int l_##name(lua_State* L)

static int result(lua_State* L, bool ok, const LVal& v, const std::string& what) {
    if (!ok) {
        S(L).report("prop:" + what, "propiedad no soportada: " + what);
        lua_pushnil(L);
    } else push(L, v);
    return 1;
}

static bool pushVar(lua_State* L, const std::string& name);  // variable de setVar
static bool setVarProp(lua_State* L, const std::string& name, int i);

LUAFN(getProperty) {
    std::string path = argS(L, 1);
    LVal out;
    bool ok = property(P(L), path, nullptr, out);
    if (!ok && pushVar(L, path)) return 1;
    return result(L, ok, out, path);
}
LUAFN(setProperty) {
    std::string path = argS(L, 1);
    LVal v = toVal(L, 2), out;
    bool ok = property(P(L), path, &v, out) || setVarProp(L, path, 2);
    if (!ok) S(L).report("prop:" + path, "propiedad no soportada: " + path);
    lua_pushboolean(L, ok);
    return 1;
}
LUAFN(getPropertyFromGroup) {
    std::string g = argS(L, 1), k = argS(L, 3);
    LVal out;
    return result(L, groupProperty(P(L), g, (int)argN(L, 2), k, nullptr, out), out, g + "." + k);
}
LUAFN(setPropertyFromGroup) {
    std::string g = argS(L, 1), k = argS(L, 3);
    LVal v = toVal(L, 4), out;
    bool ok = groupProperty(P(L), g, (int)argN(L, 2), k, &v, out);
    if (!ok) S(L).report("prop:" + g + k, "propiedad no soportada: " + g + "." + k);
    lua_pushboolean(L, ok);
    return 1;
}
LUAFN(getPropertyFromClass) {
    std::string c = argS(L, 1), v = argS(L, 2);
    LVal out;
    return result(L, classProperty(P(L), c, v, nullptr, out), out, c + "." + v);
}
LUAFN(setPropertyFromClass) {
    std::string c = argS(L, 1), var = argS(L, 2);
    LVal v = toVal(L, 3), out;
    lua_pushboolean(L, classProperty(P(L), c, var, &v, out));
    return 1;
}

// ---- sprites
static std::string findImage(const std::string& img, const char* ext) {
    std::string r = modFind("images/" + img + ext);
    if (r.empty() && fileExists("assets/images/" + img + ext)) r = "assets/images/" + img + ext;
    return r;
}
static LuaObj& newObj(Play& p, const std::string& tag, float x, float y) {
    p.removeObj(tag);
    auto& o = p.objs[tag];
    o.reset(new LuaObj());
    o->x = x, o->y = y;
    return *o;
}

LUAFN(makeLuaSprite) {
    std::string tag = argS(L, 1), img = argS(L, 2);
    LuaObj& o = newObj(P(L), tag, (float)argN(L, 3), (float)argN(L, 4));
    if (!img.empty()) {
        std::string path = findImage(img, ".png");
        o.tex = path.empty() ? nullptr : getTex(path);
        if (!o.tex) S(L).report("img:" + img, "imagen no encontrada: images/" + img + ".png");
        else o.w = (float)o.tex->w, o.h = (float)o.tex->h;
    }
    return 0;
}
LUAFN(makeAnimatedLuaSprite) {
    std::string tag = argS(L, 1), img = argS(L, 2);
    LuaObj& o = newObj(P(L), tag, (float)argN(L, 3), (float)argN(L, 4));
    std::string png = findImage(img, ".png"), xml = findImage(img, ".xml");
    if (png.empty() || xml.empty()) {
        S(L).report("img:" + img, "atlas no encontrado: images/" + img + " (.png y .xml)");
        return 0;
    }
    o.atlas.reset(new Atlas());
    if (!o.atlas->load(xml, png, 1)) o.atlas.reset();
    return 0;
}
LUAFN(makeGraphic) {
    if (LuaObj* o = P(L).obj(argS(L, 1))) {
        o->graphic = true;
        o->tex = nullptr;
        o->atlas.reset();
        o->w = (float)argN(L, 2, 256), o->h = (float)argN(L, 3, 256);
        SDL_Color c = argColor(L, 4);
        o->r = c.r, o->g = c.g, o->b = c.b;
    }
    return 0;
}

static std::vector<std::string>* orderOf(Play& p, int cam) {
    if (cam == CAM_HUD) return &p.hudOrder;
    return cam == CAM_OTHER ? &p.otherOrder : &p.worldOrder;
}
static void addToCamera(Play& p, const std::string& tag, LuaObj& o, bool front) {
    for (auto* v : {&p.worldOrder, &p.hudOrder, &p.otherOrder}) v->erase(std::remove(v->begin(), v->end(), tag), v->end());
    if (p.hudOrder.empty()) p.hudOrder.push_back("~hud");
    auto* v = orderOf(p, o.cam);
    auto at = v->end();
    if (!front) {
        if (o.cam == CAM_GAME)
            at = std::find_if(v->begin(), v->end(), [](const std::string& s) { return s == "~gf" || s == "~dad" || s == "~bf"; });
        else if (o.cam == CAM_HUD) at = std::find(v->begin(), v->end(), "~hud");
    }
    v->insert(at, tag);
    o.added = true;
}
LUAFN(addLuaSprite) {
    std::string tag = argS(L, 1);
    if (LuaObj* o = P(L).obj(tag)) addToCamera(P(L), tag, *o, argB(L, 2));
    return 0;
}
LUAFN(addLuaText) {
    std::string tag = argS(L, 1);
    if (LuaObj* o = P(L).obj(tag)) addToCamera(P(L), tag, *o, true);
    return 0;
}
LUAFN(removeLuaSprite) {
    std::string tag = argS(L, 1);
    Play& p = P(L);
    if (argB(L, 2, true)) p.removeObj(tag);
    else
        for (auto* v : {&p.worldOrder, &p.hudOrder, &p.otherOrder}) v->erase(std::remove(v->begin(), v->end(), tag), v->end());
    return 0;
}
LUAFN(setObjectCamera) {
    std::string tag = argS(L, 1);
    int cam = camOf(argS(L, 2, "game"));
    if (LuaObj* o = P(L).obj(tag)) {
        o->cam = cam;
        if (o->added) addToCamera(P(L), tag, *o, true);
        lua_pushboolean(L, 1);
        return 1;
    }
    lua_pushboolean(L, 0);
    return 1;
}
static std::string orderKey(const std::string& tag) {
    if (tag == "gfGroup" || tag == "gf") return "~gf";
    if (tag == "dadGroup" || tag == "dad") return "~dad";
    if (tag == "boyfriendGroup" || tag == "boyfriend") return "~bf";
    return tag;
}
LUAFN(getObjectOrder) {
    std::string k = orderKey(argS(L, 1));
    Play& p = P(L);
    for (auto* v : {&p.worldOrder, &p.hudOrder, &p.otherOrder}) {
        auto it = std::find(v->begin(), v->end(), k);
        if (it != v->end()) {
            lua_pushinteger(L, it - v->begin());
            return 1;
        }
    }
    lua_pushinteger(L, -1);
    return 1;
}
LUAFN(setObjectOrder) {
    std::string k = orderKey(argS(L, 1));
    Play& p = P(L);
    for (auto* v : {&p.worldOrder, &p.hudOrder, &p.otherOrder}) {
        auto it = std::find(v->begin(), v->end(), k);
        if (it == v->end()) continue;
        v->erase(it);
        int pos = std::max(0, std::min((int)v->size(), (int)argN(L, 2)));
        v->insert(v->begin() + pos, k);
        break;
    }
    return 0;
}

LUAFN(scaleObject) {
    if (LuaObj* o = P(L).obj(argS(L, 1))) {
        o->scaleX = (float)argN(L, 2, 1);
        o->scaleY = (float)argN(L, 3, o->scaleX);
        o->offX = o->offY = 0;
    }
    return 0;
}
LUAFN(setGraphicSize) {
    if (LuaObj* o = P(L).obj(argS(L, 1))) {
        float w, h;
        objSize(*o, w, h);
        double nw = argN(L, 2), nh = argN(L, 3);
        if (w > 0 && h > 0 && (nw > 0 || nh > 0)) {
            o->scaleX = nw > 0 ? (float)(nw / w) : (float)(nh / h);
            o->scaleY = nh > 0 ? (float)(nh / h) : o->scaleX;
            o->offX = o->offY = 0;
        }
    }
    return 0;
}
LUAFN(updateHitbox) {
    if (LuaObj* o = P(L).obj(argS(L, 1))) o->offX = o->offY = 0;
    return 0;
}
LUAFN(setScrollFactor) {
    std::string tag = argS(L, 1);
    float x = (float)argN(L, 2), y = (float)argN(L, 3);
    if (LuaObj* o = P(L).obj(tag)) o->scrollX = x, o->scrollY = y;
    else if (Character* c = charOf(P(L), tag)) c->scrollFactor = x;
    return 0;
}
LUAFN(screenCenter) {
    std::string tag = argS(L, 1), axis = lower(argS(L, 2, "xy"));
    if (LuaObj* o = P(L).obj(tag)) {
        float w, h;
        objSize(*o, w, h);
        if (axis.find('x') != std::string::npos) o->x = (GW - w * std::fabs(o->scaleX)) / 2;
        if (axis.find('y') != std::string::npos) o->y = (GH - h * std::fabs(o->scaleY)) / 2;
    }
    return 0;
}
LUAFN(luaSpriteExists) {
    LuaObj* o = P(L).obj(argS(L, 1));
    lua_pushboolean(L, o && !o->isText);
    return 1;
}
LUAFN(luaTextExists) {
    LuaObj* o = P(L).obj(argS(L, 1));
    lua_pushboolean(L, o && o->isText);
    return 1;
}
static int midpoint(lua_State* L, bool y) {
    std::string tag = argS(L, 1);
    double r = 0;
    if (LuaObj* o = P(L).obj(tag)) {
        float w, h;
        objSize(*o, w, h);
        r = y ? o->y + h * std::fabs(o->scaleY) / 2 : o->x + w * std::fabs(o->scaleX) / 2;
    } else if (Character* c = charOf(P(L), tag)) r = y ? c->ay - c->refH / 2 : c->ax;
    pushNum(L, r);
    return 1;
}
LUAFN(getMidpointX) { return midpoint(L, false); }
LUAFN(getMidpointY) { return midpoint(L, true); }

// ---- animaciones
static void addAnim(LuaObj& o, const std::string& name, const std::string& prefix, const std::vector<int>& idx, int fps, bool loop) {
    if (!o.atlas) return;
    LuaObj::Anim a;
    a.frames = o.atlas->anim(prefix, idx);
    a.fps = std::max(1, fps);
    a.loop = loop;
    if (a.frames.empty()) return;
    o.anims[name] = a;
    if (o.cur.empty()) o.play(name, true);
}
LUAFN(addAnimationByPrefix) {
    if (LuaObj* o = P(L).obj(argS(L, 1))) addAnim(*o, argS(L, 2), argS(L, 3), {}, (int)argN(L, 4, 24), argB(L, 5, true));
    return 0;
}
LUAFN(addAnimationByIndices) {
    std::vector<int> idx;
    if (lua_istable(L, 4)) {
        for (lua_Integer i = 1; i <= (lua_Integer)lua_rawlen(L, 4) && i < 10000; i++) {
            lua_rawgeti(L, 4, i);
            idx.push_back((int)argN(L, -1));
            lua_pop(L, 1);
        }
    } else {
        std::string s = argS(L, 4);
        for (size_t a = 0; a < s.size();) {
            size_t b = s.find(',', a);
            if (b == std::string::npos) b = s.size();
            idx.push_back(atoi(s.substr(a, b - a).c_str()));
            a = b + 1;
        }
    }
    if (LuaObj* o = P(L).obj(argS(L, 1))) addAnim(*o, argS(L, 2), argS(L, 3), idx, (int)argN(L, 5, 24), argB(L, 6, false));
    return 0;
}
LUAFN(playAnim) {
    std::string tag = argS(L, 1), anim = argS(L, 2);
    if (LuaObj* o = P(L).obj(tag)) o->play(anim, argB(L, 3, false));
    else if (Character* c = charOf(P(L), tag)) {
        if (c->has(anim)) c->playSpecial(anim, c->animLength(anim));
    }
    return 0;
}
LUAFN(addOffset) {
    std::string tag = argS(L, 1), anim = argS(L, 2);
    float x = (float)argN(L, 3), y = (float)argN(L, 4);
    if (LuaObj* o = P(L).obj(tag)) {
        auto it = o->anims.find(anim);
        if (it != o->anims.end()) it->second.ox = x, it->second.oy = y;
    } else if (Character* c = charOf(P(L), tag)) {
        auto it = c->anims.find(anim);
        if (it != c->anims.end()) it->second.ox = x, it->second.oy = y;
    }
    return 0;
}
LUAFN(characterPlayAnim) {
    Character& c = P(L).charByName(argS(L, 1));
    std::string anim = argS(L, 2);
    if (c.has(anim)) c.playSpecial(anim, c.animLength(anim));
    return 0;
}
LUAFN(characterDance) {
    Character& c = P(L).charByName(argS(L, 1));
    c.special = 0;
    if (c.ok) c.dance();
    return 0;
}

// ---- textos
LUAFN(makeLuaText) {
    std::string tag = argS(L, 1);
    LuaObj& o = newObj(P(L), tag, (float)argN(L, 4), (float)argN(L, 5));
    o.isText = true;
    o.text = argS(L, 2);
    o.width = (float)argN(L, 3);
    o.cam = CAM_HUD;
    o.align = 1;
    o.scrollX = o.scrollY = 0;
    return 0;
}
static LuaObj* textArg(lua_State* L) {
    LuaObj* o = P(L).obj(argS(L, 1));
    return o && o->isText ? o : nullptr;
}
LUAFN(setTextString) {
    if (LuaObj* o = textArg(L)) o->text = argS(L, 2);
    return 0;
}
LUAFN(getTextString) {
    LuaObj* o = textArg(L);
    lua_pushstring(L, o ? o->text.c_str() : "");
    return 1;
}
LUAFN(setTextSize) {
    if (LuaObj* o = textArg(L)) o->size = (float)std::max(1.0, argN(L, 2, 16));
    return 0;
}
LUAFN(setTextWidth) {
    if (LuaObj* o = textArg(L)) o->width = (float)argN(L, 2);
    return 0;
}
LUAFN(setTextColor) {
    if (LuaObj* o = textArg(L)) {
        SDL_Color c = argColor(L, 2);
        o->r = c.r, o->g = c.g, o->b = c.b;
    }
    return 0;
}
LUAFN(setTextAlignment) {
    if (LuaObj* o = textArg(L)) {
        std::string a = lower(argS(L, 2, "left"));
        o->align = a == "center" ? 1 : a == "right" ? 2 : 0;
    }
    return 0;
}
LUAFN(setTextBorder) {
    if (LuaObj* o = textArg(L)) o->border = (float)argN(L, 2);
    return 0;
}

// ---- tweens y temporizadores
static void cancelTweenTag(Play& p, const std::string& tag) {
    p.tweens.erase(std::remove_if(p.tweens.begin(), p.tweens.end(), [&](const Tween& t) { return t.tag == tag; }), p.tweens.end());
}
static void addTween(Play& p, Tween t) {
    cancelTweenTag(p, t.tag);
    if (t.dur <= 0) t.dur = 0.001;
    p.tweens.push_back(t);
}
static int tweenProp(lua_State* L, const char* prop) {
    Tween t;
    t.tag = argS(L, 1);
    t.obj = argS(L, 2);
    t.prop = prop;
    t.to = argN(L, 3);
    t.dur = argN(L, 4, 1);
    t.ease = argS(L, 5, "linear");
    LVal cur;
    if (property(P(L), t.obj + "." + t.prop, nullptr, cur)) {
        t.from = toNum(cur);
        addTween(P(L), t);
    } else S(L).report("tween:" + t.obj, "tween sobre objeto no soportado: " + t.obj);
    return 0;
}
LUAFN(doTweenX) { return tweenProp(L, "x"); }
LUAFN(doTweenY) { return tweenProp(L, "y"); }
LUAFN(doTweenAlpha) { return tweenProp(L, "alpha"); }
LUAFN(doTweenAngle) { return tweenProp(L, "angle"); }
LUAFN(doTweenZoom) { return tweenProp(L, "zoom"); }
LUAFN(doTweenColor) {
    Tween t;
    t.tag = argS(L, 1);
    t.obj = argS(L, 2);
    t.prop = "color";
    t.isColor = true;
    SDL_Color c = argColor(L, 3);
    t.to = (c.r << 16) | (c.g << 8) | c.b;
    t.dur = argN(L, 4, 1);
    t.ease = argS(L, 5, "linear");
    LVal cur;
    if (property(P(L), t.obj + ".color", nullptr, cur)) {
        t.from = (uint32_t)(long long)toNum(cur) & 0xFFFFFF;
        addTween(P(L), t);
    }
    return 0;
}
static int noteTween(lua_State* L, const char* prop) {
    Tween t;
    t.tag = argS(L, 1);
    t.noteStrum = (int)argN(L, 2);
    t.prop = prop;
    if (t.noteStrum < 0 || t.noteStrum > 7) return 0;
    t.to = argN(L, 3);
    t.dur = argN(L, 4, 1);
    t.ease = argS(L, 5, "linear");
    LVal cur;
    strumProp(P(L), t.noteStrum, t.prop, nullptr, cur);
    t.from = toNum(cur);
    addTween(P(L), t);
    return 0;
}
LUAFN(noteTweenX) { return noteTween(L, "x"); }
LUAFN(noteTweenY) { return noteTween(L, "y"); }
LUAFN(noteTweenAlpha) { return noteTween(L, "alpha"); }
LUAFN(noteTweenAngle) { return noteTween(L, "angle"); }
LUAFN(cancelTween) {
    cancelTweenTag(P(L), argS(L, 1));
    return 0;
}
static void cancelTimerTag(Play& p, const std::string& tag) {
    p.timers.erase(std::remove_if(p.timers.begin(), p.timers.end(), [&](const LuaTimer& t) { return t.tag == tag; }), p.timers.end());
}
LUAFN(runTimer) {
    LuaTimer t;
    t.tag = argS(L, 1);
    t.dur = std::max(0.001, argN(L, 2, 1));
    t.loops = (int)argN(L, 3, 1);
    cancelTimerTag(P(L), t.tag);
    if (P(L).timers.size() < 512) P(L).timers.push_back(t);
    return 0;
}
LUAFN(cancelTimer) {
    cancelTimerTag(P(L), argS(L, 1));
    return 0;
}

// ---- camara
LUAFN(cameraShake) {
    P(L).cam[camOf(argS(L, 1, "game"))].shake((float)argN(L, 2), (float)argN(L, 3));
    return 0;
}
LUAFN(cameraFlash) {
    Camera& c = P(L).cam[camOf(argS(L, 1, "game"))];
    c.flash = argColor(L, 2);
    c.flashDur = c.flashT = (float)argN(L, 3, 1);
    return 0;
}
LUAFN(cameraSetTarget) {
    Play& p = P(L);
    Character& c = p.charByName(argS(L, 1));
    p.camTargetX = c.ax;
    p.camTargetY = c.ay - c.refH / 2 - 100;
    return 0;
}

// ---- juego
LUAFN(getSongPosition) {
    lua_pushnumber(L, P(L).songPos);
    return 1;
}
LUAFN(setHealth) {
    P(L).health = (float)std::min(2.0, argN(L, 1));
    return 0;
}
LUAFN(getHealth) {
    lua_pushnumber(L, P(L).health);
    return 1;
}
LUAFN(addHealth) {
    P(L).health = (float)std::min(2.0, P(L).health + argN(L, 1));
    return 0;
}
LUAFN(addScore) { P(L).score += (int)argN(L, 1); return 0; }
LUAFN(setScore) { P(L).score = (int)argN(L, 1); return 0; }
LUAFN(addMisses) { P(L).misses += (int)argN(L, 1); return 0; }
LUAFN(setMisses) { P(L).misses = (int)argN(L, 1); return 0; }
LUAFN(addHits) { P(L).hits += (int)argN(L, 1); return 0; }
LUAFN(setHits) { P(L).hits = (int)argN(L, 1); return 0; }
LUAFN(triggerEvent) {
    P(L).triggerEvent(argS(L, 1), argS(L, 2), argS(L, 3), P(L).songPos);
    return 0;
}
LUAFN(startCountdown) { P(L).startCountdown(); return 0; }
LUAFN(endSong) { P(L).endSong(); return 0; }
LUAFN(exitSong) { P(L).wantQuit = true; return 0; }
LUAFN(restartSong) { P(L).wantRestart = true; return 0; }
LUAFN(getCharacterX) {
    lua_pushnumber(L, P(L).charByName(argS(L, 1)).ax - P(L).charByName(argS(L, 1)).refW / 2);
    return 1;
}
LUAFN(getCharacterY) {
    lua_pushnumber(L, P(L).charByName(argS(L, 1)).ay - P(L).charByName(argS(L, 1)).refH);
    return 1;
}
LUAFN(setCharacterX) {
    Character& c = P(L).charByName(argS(L, 1));
    c.ax = (float)argN(L, 2) + c.refW / 2;
    return 0;
}
LUAFN(setCharacterY) {
    Character& c = P(L).charByName(argS(L, 1));
    c.ay = (float)argN(L, 2) + c.refH;
    return 0;
}

// ---- entrada
static std::string keyName(std::string k) {
    k = lower(k);
    static const std::map<std::string, std::string> alias = {{"zero", "0"}, {"one", "1"},   {"two", "2"},   {"three", "3"},
                                                             {"four", "4"}, {"five", "5"},  {"six", "6"},   {"seven", "7"},
                                                             {"eight", "8"}, {"nine", "9"}, {"enter", "return"},
                                                             {"shift", "left shift"}, {"control", "left ctrl"}};
    auto it = alias.find(k);
    return it == alias.end() ? k : it->second;
}
static std::string keyArg(lua_State* L) {
    std::string k = keyName(argS(L, 1));
    if (k == "space") P(L).touchSpace = true;
    return k;
}
LUAFN(keyPressed) {
    lua_pushboolean(L, inputKeyHeld(keyArg(L)));
    return 1;
}
LUAFN(keyJustPressed) {
    lua_pushboolean(L, inputKeyJustPressed(keyArg(L)));
    return 1;
}
LUAFN(keyReleased) {
    lua_pushboolean(L, inputKeyJustReleased(keyArg(L)));
    return 1;
}
LUAFN(mouseClicked) {
    lua_pushboolean(L, gTap.valid);
    return 1;
}
LUAFN(getMouseX) {
    lua_pushnumber(L, gTap.x);
    return 1;
}
LUAFN(getMouseY) {
    lua_pushnumber(L, gTap.y);
    return 1;
}

// ---- sonido e imagenes
static std::map<std::string, Pcm*> gSounds;  // cache: el mezclador puede seguir leyendolos
static Pcm* loadSound(lua_State* L, const std::string& n, const char* dir) {
    std::string path = modFind(std::string(dir) + "/" + n + ".ogg");
    if (path.empty()) path = modFind("sounds/" + n + ".ogg");
    bool wav = false;
    if (path.empty()) path = "assets/sfx/" + n + ".wav", wav = true;
    if (!audioOk()) return nullptr;
    auto it = gSounds.find(path);
    if (it == gSounds.end()) it = gSounds.emplace(path, wav ? audioLoadWav(path) : audioLoadOgg(path)).first;
    if (!it->second) S(L).report("snd:" + n, "sonido no encontrado: " + std::string(dir) + "/" + n + ".ogg");
    return it->second;
}
static float volArg(lua_State* L, int i, double def = 1) { return (float)std::max(0.0, std::min(1.0, argN(L, i, def))); }
static const char* MUSIC = "__music";
static std::string soundTag(lua_State* L) {
    std::string t = argS(L, 1);
    return t.empty() ? MUSIC : t;
}
static int soundId(lua_State* L) {
    auto it = P(L).sounds.find(soundTag(L));
    return it == P(L).sounds.end() ? 0 : it->second;
}
static void startSound(Play& p, const std::string& tag, Pcm* pcm, float vol, bool loop) {
    auto it = p.sounds.find(tag);
    if (it != p.sounds.end()) audioSoundStop(it->second), p.sounds.erase(it);
    int id = audioSoundPlay(pcm, vol, loop);
    if (id) p.sounds[tag] = id;
}
LUAFN(playSound) {
    std::string n = argS(L, 1), tag = argS(L, 3);
    Pcm* pcm = loadSound(L, n, "sounds");
    if (!pcm) return 0;
    if (tag.empty()) audioPlaySfx(pcm, volArg(L, 2));
    else startSound(P(L), tag, pcm, volArg(L, 2), argB(L, 4));
    return 0;
}
LUAFN(playMusic) {
    if (Pcm* pcm = loadSound(L, argS(L, 1), "music")) startSound(P(L), MUSIC, pcm, volArg(L, 2), argB(L, 3));
    return 0;
}
LUAFN(precacheSound) {
    loadSound(L, argS(L, 1), "sounds");
    return 0;
}
LUAFN(precacheMusic) {
    loadSound(L, argS(L, 1), "music");
    return 0;
}
LUAFN(stopSound) {
    audioSoundStop(soundId(L));
    P(L).sounds.erase(soundTag(L));
    return 0;
}
LUAFN(pauseSound) { audioSoundPause(soundId(L), true); return 0; }
LUAFN(resumeSound) { audioSoundPause(soundId(L), false); return 0; }
LUAFN(soundFadeIn) {
    audioSoundFade(soundId(L), argN(L, 2, 1), volArg(L, 3, 0), volArg(L, 4, 1));
    return 0;
}
LUAFN(soundFadeOut) {
    int id = soundId(L);
    audioSoundFade(id, argN(L, 2, 1), audioSoundGetVolume(id), volArg(L, 3, 0));
    return 0;
}
LUAFN(soundFadeCancel) {
    int id = soundId(L);
    audioSoundSetVolume(id, audioSoundGetVolume(id));
    return 0;
}
LUAFN(setSoundVolume) { audioSoundSetVolume(soundId(L), volArg(L, 2)); return 0; }
LUAFN(getSoundVolume) { lua_pushnumber(L, audioSoundGetVolume(soundId(L))); return 1; }
LUAFN(setSoundTime) { audioSoundSetTime(soundId(L), argN(L, 2)); return 0; }
LUAFN(getSoundTime) { lua_pushnumber(L, audioSoundGetTime(soundId(L))); return 1; }
LUAFN(luaSoundExists) { lua_pushboolean(L, P(L).sounds.count(argS(L, 1)) > 0); return 1; }

// ---- varios scripts hablando entre si
static std::vector<LVal> tableArgs(lua_State* L, int i) {
    std::vector<LVal> a;
    if (lua_istable(L, i))
        for (lua_Integer k = 1; k <= (lua_Integer)lua_rawlen(L, i) && k <= 16; k++) {
            lua_rawgeti(L, i, k);
            a.push_back(toVal(L, -1));
            lua_pop(L, 1);
        }
    return a;
}
LUAFN(callOnLuas) {
    bool skipSelf = argB(L, 4, true);
    S(L).host->callOthers(skipSelf ? &S(L) : nullptr, argS(L, 1), tableArgs(L, 2));
    return 0;
}
LUAFN(callScript) {
    Script* s = S(L).host->find(argS(L, 1));
    if (!s) return 0;
    push(L, S(L).host->callOne(*s, argS(L, 2), tableArgs(L, 3)));
    return 1;
}
LUAFN(setOnLuas) {
    S(L).host->setGlobal(argS(L, 1), toVal(L, 2));
    return 0;
}
LUAFN(getGlobalFromScript) {
    Script* s = S(L).host->find(argS(L, 1));
    push(L, s ? S(L).host->getFrom(*s, argS(L, 2)) : LVal());
    return 1;
}
LUAFN(setGlobalFromScript) {
    if (Script* s = S(L).host->find(argS(L, 1))) S(L).host->setIn(*s, argS(L, 2), toVal(L, 3));
    return 0;
}
LUAFN(isRunning) {
    lua_pushboolean(L, S(L).host->find(argS(L, 1)) != nullptr);
    return 1;
}
LUAFN(removeLuaScript) {
    if (Script* s = S(L).host->find(argS(L, 1))) s->closed = true;
    return 0;
}

// ---- tweens de varias propiedades, efectos y archivos
LUAFN(startTween) {
    std::string tag = argS(L, 1), vars = argS(L, 2);
    if (!lua_istable(L, 3)) return 0;
    Tween base;
    base.tag = tag;
    base.obj = vars;
    base.dur = std::max(0.001, argN(L, 4, 1));
    base.ease = "linear";
    if (lua_istable(L, 5)) {
        lua_getfield(L, 5, "ease");
        base.ease = argS(L, -1, "linear");
        lua_getfield(L, 5, "onComplete");
        base.onComplete = argS(L, -1);
        lua_pop(L, 2);
    }
    cancelTweenTag(P(L), tag);
    bool first = true;
    lua_pushnil(L);
    while (lua_next(L, 3)) {
        if (lua_type(L, -2) == LUA_TSTRING) {
            Tween t = base;
            t.prop = lua_tostring(L, -2);
            t.to = argN(L, -1);
            LVal cur;
            if (property(P(L), vars + "." + t.prop, nullptr, cur) && P(L).tweens.size() < 1024) {
                t.from = toNum(cur);
                t.notify = first;
                first = false;
                P(L).tweens.push_back(t);
            } else S(L).report("tween:" + vars + t.prop, "tween no soportado: " + vars + "." + t.prop);
        }
        lua_pop(L, 1);
    }
    return 0;
}
LUAFN(cameraFade) {
    Camera& c = P(L).cam[camOf(argS(L, 1, "game"))];
    if (c.fading && !argB(L, 4) && c.fadeT > 0) return 0;
    c.fadeColor = argColor(L, 2);
    c.fadeDur = c.fadeT = (float)std::max(0.001, argN(L, 3, 1));
    c.fadeIn = argB(L, 5);
    c.fading = true;
    return 0;
}
LUAFN(setBlendMode) {
    if (LuaObj* o = P(L).obj(argS(L, 1))) {
        std::string m = lower(argS(L, 2, "normal"));
        o->blend = m == "add" || m == "screen" ? SDL_BLENDMODE_ADD : m == "multiply" ? SDL_BLENDMODE_MOD : SDL_BLENDMODE_BLEND;
        lua_pushboolean(L, 1);
        return 1;
    }
    lua_pushboolean(L, 0);
    return 1;
}
LUAFN(loadGraphic) {
    std::string img = argS(L, 2);
    if (LuaObj* o = P(L).obj(argS(L, 1))) {
        std::string path = findImage(img, ".png");
        Tex* t = path.empty() ? nullptr : getTex(path);
        if (!t) {
            S(L).report("img:" + img, "imagen no encontrada: images/" + img + ".png");
            return 0;
        }
        o->tex = t, o->w = (float)t->w, o->h = (float)t->h;
        o->graphic = false;
        o->atlas.reset();
        o->anims.clear();
        o->cur.clear();
    }
    return 0;
}
LUAFN(loadFrames) {
    std::string img = argS(L, 2);
    if (LuaObj* o = P(L).obj(argS(L, 1))) {
        std::string png = findImage(img, ".png"), xml = findImage(img, ".xml");
        std::unique_ptr<Atlas> a(new Atlas());
        if (png.empty() || xml.empty() || !a->load(xml, png, 1)) {
            S(L).report("img:" + img, "atlas no encontrado: images/" + img);
            return 0;
        }
        o->anims.clear();  // apuntaban al atlas anterior
        o->cur.clear();
        o->graphic = false;
        o->atlas = std::move(a);
    }
    return 0;
}
LUAFN(setHealthBarColors) {
    std::string l = argS(L, 1), r = argS(L, 2);
    if (!l.empty()) P(L).opp.color = argColor(L, 1);
    if (!r.empty()) P(L).bf.color = argColor(L, 2);
    return 0;
}
static bool boundsOf(Play& p, const std::string& tag, float& x, float& y, float& w, float& h) {
    if (LuaObj* o = p.obj(tag)) {
        objSize(*o, w, h);
        w *= std::fabs(o->scaleX), h *= std::fabs(o->scaleY);
        x = o->x, y = o->y;
        return true;
    }
    if (Character* c = charOf(p, tag)) {
        x = c->ax - c->refW / 2, y = c->ay - c->refH, w = c->refW, h = c->refH;
        return true;
    }
    return false;
}
LUAFN(objectsOverlap) {
    float ax, ay, aw, ah, bx, by, bw, bh;
    bool ok = boundsOf(P(L), argS(L, 1), ax, ay, aw, ah) && boundsOf(P(L), argS(L, 2), bx, by, bw, bh);
    lua_pushboolean(L, ok && ax < bx + bw && bx < ax + aw && ay < by + bh && by < ay + ah);
    return 1;
}
LUAFN(getTextFromFile) {
    std::string path = modFind(argS(L, 1));  // solo dentro de los mods (modFind rechaza "..")
    std::vector<uint8_t> d;
    if (!path.empty()) d = readFile(path);
    if (path.empty() || d.size() > 1024 * 1024) lua_pushnil(L);
    else lua_pushlstring(L, (const char*)d.data(), d.size());
    return 1;
}
// cosas sin equivalente que no cambian la jugabilidad: se ignoran sin avisar
LUAFN(ignored) { return 0; }
LUAFN(precacheImage) {
    std::string path = findImage(argS(L, 1), ".png");
    if (!path.empty()) getTex(path);
    return 0;
}

// ---- varios
LUAFN(getRandomInt) {
    long long a = (long long)argN(L, 1), b = (long long)argN(L, 2, 1);
    if (b < a) std::swap(a, b);
    lua_pushinteger(L, a + (long long)((double)rand() / ((double)RAND_MAX + 1) * (double)(b - a + 1)));
    return 1;
}
LUAFN(getRandomFloat) {
    double a = argN(L, 1), b = argN(L, 2, 1);
    lua_pushnumber(L, a + (double)rand() / RAND_MAX * (b - a));
    return 1;
}
LUAFN(getRandomBool) {
    lua_pushboolean(L, (double)rand() / RAND_MAX * 100.0 < argN(L, 1, 50));
    return 1;
}
LUAFN(getColorFromHex) {
    lua_pushinteger(L, (lua_Integer)(0xFF000000u | parseColor(argS(L, 1))));
    return 1;
}
LUAFN(debugPrint) {
    std::string s;
    for (int i = 1; i <= lua_gettop(L); i++) {
        size_t len = 0;
        const char* t = luaL_tolstring(L, i, &len);
        s.append(t, len);
        lua_pop(L, 1);
    }
    P(L).debugPrint(s);
    return 0;
}
LUAFN(closeScript) {
    S(L).closed = true;
    return 0;
}
LUAFN(addLuaScript) {
    std::string n = argS(L, 1);
    if (n.size() < 4 || n.compare(n.size() - 4, 4, ".lua") != 0) n += ".lua";
    std::string path = modFind(n);
    if (!path.empty()) S(L).host->add(path);
    else S(L).report("add:" + n, "script no encontrado: " + n);
    return 0;
}
LUAFN(checkFileExists) {
    std::string f = argS(L, 1);
    lua_pushboolean(L, f.find("..") == std::string::npos && !modFind(f).empty());
    return 1;
}
LUAFN(stringStartsWith) {
    std::string a = argS(L, 1), b = argS(L, 2);
    lua_pushboolean(L, a.rfind(b, 0) == 0);
    return 1;
}
LUAFN(stringEndsWith) {
    std::string a = argS(L, 1), b = argS(L, 2);
    lua_pushboolean(L, a.size() >= b.size() && a.compare(a.size() - b.size(), b.size(), b) == 0);
    return 1;
}
LUAFN(stringTrim) {
    std::string a = argS(L, 1);
    size_t s = a.find_first_not_of(" \t\r\n"), e = a.find_last_not_of(" \t\r\n");
    a = s == std::string::npos ? "" : a.substr(s, e - s + 1);
    lua_pushstring(L, a.c_str());
    return 1;
}
LUAFN(stringSplit) {
    std::string a = argS(L, 1), sep = argS(L, 2, ",");
    lua_newtable(L);
    int i = 1;
    size_t p = 0;
    while (!sep.empty()) {
        size_t e = a.find(sep, p);
        lua_pushstring(L, a.substr(p, e == std::string::npos ? std::string::npos : e - p).c_str());
        lua_rawseti(L, -2, i++);
        if (e == std::string::npos) break;
        p = e + sep.size();
    }
    return 1;
}

// datos guardados: se escriben en luasave.json (flushSaveData o al salir de la cancion)
static std::map<std::string, LVal> gSaveData;
static bool gSaveLoaded = false, gSaveDirty = false;

static std::string savePath() {
    char* p = SDL_GetPrefPath("FNF", "FNFMobile");
    std::string s = p ? std::string(p) + "luasave.json" : "luasave.json";
    if (p) SDL_free(p);
    return s;
}
static void loadSave() {
    if (gSaveLoaded) return;
    gSaveLoaded = true;
    std::vector<uint8_t> d = readFile(savePath());
    nlohmann::json j = nlohmann::json::parse(d.begin(), d.end(), nullptr, false);
    if (!j.is_object()) return;
    for (auto& it : j.items()) {
        if (it.value().is_number()) gSaveData[it.key()] = LVal(it.value().get<double>());
        else if (it.value().is_boolean()) gSaveData[it.key()] = LVal(it.value().get<bool>());
        else if (it.value().is_string()) gSaveData[it.key()] = LVal(it.value().get<std::string>());
    }
}
static void flushSave() {
    if (!gSaveDirty) return;
    nlohmann::json j = nlohmann::json::object();
    for (auto& it : gSaveData) {
        if (it.second.type == LVal::NUM) j[it.first] = it.second.n;
        else if (it.second.type == LVal::BOOL) j[it.first] = it.second.b;
        else if (it.second.type == LVal::STR) j[it.first] = it.second.s;
    }
    // texto que no sea UTF-8 valido se sustituye en vez de lanzar un error
    std::string text = j.dump(1, ' ', false, nlohmann::json::error_handler_t::replace);
    if (FILE* f = fopen(savePath().c_str(), "w")) {
        fwrite(text.data(), 1, text.size(), f);
        fclose(f);
        gSaveDirty = false;
    }
}
Scripts::~Scripts() { flushSave(); }

LUAFN(initSaveData) {
    loadSave();
    return 0;
}
LUAFN(flushSaveData) {
    flushSave();
    return 0;
}
LUAFN(eraseSaveData) {
    loadSave();
    std::string prefix = argS(L, 1) + "/";
    for (auto it = gSaveData.begin(); it != gSaveData.end();)
        if (it->first.rfind(prefix, 0) == 0) it = gSaveData.erase(it), gSaveDirty = true;
        else ++it;
    return 0;
}
LUAFN(setDataFromSave) {
    loadSave();
    std::string key = argS(L, 1) + "/" + argS(L, 2);
    LVal v = toVal(L, 3);
    size_t total = key.size() + v.s.size();
    for (auto& it : gSaveData) total += it.first.size() + it.second.s.size() + 8;
    if (total > 256 * 1024) {
        S(L).report("save", "datos guardados llenos (256 KB)");
        return 0;
    }
    gSaveData[key] = v;
    gSaveDirty = true;
    return 0;
}
LUAFN(getDataFromSave) {
    loadSave();
    auto it = gSaveData.find(argS(L, 1) + "/" + argS(L, 2));
    if (it != gSaveData.end()) push(L, it->second);
    else if (lua_gettop(L) >= 3) lua_pushvalue(L, 3);
    else lua_pushnil(L);
    return 1;
}

static void rawGetGlobal(lua_State* L, const char* name);
static int protectedCall(Script& s, int nargs, int nret);
#include "script_haxe.inl"
#include "script_extra.inl"

static bool pushVar(lua_State* L, const std::string& name) {
    auto& vars = S(L).host->vars;
    auto it = vars.find(name);
    if (it == vars.end()) return false;
    toLua(L, it->second);
    return true;
}
static bool setVarProp(lua_State* L, const std::string& name, int i) {
    auto it = S(L).host->vars.find(name);
    if (it == S(L).host->vars.end()) return false;
    it->second = fromLua(L, i);
    return true;
}

// funciones de Psych que aun no existen: avisan una vez en vez de romper el callback
static int l_unsupported(lua_State* L) {
    std::string n = lua_tostring(L, lua_upvalueindex(1));
    S(L).report("fn:" + n, n + "() no esta soportada");
    return 0;
}

#define REG(n) {#n, l_##n}
static const luaL_Reg API[] = {
    REG(getProperty), REG(setProperty), REG(getPropertyFromGroup), REG(setPropertyFromGroup), REG(getPropertyFromClass),
    REG(setPropertyFromClass), REG(makeLuaSprite), REG(makeAnimatedLuaSprite), REG(makeGraphic), REG(addLuaSprite),
    REG(addLuaText), REG(removeLuaSprite), {"removeLuaText", l_removeLuaSprite}, REG(setObjectCamera), REG(getObjectOrder),
    REG(setObjectOrder), REG(scaleObject), REG(setGraphicSize), REG(updateHitbox), REG(setScrollFactor), REG(screenCenter),
    REG(luaSpriteExists), REG(luaTextExists), REG(getMidpointX), REG(getMidpointY),
    {"getGraphicMidpointX", l_getMidpointX}, {"getGraphicMidpointY", l_getMidpointY},
    REG(addAnimationByPrefix), {"addAnimation", l_addAnimationByPrefix}, REG(addAnimationByIndices), REG(playAnim),
    {"objectPlayAnimation", l_playAnim}, {"luaSpritePlayAnimation", l_playAnim}, {"luaSpriteAddAnimationByPrefix", l_addAnimationByPrefix},
    REG(addOffset), REG(characterPlayAnim), REG(characterDance), REG(makeLuaText), REG(setTextString), REG(getTextString),
    REG(setTextSize), REG(setTextWidth), REG(setTextColor), REG(setTextAlignment), REG(setTextBorder), REG(doTweenX), REG(doTweenY),
    REG(doTweenAlpha), REG(doTweenAngle), REG(doTweenZoom), REG(doTweenColor), REG(noteTweenX), REG(noteTweenY),
    REG(noteTweenAlpha), REG(noteTweenAngle), REG(cancelTween), REG(runTimer), REG(cancelTimer), REG(cameraShake),
    REG(cameraFlash), REG(cameraSetTarget), REG(getSongPosition), REG(setHealth), REG(getHealth), REG(addHealth), REG(addScore),
    REG(setScore), REG(addMisses), REG(setMisses), REG(addHits), REG(setHits), REG(triggerEvent), REG(startCountdown),
    REG(endSong), REG(exitSong), REG(restartSong), REG(getCharacterX), REG(getCharacterY), REG(setCharacterX),
    REG(setCharacterY), REG(keyPressed), {"keyboardPressed", l_keyPressed}, REG(keyJustPressed),
    {"keyboardJustPressed", l_keyJustPressed}, REG(keyReleased), {"keyboardReleased", l_keyReleased}, REG(mouseClicked),
    {"mousePressed", l_mouseClicked}, REG(getMouseX), REG(getMouseY), REG(playSound), REG(precacheImage), REG(getRandomInt),
    REG(getRandomFloat), REG(getRandomBool), REG(getColorFromHex), {"FlxColor", l_getColorFromHex}, {"getColorFromString", l_getColorFromHex},
    REG(debugPrint), {"close", l_closeScript}, REG(addLuaScript), REG(checkFileExists), REG(stringStartsWith),
    REG(stringEndsWith), REG(stringTrim), REG(stringSplit), REG(setDataFromSave), REG(getDataFromSave), REG(initSaveData),
    REG(flushSaveData), REG(eraseSaveData), REG(playMusic), REG(precacheSound), REG(precacheMusic), REG(stopSound),
    REG(pauseSound), REG(resumeSound), REG(soundFadeIn), REG(soundFadeOut), REG(soundFadeCancel), REG(setSoundVolume),
    REG(getSoundVolume), REG(setSoundTime), REG(getSoundTime), REG(luaSoundExists), REG(callOnLuas), REG(callScript),
    REG(setOnLuas), REG(getGlobalFromScript), REG(setGlobalFromScript), REG(isRunning), REG(removeLuaScript), REG(startTween),
    REG(cameraFade), REG(setBlendMode), REG(loadGraphic), REG(loadFrames), REG(setHealthBarColors), REG(objectsOverlap),
    REG(getTextFromFile), {"setTextFont", l_ignored}, {"setTextItalic", l_ignored}, {"setTextAutoSize", l_ignored},
    {"addCharacterToList", l_ignored}, {"setTimeBarColors", l_ignored}, {"setTextHeight", l_ignored}, {"updateScoreText", l_ignored},
    {"updateHitboxFromGroup", l_ignored},
    REG(setCameraFollowPoint), REG(addCameraFollowPoint), REG(getCameraFollowX), REG(getCameraFollowY), REG(setCameraScroll),
    REG(addCameraScroll), REG(getCameraScrollX), REG(getCameraScrollY), REG(getScreenPositionX), REG(getScreenPositionY),
    REG(setRatingPercent), REG(setRatingName), REG(setRatingFC), REG(getTextSize), REG(getTextWidth), REG(getTextFont),
    REG(setSoundPitch), REG(getSoundPitch), REG(musicFadeIn), REG(musicFadeOut), REG(anyGamepadPressed),
    REG(anyGamepadJustPressed), REG(anyGamepadReleased), REG(gamepadPressed), REG(gamepadJustPressed), REG(gamepadReleased),
    REG(gamepadAnalogX), REG(gamepadAnalogY), REG(mouseReleased), REG(setVar), REG(getVar), REG(removeVar),
    REG(getPropertyLuaSprite), REG(setPropertyLuaSprite), REG(addAnimationByIndicesLoop),
    {"luaSpriteAddAnimationByIndices", l_addAnimationByIndices}, {"luaSpriteMakeGraphic", l_makeGraphic},
    {"scaleLuaSprite", l_scaleObject}, {"setLuaSpriteCamera", l_setObjectCamera}, {"setLuaSpriteScrollFactor", l_setScrollFactor},
    {"getColorFromName", l_getColorFromHex}, REG(addHScript), REG(removeHScript), REG(getRunningScripts), REG(setOnScripts),
    REG(setOnHScript), REG(callOnScripts), REG(callOnHScript), REG(saveFile), REG(deleteFile), REG(directoryFileList),
    REG(getModSetting), REG(loadSong), REG(startVideo), REG(startDialogue), REG(openCustomSubstate), REG(closeCustomSubstate),
    REG(insertToCustomSubstate), REG(loadMultipleFrames), REG(addToGroup), REG(removeFromGroup), REG(callMethod),
    REG(callMethodFromClass), REG(instanceArg), REG(createInstance), REG(addInstance), REG(runHaxeCode), REG(runHaxeFunction),
    {"addHaxeLibrary", l_ignored},
    {"initLuaShader", l_shaderFalse}, {"setSpriteShader", l_shaderFalse}, {"removeSpriteShader", l_shaderFalse},
    {"setShaderBool", l_shaderFalse}, {"setShaderBoolArray", l_shaderFalse}, {"setShaderInt", l_shaderFalse},
    {"setShaderIntArray", l_shaderFalse}, {"setShaderFloat", l_shaderFalse}, {"setShaderFloatArray", l_shaderFalse},
    {"setShaderSampler2D", l_shaderFalse}, {"getShaderBool", l_shaderFalse}, {"getShaderInt", l_shaderZero},
    {"getShaderFloat", l_shaderZero}, {"getShaderBoolArray", l_shaderTable}, {"getShaderIntArray", l_shaderTable},
    {"getShaderFloatArray", l_shaderTable}, {nullptr, nullptr}};

static const char* UNSUPPORTED[] = {"makeFlxAnimateSprite", "loadAnimateAtlas", "addAnimationBySymbol",
                                    "addAnimationBySymbolIndices", "noteTweenDirection", "getPixelColor"};

// compatibilidad con LuaJIT (Lua 5.1), que es lo que usa Psych Engine
static const char* PRELUDE = R"LUA(
unpack = unpack or table.unpack
math.pow = math.pow or function(a, b) return a ^ b end
math.atan2 = math.atan2 or math.atan
math.log10 = math.log10 or function(a) return math.log(a, 10) end
math.mod = math.mod or math.fmod
table.getn = table.getn or function(t) return #t end
string.gfind = string.gfind or string.gmatch
local rawformat = string.format
string.format = function(f, ...)
    local ok, r = pcall(rawformat, f, ...)
    if ok then return r end
    local a, i = table.pack(...), 0
    for spec in f:gsub("%%%%", ""):gmatch("%%[-+ #0-9.]*(%a)") do
        i = i + 1
        if (spec == "d" or spec == "i" or spec == "x" or spec == "X") and math.type(a[i]) == "float" then
            a[i] = math.floor(a[i])
        end
    end
    return rawformat(f, table.unpack(a, 1, a.n))
end
)LUA";

static int l_time(lua_State* L) {
    lua_pushinteger(L, (lua_Integer)(SDL_GetTicks() / 1000));
    return 1;
}
static int l_clock(lua_State* L) {
    lua_pushnumber(L, SDL_GetTicks() / 1000.0);
    return 1;
}

// ================================================================ estado de Lua
static void* limitedAlloc(void* ud, void* ptr, size_t osize, size_t nsize) {
    Script* s = static_cast<Script*>(ud);
    size_t old = ptr ? osize : 0;
    if (nsize == 0) {
        free(ptr);
        s->mem -= old;
        return nullptr;
    }
    if (s->running > 0 && nsize > old && s->mem + (nsize - old) > MEM_LIMIT) return nullptr;
    void* r = realloc(ptr, nsize);
    if (r) s->mem += nsize - old;
    return r;
}
static void budgetHook(lua_State* L, lua_Debug*) { luaL_error(L, "script detenido: bucle demasiado largo"); }
static void rawGetGlobal(lua_State* L, const char* name) {
    lua_pushglobaltable(L);
    lua_pushstring(L, name);
    lua_rawget(L, -2);
    lua_remove(L, -2);
}
static void rawSetGlobal(lua_State* L, const char* name, const LVal& v) {
    lua_pushglobaltable(L);
    lua_pushstring(L, name);
    push(L, v);
    lua_rawset(L, -3);
    lua_pop(L, 1);
}
static int protectedCall(Script& s, int nargs, int nret) {
    s.running++;
    int r = lua_pcall(s.L, nargs, nret, 0);
    s.running--;
    return r;
}
static void armBudget(lua_State* L) { lua_sethook(L, budgetHook, LUA_MASKCOUNT, 20000000); }

Script::~Script() {
    if (L) lua_close(L);
}
void Script::report(const std::string& key, const std::string& msg) {
    if (reported.size() < 200 && reported.insert(key).second) play->debugPrint(name + ": " + msg);
}

bool Scripts::add(const std::string& path) {
    for (auto& s : list)
        if (s->path == path && !s->closed) return true;
    if (list.size() >= 64) return false;
    std::vector<uint8_t> code = readFile(path);
    std::unique_ptr<Script> s(new Script());
    s->play = &play;
    s->host = this;
    s->path = path;
    s->name = path.substr(path.find_last_of('/') + 1);
    lua_State* L = lua_newstate(limitedAlloc, s.get());
    if (!L) return false;
    s->L = L;
    *static_cast<Script**>(lua_getextraspace(L)) = s.get();
    // sin io, os real ni package: un mod descargado no puede tocar archivos del telefono
    const luaL_Reg libs[] = {{LUA_GNAME, luaopen_base},      {LUA_TABLIBNAME, luaopen_table}, {LUA_STRLIBNAME, luaopen_string},
                             {LUA_MATHLIBNAME, luaopen_math}, {LUA_COLIBNAME, luaopen_coroutine}, {LUA_UTF8LIBNAME, luaopen_utf8},
                             {LUA_DBLIBNAME, luaopen_debug}};
    for (const auto& l : libs) {
        luaL_requiref(L, l.name, l.func, 1);
        lua_pop(L, 1);
    }
    for (const char* n : {"dofile", "loadfile", "load", "require"}) {
        lua_pushnil(L);
        lua_setglobal(L, n);
    }
    // de debug solo queda traceback
    lua_getglobal(L, "debug");
    lua_getfield(L, -1, "traceback");
    lua_newtable(L);
    lua_insert(L, -2);
    lua_setfield(L, -2, "traceback");
    lua_setglobal(L, "debug");
    lua_pop(L, 1);
    lua_newtable(L);
    lua_pushcfunction(L, l_time);
    lua_setfield(L, -2, "time");
    lua_pushcfunction(L, l_clock);
    lua_setfield(L, -2, "clock");
    lua_setglobal(L, "os");
    for (const char* n : UNSUPPORTED) {
        lua_pushstring(L, n);
        lua_pushcclosure(L, l_unsupported, 1);
        lua_setglobal(L, n);
    }
    lua_pushglobaltable(L);
    luaL_setfuncs(L, API, 0);
    lua_pop(L, 1);
    if (luaL_dostring(L, PRELUDE) != LUA_OK) {
        SDL_Log("prelude: %s", lua_tostring(L, -1));
        lua_pop(L, 1);
    }
    for (auto& g : globals) rawSetGlobal(L, g.first.c_str(), g.second);
    rawSetGlobal(L, "scriptName", path);
    std::string folder;
    for (auto& m : modsList())
        if (path.compare(0, m.root.size() + 1, m.root + "/") == 0) folder = m.dir;
    rawSetGlobal(L, "modFolder", folder);
    for (size_t i = 0; i < callbacks.size(); i++)
        if (callbacks[i].global) registerCallback(*s, i);
    armBudget(L);
    Script* sp = s.get();
    if (path.size() > 3 && path.compare(path.size() - 3, 3, ".hx") == 0) {
        sp->isHx = true;
        initInterp(*sp);
        std::string src(code.begin(), code.end());
        try {
            hx::Program prog = hx::parse(src);
            list.push_back(std::move(s));  // antes de ejecutar: puede registrar callbacks
            runHx(*sp, "carga", [&]() { return sp->hs->run(prog); });
        } catch (const hx::Error& e) {
            play.debugPrint(sp->name + ": " + e.what());
            return false;
        }
    } else {
        // modo "t": solo codigo fuente, nada de bytecode
        if (luaL_loadbufferx(L, (const char*)code.data(), code.size(), ("@" + s->name).c_str(), "t") != LUA_OK ||
            protectedCall(*s, 0, 0) != LUA_OK) {
            const char* e = lua_tostring(L, -1);
            play.debugPrint(e ? e : (s->name + ": error al cargar"));
            return false;
        }
        list.push_back(std::move(s));
    }
    SDL_Log("Script cargado: %s", path.c_str());
    if (loaded) {  // anadido con la partida en marcha
        callScript(*sp, "onCreate", {}, false);
        callScript(*sp, "onCreatePost", {}, false);
    }
    return true;
}

void Scripts::registerCallback(Script& s, size_t i) {
    lua_pushglobaltable(s.L);
    lua_pushstring(s.L, callbacks[i].name.c_str());
    lua_pushinteger(s.L, (lua_Integer)i);
    lua_pushcclosure(s.L, l_hxCallback, 1);
    lua_rawset(s.L, -3);
    lua_pop(s.L, 1);
}
void Scripts::addCallback(Script& s, const std::string& name, const hx::Val& fn, bool global) {
    if (name.empty()) return;
    size_t i = 0;
    for (; i < callbacks.size(); i++)
        if (callbacks[i].name == name && callbacks[i].global == global && (global || callbacks[i].s == &s)) break;
    if (i == callbacks.size()) {
        if (i >= 512) return;
        callbacks.push_back({&s, name, fn, global});
    } else callbacks[i] = {&s, name, fn, global};
    if (!global) registerCallback(s, i);
    else
        for (auto& o : list) registerCallback(*o, i);
}

static bool noteCallback(const std::string& fn) {
    return fn == "goodNoteHit" || fn == "goodNoteHitPre" || fn == "opponentNoteHit" || fn == "opponentNoteHitPre" || fn == "noteMiss" ||
           fn == "onSpawnNote";
}

// llama fn en un script; devuelve lo que devolvio
LVal Scripts::callScript(Script& s, const std::string& fn, const std::vector<LVal>& args, bool arm) {
    LVal ret;
    if (s.closed) return ret;
    if (s.isHx) {
        if (!s.hs->has(fn)) return ret;
        hx::Args a;
        if (noteCallback(fn) && !args.empty())  // en HScript reciben la nota
            a.push_back(pathVal(&s, "unspawnNotes[" + std::to_string((int)args[0].n) + "]"));
        else
            for (const LVal& v : args) a.push_back(valOf(v));
        hx::Val r = runHx(s, fn, [&]() { return s.hs->call(s.hs->global(fn), a); });
        return lvalOf(r);
    }
    lua_State* L = s.L;
    rawGetGlobal(L, fn.c_str());
    if (!lua_isfunction(L, -1)) {
        lua_pop(L, 1);
        return ret;
    }
    for (const LVal& a : args) push(L, a);
    if (arm) armBudget(L);
    if (protectedCall(s, (int)args.size(), 1) != LUA_OK) {
        const char* e = lua_tostring(L, -1);
        s.report("err:" + fn, fn + ": " + (e ? e : "error"));
    } else ret = toVal(L, -1);
    lua_pop(L, 1);
    return ret;
}

static bool isStop(const LVal& v) { return v.type == LVal::STR && v.s == FSTOP; }

bool Scripts::call(const std::string& fn, std::vector<LVal> args, int which) {
    if (list.empty() || depth >= 8) return false;
    depth++;
    bool stop = false;
    size_t n = list.size();  // los scripts anadidos durante la llamada empiezan en la siguiente
    for (size_t i = 0; i < n; i++) {
        Script& s = *list[i];
        if (!(which & (s.isHx ? SCR_HX : SCR_LUA))) continue;
        stop |= isStop(callScript(s, fn, args, depth == 1));
    }
    depth--;
    return stop;
}

double Scripts::callNumber(const std::string& fn, const std::vector<LVal>& args) {
    double r = 0;
    if (depth >= 8) return r;
    depth++;
    size_t n = list.size();
    for (size_t i = 0; i < n; i++) {
        LVal v = callScript(*list[i], fn, args, depth == 1);
        if (v.type == LVal::NUM && v.n != 0) r = v.n;
    }
    depth--;
    return r;
}

void Scripts::setGlobal(const std::string& name, const LVal& v) {
    bool found = false;
    for (auto& g : globals)
        if (g.first == name) g.second = v, found = true;
    if (!found) globals.push_back({name, v});
    for (auto& s : list) rawSetGlobal(s->L, name.c_str(), v);
}

void Scripts::setHx(const std::string& name, const LVal& v) {
    for (auto& s : list)
        if (s->hs) s->hs->setGlobal(name, valOf(v));
}
bool Scripts::remove(const std::string& name) {
    Script* s = find(name);
    if (s) s->closed = true;
    return s != nullptr;
}
std::vector<std::string> Scripts::running() const {
    std::vector<std::string> r;
    for (auto& s : list)
        if (!s->closed) r.push_back(s->path);
    return r;
}

void Scripts::frameStart(float) {
    if (list.empty()) return;
    setGlobal("score", play.score);
    setGlobal("misses", play.misses);
    setGlobal("hits", play.hits);
    setGlobal("combo", play.combo);
    setGlobal("rating", play.ratingPct >= 0 ? play.ratingPct : play.accuracy() / 100.0);
    setGlobal("ratingName", play.ratingLabel());
    setGlobal("ratingFC", play.ratingCombo());
    setGlobal("totalPlayed", play.accTotal);
    setGlobal("totalNotesHit", play.accSum);
    setGlobal("startedCountdown", play.countdownStarted);
    setGlobal("curDecBeat", play.beatAt(play.songPos));
    setGlobal("curDecStep", play.beatAt(play.songPos) * 4.0);
}

void Scripts::updateTweens(float dt) {
    std::vector<std::pair<std::string, std::string>> done;  // tag, onComplete
    std::vector<std::function<void()>> finished;            // onComplete de HScript
    for (size_t i = 0; i < play.tweens.size();) {
        Tween& t = play.tweens[i];
        t.t += dt;
        double k = std::min(1.0, t.t / t.dur);
        double e = ease(t.ease, k);
        if (t.t < 0) {  // startDelay
            i++;
            continue;
        }
        LVal out;
        if (t.step) {
            auto step = t.step;
            std::string tag = t.tag;
            double v = t.from + (t.to - t.from) * e;
            step(v);  // puede modificar la lista de tweens
            if (i >= play.tweens.size() || play.tweens[i].tag != tag) continue;
        } else if (t.isColor) {
            uint32_t a = (uint32_t)t.from, b = (uint32_t)t.to;
            auto mix = [&](int sh) { return (uint32_t)std::max(0.0, std::min(255.0, ((a >> sh) & 255) * (1 - e) + ((b >> sh) & 255) * e)); };
            LVal v((double)((mix(16) << 16) | (mix(8) << 8) | mix(0)));
            property(play, t.obj + ".color", &v, out);
        } else {
            LVal v(t.from + (t.to - t.from) * e);
            if (t.noteStrum >= 0) strumProp(play, t.noteStrum, t.prop, &v, out);
            else property(play, t.obj + "." + t.prop, &v, out);
        }
        Tween& cur = play.tweens[i];
        if (k >= 1.0) {
            if (cur.notify) done.push_back({cur.tag, cur.onComplete});
            auto fin = cur.done;
            play.tweens.erase(play.tweens.begin() + i);
            if (fin) finished.push_back(fin);
        } else i++;
    }
    for (auto& f : finished) f();
    for (auto& d : done) {
        if (!d.second.empty()) call(d.second, {d.first});
        call("onTweenCompleted", {d.first});
    }
}

void Scripts::loadForSong() {
    // variables globales al estilo Psych
    setGlobal("Function_Stop", FSTOP);
    setGlobal("Function_Continue", FCONT);
    setGlobal("Function_StopLua", "##PSYCHLUA_FUNCTIONSTOPLUA");
    setGlobal("luaDebugMode", false);
    setGlobal("songName", play.info.title);
    setGlobal("songPath", lower(play.info.slug));
    setGlobal("difficultyName", play.diff == "easy" ? "Easy" : play.diff == "hard" ? "Hard" : "Normal");
    setGlobal("difficulty", play.diff == "easy" ? 0 : play.diff == "hard" ? 2 : 1);
    setGlobal("curStage", play.info.stage);
    setGlobal("boyfriendName", play.info.p1);
    setGlobal("dadName", play.info.p2);
    setGlobal("gfName", play.info.gfName);
    setGlobal("curBpm", play.bpmAt(0));
    setGlobal("bpm", play.bpmAt(0));
    setGlobal("crochet", 60000.0 / play.bpmAt(0));
    setGlobal("stepCrochet", 15000.0 / play.bpmAt(0));
    setGlobal("scrollSpeed", play.speed);
    setGlobal("songLength", play.inst ? play.inst->frames() / 44.1 : play.lastNoteEnd);
    setGlobal("curBeat", 0);
    setGlobal("curStep", 0);
    setGlobal("curSection", 0);
    setGlobal("mustHitSection", !play.sectionMustHit.empty() && play.sectionMustHit[0]);
    setGlobal("screenWidth", GW);
    setGlobal("screenHeight", GH);
    setGlobal("downscroll", gSet.downscroll);
    setGlobal("middlescroll", false);
    setGlobal("ghostTapping", gSet.ghost);
    setGlobal("isStoryMode", false);
    setGlobal("botPlay", play.autoplay);
    setGlobal("lowQuality", false);
    setGlobal("shadersEnabled", false);
    setGlobal("buildTarget", "android");
    setGlobal("version", "1.0.4");
    setGlobal("framerate", 60);
    setGlobal("playbackRate", 1);
    setGlobal("healthGainMult", 1);
    setGlobal("healthLossMult", 1);
    setGlobal("scoreZoom", true);
    setGlobal("cameraZoomOnBeat", true);
    setGlobal("flashingLights", true);
    setGlobal("noteOffset", gSet.offset);
    setGlobal("splashAlpha", 0);
    setGlobal("healthBarAlpha", 1);
    for (const char* n : {"instakillOnMiss", "practice", "guitarHeroSustains", "noResetButton", "hideHud", "seenCutscene",
                          "inGameOver", "gfSection", "altAnim", "startedCountdown"})
        setGlobal(n, false);
    for (const char* n : {"noteSkin", "noteSkinPostfix", "splashSkin", "splashSkinPostfix", "customSubstate", "customSubstateName",
                          "ratingFC", "difficultyNameTranslation"})
        setGlobal(n, "");
    setGlobal("difficultyNameTranslation", play.diff == "easy" ? "Easy" : play.diff == "hard" ? "Hard" : "Normal");
    setGlobal("difficultyPath", play.diff);
    setGlobal("timeBarType", "Time Left");
    setGlobal("deaths", 0);
    setGlobal("ratingName", "?");
    setGlobal("totalPlayed", 0);
    setGlobal("totalNotesHit", 0);
    setGlobal("curDecBeat", 0);
    setGlobal("curDecStep", 0);
    setGlobal("loadedSongName", play.info.title);
    setGlobal("loadedSongPath", play.info.slug);
    setGlobal("chartPath", play.info.charts.count(play.diff) ? play.info.charts[play.diff] : "");
    setGlobal("hasVocals", play.voices != nullptr);
    setGlobal("week", play.info.week);
    setGlobal("weekRaw", 0);
    setGlobal("currentModDirectory", play.info.mod);
    for (int i = 0; i < 4; i++) {
        std::string n = std::to_string(i);
        setGlobal("defaultOpponentStrumX" + n, play.strums[i].x);
        setGlobal("defaultOpponentStrumY" + n, play.strums[i].y);
        setGlobal("defaultPlayerStrumX" + n, play.strums[4 + i].x);
        setGlobal("defaultPlayerStrumY" + n, play.strums[4 + i].y);
    }
    setGlobal("defaultBoyfriendX", play.bf.ax - play.bf.refW / 2);
    setGlobal("defaultBoyfriendY", play.bf.ay - play.bf.refH);
    setGlobal("defaultOpponentX", play.opp.ax - play.opp.refW / 2);
    setGlobal("defaultOpponentY", play.opp.ay - play.opp.refH);
    setGlobal("defaultGirlfriendX", play.gf.ax - play.gf.refW / 2);
    setGlobal("defaultGirlfriendY", play.gf.ay - play.gf.refH);

    auto addDir = [&](const std::string& root, const std::string& rel) {
        std::string d = findCI(root, rel);
        if (d.empty()) return;
        for (const char* ext : {".lua", ".hx"})
            for (auto& f : modListFiles(d, ext)) add(f);
    };
    auto addFile = [&](const std::string& rel) {
        for (const char* ext : {".lua", ".hx"}) {
            std::string f = modFind(rel + ext);
            if (!f.empty()) add(f);
        }
    };
    // 1) scripts globales: mods/scripts, mods con runsGlobally y el mod de la cancion
    addDir(modsDir(), "scripts");
    for (auto& m : modsList())
        if (m.enabled && (m.global || m.root == play.info.modRoot)) addDir(m.root, "scripts");
    // 2) escenario
    addFile("stages/" + play.info.stage);
    // 3) tipos de nota y eventos propios que usa el chart
    std::set<std::string> types, evs;
    for (auto& n : play.notes)
        if (!n.type.empty()) types.insert(n.type);
    for (auto& e : play.events)
        if (!e.name.empty()) evs.insert(e.name);
    auto safe = [](const std::string& s) { return s.find('/') == std::string::npos && s.find("..") == std::string::npos; };
    for (auto& t : types)
        if (safe(t)) addFile("custom_notetypes/" + t);
    for (auto& e : evs)
        if (safe(e)) addFile("custom_events/" + e);
    // 4) scripts de la cancion (data/<cancion>/*.lua y songs/<cancion>/*.lua)
    std::string slug = play.info.slug;
    for (auto& m : modsList()) {
        if (!m.enabled || (!play.info.modRoot.empty() && m.root != play.info.modRoot)) continue;
        addDir(m.root, "data/" + slug);
        addDir(m.root, "songs/" + slug);
    }
    loaded = true;
}

// ================================================================ llamadas entre scripts
Script* Scripts::find(const std::string& name) {
    std::string n = lower(name);
    if (n.size() < 4 || n.compare(n.size() - 4, 4, ".lua") != 0) n += ".lua";
    for (auto& s : list) {
        if (s->closed) continue;
        std::string p = lower(s->path);
        if (p == n || (p.size() > n.size() && p.compare(p.size() - n.size(), n.size(), n) == 0 && p[p.size() - n.size() - 1] == '/'))
            return s.get();
    }
    return nullptr;
}

LVal Scripts::callOne(Script& s, const std::string& fn, const std::vector<LVal>& args) {
    if (depth >= 8) return LVal();
    depth++;
    LVal ret = callScript(s, fn, args, depth == 1);
    depth--;
    return ret;
}

void Scripts::callOthers(const Script* self, const std::string& fn, const std::vector<LVal>& args, int which) {
    size_t n = list.size();
    for (size_t i = 0; i < n; i++)
        if (list[i].get() != self && (which & (list[i]->isHx ? SCR_HX : SCR_LUA))) callOne(*list[i], fn, args);
}

void Scripts::setIn(Script& s, const std::string& name, const LVal& v) {
    if (s.isHx) s.hs->setGlobal(name, valOf(v));
    else rawSetGlobal(s.L, name.c_str(), v);
}

LVal Scripts::getFrom(Script& s, const std::string& name) {
    if (s.isHx) return lvalOf(s.hs->global(name));
    rawGetGlobal(s.L, name.c_str());
    LVal v = toVal(s.L, -1);
    lua_pop(s.L, 1);
    return v;
}
