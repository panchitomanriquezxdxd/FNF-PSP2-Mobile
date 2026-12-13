// Scripts de Lua para mods, con la API de Psych Engine (un subconjunto; ver LUA.md).
#pragma once
#include <map>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "hscript.h"

struct Play;
struct lua_State;

struct LVal {
    enum Type { NIL, NUM, BOOL, STR } type = NIL;
    double n = 0;
    bool b = false;
    std::string s;
    LVal() = default;
    LVal(double v) : type(NUM), n(v) {}
    LVal(int v) : type(NUM), n(v) {}
    LVal(float v) : type(NUM), n(v) {}
    LVal(bool v) : type(BOOL), b(v) {}
    LVal(const std::string& v) : type(STR), s(v) {}
    LVal(const char* v) : type(STR), s(v) {}
};

struct Script {
    lua_State* L = nullptr;
    Play* play = nullptr;
    class Scripts* host = nullptr;
    std::string path, name;
    bool closed = false;
    size_t mem = 0;
    int running = 0;  // >0 mientras se ejecuta codigo Lua protegido (ahi aplica el limite de memoria)
    std::set<std::string> reported;  // errores/avisos ya mostrados (para no repetirlos cada frame)
    std::unique_ptr<hx::Interp> hs;  // HScript: scripts .hx y runHaxeCode
    std::map<std::string, hx::Program> programs;
    int hsDepth = 0;
    bool isHx = false;  // archivo .hx (recibe los callbacks en HScript)
    ~Script();
    void report(const std::string& key, const std::string& msg);
};

enum { SCR_LUA = 1, SCR_HX = 2, SCR_ALL = 3 };

class Scripts {
public:
    struct Callback {  // createCallback / createGlobalCallback
        Script* s;
        std::string name;
        hx::Val fn;
        bool global;
    };
    std::vector<Callback> callbacks;
    std::map<std::string, hx::Val> vars;  // setVar/getVar
    int hxNext = 0;                       // para etiquetas automaticas
    void addCallback(Script& s, const std::string& name, const hx::Val& fn, bool global);
    explicit Scripts(Play& p) : play(p) {}
    ~Scripts();  // guarda los datos de setDataFromSave
    void loadForSong();                     // busca y carga los .lua de la cancion
    bool add(const std::string& path);      // carga un .lua suelto
    // llama fn en todos los scripts; true si alguno devolvio Function_Stop
    bool call(const std::string& fn, std::vector<LVal> args = {}, int which = SCR_ALL);
    void setHx(const std::string& name, const LVal& v);  // variable en los scripts .hx
    void setGlobal(const std::string& name, const LVal& v);
    void updateTweens(float dt);
    Script* find(const std::string& name);  // por ruta o nombre de archivo (con o sin .lua)
    LVal callOne(Script& s, const std::string& fn, const std::vector<LVal>& args);
    void setIn(Script& s, const std::string& name, const LVal& v);
    LVal getFrom(Script& s, const std::string& name);
    void callOthers(const Script* self, const std::string& fn, const std::vector<LVal>& args, int which = SCR_LUA);
    bool remove(const std::string& name);
    double callNumber(const std::string& fn, const std::vector<LVal>& args);  // ultimo numero != 0 devuelto
    std::vector<std::string> running() const;
    void frameStart(float dt);
    bool empty() const { return list.empty(); }
    size_t count() const { return list.size(); }

private:
    LVal callScript(Script& s, const std::string& fn, const std::vector<LVal>& args, bool arm);
    void registerCallback(Script& s, size_t i);

    Play& play;
    bool loaded = false;  // ya termino loadForSong
    std::vector<std::unique_ptr<Script>> list;
    std::vector<std::pair<std::string, LVal>> globals;
    int depth = 0;
};
