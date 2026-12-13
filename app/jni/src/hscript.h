// Interprete de HScript (el subconjunto de Haxe que usan los mods de Psych Engine). No sabe nada del juego.
#pragma once
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace hx {

struct Obj;
struct Val {
    enum T { NUL, BOOL, INT, FLOAT, STR, OBJ };
    T t = NUL;
    double n = 0;
    std::shared_ptr<const std::string> s;
    std::shared_ptr<Obj> o;

    Val() = default;
    Val(bool v) : t(BOOL), n(v) {}
    Val(int v) : t(INT), n(v) {}
    Val(double v) : t(FLOAT), n(v) {}
    Val(const std::string& v) : t(STR), s(std::make_shared<const std::string>(v)) {}
    Val(const char* v) : Val(std::string(v)) {}
    template <class X> Val(const std::shared_ptr<X>& obj) : t(obj ? OBJ : NUL), o(obj) {}
    static Val num(double v);  // INT si es entero

    bool isNum() const { return t == INT || t == FLOAT; }
    bool truthy() const;
    double toNum() const;
    std::string str(int depth = 0) const;
};
using Args = std::vector<Val>;

struct Error {
    std::string msg;
    int line = 0;
    std::string what() const { return line ? msg + " (linea " + std::to_string(line) + ")" : msg; }
};

struct Interp;
struct Obj : std::enable_shared_from_this<Obj> {
    virtual ~Obj() = default;
    virtual Val get(Interp& in, const std::string& name);  // campo o metodo
    virtual void set(Interp& in, const std::string& name, const Val& v);
    virtual Val index(Interp& in, const Val& i);
    virtual void setIndex(Interp& in, const Val& i, const Val& v);
    virtual Val call(Interp& in, Args& a);       // si es invocable
    virtual Val construct(Interp& in, Args& a);  // new X(...)
    virtual bool callable() const { return false; }
    virtual std::string show(int) const { return "object"; }
};

struct Array : Obj {
    std::vector<Val> v;
    Val get(Interp&, const std::string&) override;
    Val index(Interp&, const Val&) override;
    void setIndex(Interp&, const Val&, const Val&) override;
    std::string show(int depth) const override;
};
// mapas [k => v] y objetos anonimos {a: 1}
struct Map : Obj {
    std::vector<std::pair<Val, Val>> v;  // en orden de insercion
    std::unordered_map<std::string, size_t> at;
    bool anon = false;
    static std::string key(const Val& k);
    const Val* find(const Val& k) const;
    void put(const Val& k, const Val& val);
    bool erase(const Val& k);
    Val get(Interp&, const std::string&) override;
    void set(Interp&, const std::string&, const Val&) override;
    Val index(Interp&, const Val&) override;
    void setIndex(Interp&, const Val&, const Val&) override;
    std::string show(int depth) const override;
};
struct Native : Obj {
    std::function<Val(Interp&, Args&)> fn;
    explicit Native(std::function<Val(Interp&, Args&)> f) : fn(std::move(f)) {}
    Val call(Interp& in, Args& a) override { return fn(in, a); }
    bool callable() const override { return true; }
    std::string show(int) const override { return "function"; }
};
Val native(std::function<Val(Interp&, Args&)> f);
Val stringField(const std::shared_ptr<const std::string>& s, const std::string& name);
bool same(const Val& a, const Val& b);
Val arg(const Args& a, size_t i);

struct Node;
struct Env;
struct Program {
    std::shared_ptr<Node> root;
};
// lanza Error si hay un error de sintaxis
Program parse(const std::string& code);

struct Interp {
    Interp();
    ~Interp();
    Interp(const Interp&) = delete;

    // busca nombres que no son variables del script (clases y funciones del juego)
    std::function<bool(const std::string&, Val&)> resolve;
    // asignacion a un nombre no declarado; true si el anfitrion se hizo cargo
    std::function<bool(const std::string&, const Val&)> assign;

    Val run(const Program& p);  // ejecuta en el ambito global del script
    Val call(const Val& fn, Args a);
    bool has(const std::string& name) const;  // hay una funcion global con ese nombre
    Val global(const std::string& name) const;
    void setGlobal(const std::string& name, const Val& v);

    void resetBudget() { steps = 0; }
    void tick();  // cuenta trabajo; lanza Error si el script se pasa

    // interno
    enum Flow { NONE, BREAK, CONTINUE, RETURN };
    Flow flow = NONE;
    Val ret;
    long steps = 0;
    int depth = 0;
    std::shared_ptr<Env> globals;
    std::vector<std::weak_ptr<Env>> captured;  // ambitos capturados por funciones (para romper ciclos)

    Val eval(const Node& n, const std::shared_ptr<Env>& env);

private:
    Val binary(const std::string& op, const Val& a, const Val& b);
    void assignTo(const Node& target, const Val& v, const std::shared_ptr<Env>& env);
    Val lookup(const std::string& name, const std::shared_ptr<Env>& env);
};

}  // namespace hx
