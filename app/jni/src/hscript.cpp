#include "hscript.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace hx {

static const size_t MAX_STR = 1u << 20, MAX_ITEMS = 100000;
static const long MAX_STEPS = 3000000;
static const int MAX_DEPTH = 120;

// ================================================================ valores
Val Val::num(double v) {
    Val r(v);
    if (std::isfinite(v) && std::floor(v) == v && std::fabs(v) < 9e15) r.t = INT;
    return r;
}
bool Val::truthy() const {
    switch (t) {
        case NUL: return false;
        case BOOL: case INT: case FLOAT: return n != 0;
        case STR: return !s->empty();
        default: return true;
    }
}
double Val::toNum() const {
    if (t == BOOL || isNum()) return n;
    if (t == STR) return strtod(s->c_str(), nullptr);
    return 0;
}
std::string Val::str(int depth) const {
    switch (t) {
        case NUL: return "null";
        case BOOL: return n ? "true" : "false";
        case INT: return std::to_string((long long)n);
        case FLOAT: {
            char b[32];
            snprintf(b, sizeof b, "%.10g", n);
            return b;
        }
        case STR: return *s;
        default: return depth > 4 ? "..." : o->show(depth + 1);
    }
}
Val native(std::function<Val(Interp&, Args&)> f) { return Val(std::make_shared<Native>(std::move(f))); }
Val arg(const Args& a, size_t i) { return i < a.size() ? a[i] : Val(); }

Val Obj::get(Interp&, const std::string& n) { throw Error{"campo desconocido: " + n}; }
void Obj::set(Interp&, const std::string& n, const Val&) { throw Error{"no se puede asignar: " + n}; }
Val Obj::index(Interp&, const Val&) { throw Error{"no se puede indexar"}; }
void Obj::setIndex(Interp&, const Val&, const Val&) { throw Error{"no se puede indexar"}; }
Val Obj::call(Interp&, Args&) { throw Error{"no es una funcion"}; }
Val Obj::construct(Interp&, Args&) { throw Error{"no se puede usar con new"}; }

bool same(const Val& a, const Val& b);
static void room(size_t n) {
    if (n > MAX_ITEMS) throw Error{"array o mapa demasiado grande"};
}

// ---------------- Array
std::string Array::show(int depth) const {
    std::string r = "[";
    for (size_t i = 0; i < v.size() && r.size() < 2000; i++) r += (i ? "," : "") + v[i].str(depth);
    return r + "]";
}
Val Array::index(Interp&, const Val& i) {
    double k = i.toNum();
    return k >= 0 && k < v.size() ? v[(size_t)k] : Val();
}
void Array::setIndex(Interp&, const Val& i, const Val& val) {
    double k = i.toNum();
    if (k < 0) return;
    room((size_t)k + 1);
    if (k >= v.size()) v.resize((size_t)k + 1);
    v[(size_t)k] = val;
}
bool same(const Val& a, const Val& b) {
    if (a.isNum() && b.isNum()) return a.n == b.n;
    if (a.t != b.t) return false;
    if (a.t == Val::STR) return *a.s == *b.s;
    if (a.t == Val::OBJ) return a.o == b.o;
    return a.n == b.n;
}
Val Array::get(Interp&, const std::string& name) {
    if (name == "length") return Val((int)v.size());
    // los metodos mantienen vivo el array aunque fuera un temporal
    std::shared_ptr<Array> self = std::static_pointer_cast<Array>(shared_from_this());
    auto method = [&](std::function<Val(Interp&, Args&)> f) { return native(std::move(f)); };
    if (name == "push") return method([self](Interp&, Args& a) { room(self->v.size() + 1); self->v.push_back(arg(a, 0)); return Val((int)self->v.size()); });
    if (name == "pop") return method([self](Interp&, Args&) { if (self->v.empty()) return Val(); Val r = self->v.back(); self->v.pop_back(); return r; });
    if (name == "shift") return method([self](Interp&, Args&) { if (self->v.empty()) return Val(); Val r = self->v.front(); self->v.erase(self->v.begin()); return r; });
    if (name == "unshift") return method([self](Interp&, Args& a) { room(self->v.size() + 1); self->v.insert(self->v.begin(), arg(a, 0)); return Val(); });
    if (name == "insert") return method([self](Interp&, Args& a) {
        room(self->v.size() + 1);
        long k = (long)arg(a, 0).toNum();
        k = std::max(0L, std::min((long)self->v.size(), k));
        self->v.insert(self->v.begin() + k, arg(a, 1));
        return Val();
    });
    if (name == "indexOf") return method([self](Interp&, Args& a) {
        for (size_t i = 0; i < self->v.size(); i++)
            if (same(self->v[i], arg(a, 0))) return Val((int)i);
        return Val(-1);
    });
    if (name == "contains") return method([self](Interp&, Args& a) {
        for (auto& x : self->v)
            if (same(x, arg(a, 0))) return Val(true);
        return Val(false);
    });
    if (name == "remove") return method([self](Interp&, Args& a) {
        for (size_t i = 0; i < self->v.size(); i++)
            if (same(self->v[i], arg(a, 0))) { self->v.erase(self->v.begin() + i); return Val(true); }
        return Val(false);
    });
    if (name == "join") return method([self](Interp&, Args& a) {
        std::string r, sep = a.empty() ? "," : a[0].str();
        for (size_t i = 0; i < self->v.size(); i++) {
            r += (i ? sep : "") + self->v[i].str();
            if (r.size() > MAX_STR) throw Error{"texto demasiado largo"};
        }
        return Val(r);
    });
    if (name == "reverse") return method([self](Interp&, Args&) { std::reverse(self->v.begin(), self->v.end()); return Val(); });
    if (name == "copy") return method([self](Interp&, Args&) { auto r = std::make_shared<Array>(); r->v = self->v; return Val(r); });
    if (name == "concat") return method([self](Interp&, Args& a) {
        auto r = std::make_shared<Array>();
        r->v = self->v;
        if (auto* o = dynamic_cast<Array*>(arg(a, 0).o.get())) {
            room(r->v.size() + o->v.size());
            r->v.insert(r->v.end(), o->v.begin(), o->v.end());
        }
        return Val(r);
    });
    if (name == "slice" || name == "splice") {
        bool cut = name == "splice";
        return method([self, cut](Interp&, Args& a) {
            long n = (long)self->v.size(), from = (long)arg(a, 0).toNum();
            if (from < 0) from = std::max(0L, n + from);
            from = std::min(from, n);
            long to = n;
            if (cut) to = from + std::max(0L, (long)arg(a, 1).toNum());
            else if (a.size() > 1) to = (long)a[1].toNum();
            if (to < 0) to += n;
            to = std::max(from, std::min(to, n));
            auto r = std::make_shared<Array>();
            r->v.assign(self->v.begin() + from, self->v.begin() + to);
            if (cut) self->v.erase(self->v.begin() + from, self->v.begin() + to);
            return Val(r);
        });
    }
    if (name == "map" || name == "filter") {
        bool filter = name == "filter";
        return method([self, filter](Interp& in, Args& a) {
            auto r = std::make_shared<Array>();
            std::vector<Val> items = self->v;  // la funcion puede modificar el array
            for (auto& x : items) {
                Val y = in.call(arg(a, 0), {x});
                if (!filter) r->v.push_back(y);
                else if (y.truthy()) r->v.push_back(x);
            }
            return Val(r);
        });
    }
    if (name == "sort") return method([self](Interp& in, Args& a) {
        std::vector<Val> items = self->v;
        Val f = arg(a, 0);
        // ordenacion por insercion/mezcla estable: un comparador incoherente no rompe nada
        std::function<void(size_t, size_t)> ms = [&](size_t lo, size_t hi) {
            if (hi - lo < 2) return;
            size_t mid = (lo + hi) / 2;
            ms(lo, mid);
            ms(mid, hi);
            std::vector<Val> tmp;
            size_t i = lo, j = mid;
            while (i < mid && j < hi) tmp.push_back(in.call(f, {items[j], items[i]}).toNum() < 0 ? items[j++] : items[i++]);
            while (i < mid) tmp.push_back(items[i++]);
            while (j < hi) tmp.push_back(items[j++]);
            std::copy(tmp.begin(), tmp.end(), items.begin() + lo);
        };
        ms(0, items.size());
        self->v = items;
        return Val();
    });
    throw Error{"Array no tiene " + name};
}

// ---------------- Map / objeto
std::string Map::key(const Val& k) {
    if (k.t == Val::STR) return "s" + *k.s;
    if (k.t == Val::OBJ) return "o" + std::to_string((size_t)k.o.get());
    return "n" + k.str();
}
const Val* Map::find(const Val& k) const {
    auto it = at.find(key(k));
    return it == at.end() ? nullptr : &v[it->second].second;
}
void Map::put(const Val& k, const Val& val) {
    std::string kk = key(k);
    auto it = at.find(kk);
    if (it != at.end()) v[it->second].second = val;
    else {
        room(v.size() + 1);
        at[kk] = v.size();
        v.push_back({k, val});
    }
}
bool Map::erase(const Val& k) {
    auto it = at.find(key(k));
    if (it == at.end()) return false;
    v.erase(v.begin() + it->second);
    at.clear();
    for (size_t i = 0; i < v.size(); i++) at[key(v[i].first)] = i;
    return true;
}
Val Map::get(Interp&, const std::string& name) {
    if (const Val* f = find(Val(name))) return *f;
    if (anon) return Val();
    std::shared_ptr<Map> self = std::static_pointer_cast<Map>(shared_from_this());
    if (name == "get") return native([self](Interp&, Args& a) { const Val* f = self->find(arg(a, 0)); return f ? *f : Val(); });
    if (name == "set") return native([self](Interp&, Args& a) { self->put(arg(a, 0), arg(a, 1)); return Val(); });
    if (name == "exists") return native([self](Interp&, Args& a) { return Val(self->find(arg(a, 0)) != nullptr); });
    if (name == "remove") return native([self](Interp&, Args& a) { return Val(self->erase(arg(a, 0))); });
    if (name == "clear") return native([self](Interp&, Args&) { self->v.clear(); self->at.clear(); return Val(); });
    if (name == "keys" || name == "iterator") {
        bool keys = name == "keys";
        return native([self, keys](Interp&, Args&) {
            auto r = std::make_shared<Array>();
            for (auto& p : self->v) r->v.push_back(keys ? p.first : p.second);
            return Val(r);
        });
    }
    return Val();
}
void Map::set(Interp&, const std::string& name, const Val& val) { put(Val(name), val); }
Val Map::index(Interp&, const Val& k) {
    const Val* f = find(k);
    return f ? *f : Val();
}
void Map::setIndex(Interp&, const Val& k, const Val& val) { put(k, val); }
std::string Map::show(int depth) const {
    std::string r = anon ? "{" : "[";
    for (size_t i = 0; i < v.size() && r.size() < 2000; i++)
        r += (i ? "," : "") + v[i].first.str(depth) + (anon ? ": " : " => ") + v[i].second.str(depth);
    return r + (anon ? "}" : "]");
}

// ---------------- metodos de texto (incluye los de "using StringTools")
Val stringField(const std::shared_ptr<const std::string>& s, const std::string& name) {
    if (name == "length") return Val((int)s->size());
    auto pos = [](const std::string& t, double d) { return (size_t)std::max(0.0, std::min((double)t.size(), d)); };
    if (name == "toUpperCase" || name == "toLowerCase") {
        bool up = name == "toUpperCase";
        return native([s, up](Interp&, Args&) {
            std::string r = *s;
            for (char& c : r) c = up ? toupper((unsigned char)c) : tolower((unsigned char)c);
            return Val(r);
        });
    }
    if (name == "charAt") return native([s](Interp&, Args& a) { double k = arg(a, 0).toNum(); return Val(k >= 0 && k < s->size() ? std::string(1, (*s)[(size_t)k]) : std::string()); });
    if (name == "charCodeAt") return native([s](Interp&, Args& a) { double k = arg(a, 0).toNum(); return k >= 0 && k < s->size() ? Val((int)(unsigned char)(*s)[(size_t)k]) : Val(); });
    if (name == "indexOf" || name == "lastIndexOf") {
        bool last = name == "lastIndexOf";
        return native([s, last](Interp&, Args& a) {
            std::string q = arg(a, 0).str();
            size_t k = last ? s->rfind(q) : s->find(q);
            return Val(k == std::string::npos ? -1 : (int)k);
        });
    }
    if (name == "contains") return native([s](Interp&, Args& a) { return Val(s->find(arg(a, 0).str()) != std::string::npos); });
    if (name == "startsWith") return native([s](Interp&, Args& a) { std::string q = arg(a, 0).str(); return Val(s->compare(0, q.size(), q) == 0); });
    if (name == "endsWith") return native([s](Interp&, Args& a) { std::string q = arg(a, 0).str(); return Val(s->size() >= q.size() && s->compare(s->size() - q.size(), q.size(), q) == 0); });
    if (name == "trim") return native([s](Interp&, Args&) {
        size_t a = s->find_first_not_of(" \t\r\n"), b = s->find_last_not_of(" \t\r\n");
        return Val(a == std::string::npos ? std::string() : s->substr(a, b - a + 1));
    });
    if (name == "replace") return native([s](Interp& in, Args& a) {
        std::string q = arg(a, 0).str(), by = arg(a, 1).str(), r;
        if (q.empty()) return Val(*s);
        size_t p = 0, k;
        while ((k = s->find(q, p)) != std::string::npos) {
            in.tick();
            r.append(*s, p, k - p);
            r += by;
            p = k + q.size();
            if (r.size() > MAX_STR) throw Error{"texto demasiado largo"};
        }
        r.append(*s, p, std::string::npos);
        return Val(r);
    });
    if (name == "split") return native([s](Interp&, Args& a) {
        std::string q = arg(a, 0).str();
        auto r = std::make_shared<Array>();
        if (q.empty())
            for (char c : *s) r->v.push_back(Val(std::string(1, c))), room(r->v.size());
        else {
            size_t p = 0, k;
            while ((k = s->find(q, p)) != std::string::npos) {
                r->v.push_back(Val(s->substr(p, k - p)));
                room(r->v.size());
                p = k + q.size();
            }
            r->v.push_back(Val(s->substr(p)));
        }
        return Val(r);
    });
    if (name == "substr" || name == "substring") {
        bool sub = name == "substr";
        return native([s, sub, pos](Interp&, Args& a) {
            double x = arg(a, 0).toNum();
            if (sub) {
                if (x < 0) x += s->size();
                size_t from = pos(*s, x);
                return Val(a.size() > 1 ? s->substr(from, (size_t)std::max(0.0, a[1].toNum())) : s->substr(from));
            }
            size_t from = pos(*s, x), to = a.size() > 1 ? pos(*s, a[1].toNum()) : s->size();
            if (from > to) std::swap(from, to);
            return Val(s->substr(from, to - from));
        });
    }
    if (name == "toString") return native([s](Interp&, Args&) { return Val(*s); });
    throw Error{"String no tiene " + name};
}

// ================================================================ lexer
struct Tok {
    enum K { END, NUM, STR, ISTR, ID, OP } k = END;
    std::string s;
    double n = 0;
    bool isFloat = false;
    int line = 1;
};

static std::vector<Tok> lex(const std::string& c) {
    static const char* OPS[] = {">>>=", "...", "<<=", ">>=", ">>>", "?\?=", "==", "!=", "<=", ">=", "&&", "||", "++", "--",
                                "+=",   "-=",  "*=",  "/=",  "%=",  "&=",  "|=", "^=", "->", "=>", "<<", ">>", "??", "?.",
                                "+",    "-",   "*",   "/",   "%",   "=",   "<",  ">",  "!",  "&",  "|",  "^",  "~",  "?",
                                ":",    ";",   ",",   ".",   "(",   ")",   "[",  "]",  "{",  "}",  "@",  "#"};
    std::vector<Tok> out;
    size_t i = 0, n = c.size();
    int line = 1;
    if (n > 512 * 1024) throw Error{"script demasiado grande"};
    while (i < n) {
        char ch = c[i];
        if (ch == '\n') line++, i++;
        else if (isspace((unsigned char)ch)) i++;
        else if (c.compare(i, 2, "//") == 0) while (i < n && c[i] != '\n') i++;
        else if (c.compare(i, 2, "/*") == 0) {
            size_t e = c.find("*/", i + 2);
            e = e == std::string::npos ? n : e + 2;
            line += (int)std::count(c.begin() + i, c.begin() + e, '\n');
            i = e;
        } else if (isdigit((unsigned char)ch) || (ch == '.' && i + 1 < n && isdigit((unsigned char)c[i + 1]))) {
            Tok t{Tok::NUM, "", 0, false, line};
            if (ch == '0' && i + 1 < n && (c[i + 1] == 'x' || c[i + 1] == 'X')) {
                char* e = nullptr;
                t.n = (double)strtoull(c.c_str() + i + 2, &e, 16);
                i = e - c.c_str();
            } else {
                size_t s = i;
                while (i < n && isdigit((unsigned char)c[i])) i++;
                if (i + 1 < n && c[i] == '.' && isdigit((unsigned char)c[i + 1])) {
                    t.isFloat = true;
                    i++;
                    while (i < n && isdigit((unsigned char)c[i])) i++;
                }
                if (i < n && (c[i] == 'e' || c[i] == 'E')) {
                    t.isFloat = true;
                    i++;
                    if (i < n && (c[i] == '+' || c[i] == '-')) i++;
                    while (i < n && isdigit((unsigned char)c[i])) i++;
                }
                t.n = strtod(c.substr(s, i - s).c_str(), nullptr);
            }
            out.push_back(t);
        } else if (isalpha((unsigned char)ch) || ch == '_' || ch == '$') {
            size_t s = i++;
            while (i < n && (isalnum((unsigned char)c[i]) || c[i] == '_')) i++;
            out.push_back({Tok::ID, c.substr(s, i - s), 0, false, line});
        } else if (ch == '"' || ch == '\'') {
            Tok t{ch == '\'' ? Tok::ISTR : Tok::STR, "", 0, false, line};
            int braces = 0;  // dentro de ${...} las comillas no cierran el texto
            i++;
            while (i < n && (c[i] != ch || braces > 0)) {
                if (c[i] == '\\' && i + 1 < n && braces == 0) {
                    char e = c[++i];
                    if (e == 'n') t.s += '\n';
                    else if (e == 't') t.s += '\t';
                    else if (e == 'r') t.s += '\r';
                    else t.s += e;
                    i++;
                    continue;
                }
                if (braces > 0 && (c[i] == '"' || c[i] == '\'')) {  // texto anidado: se copia entero
                    char q = c[i];
                    t.s += c[i++];
                    while (i < n && c[i] != q) {
                        if (c[i] == '\\' && i + 1 < n) t.s += c[i++];
                        t.s += c[i++];
                    }
                    if (i < n) t.s += c[i++];
                    continue;
                }
                if (ch == '\'' && c.compare(i, 2, "${") == 0) braces++;
                else if (braces > 0 && c[i] == '{' && c[i - 1] != '$') braces++;
                else if (braces > 0 && c[i] == '}') braces--;
                if (c[i] == '\n') line++;
                t.s += c[i++];
            }
            if (i >= n) throw Error{"texto sin cerrar en la linea " + std::to_string(t.line)};
            i++;
            out.push_back(t);
        } else {
            const char* m = nullptr;
            for (const char* op : OPS)
                if (c.compare(i, strlen(op), op) == 0) { m = op; break; }
            if (!m) throw Error{"caracter inesperado en la linea " + std::to_string(line)};
            out.push_back({Tok::OP, m, 0, false, line});
            i += strlen(m);
        }
    }
    out.push_back({Tok::END, "", 0, false, line});
    return out;
}

// ================================================================ arbol
struct Node {
    enum K {
        CONST, IDENT, INTERP, BLOCK, SEQ, VAR, FUNC, IF, FOR, WHILE, DOWHILE, BREAK, CONTINUE, RETURN, TRY, THROW, SWITCH,
        NEW, ARRAY, MAP, OBJECT, FIELD, INDEX, CALL, UNARY, BINARY, ASSIGN, INCDEC, TERNARY, RANGE
    } k;
    std::string s;  // nombre u operador
    Val v;
    std::vector<std::shared_ptr<Node>> c;
    std::vector<std::string> names;  // parametros o variables de for
    bool flag = false;
    int line = 0;
};
using NodeP = std::shared_ptr<Node>;

struct Parser {
    std::vector<Tok> t;
    size_t p = 0;
    int depth = 0;

    const Tok& peek(int k = 0) const { return t[std::min(p + k, t.size() - 1)]; }
    bool is(const char* s, int k = 0) const { return (peek(k).k == Tok::OP || peek(k).k == Tok::ID) && peek(k).s == s; }
    bool eat(const char* s) {
        if (!is(s)) return false;
        p++;
        return true;
    }
    [[noreturn]] void fail(const std::string& m) const { throw Error{m + " en la linea " + std::to_string(peek().line)}; }
    void need(const char* s) {
        if (!eat(s)) fail(std::string("se esperaba '") + s + "'");
    }
    std::string ident() {
        if (peek().k != Tok::ID) fail("se esperaba un nombre");
        return t[p++].s;
    }
    NodeP make(Node::K k, std::string s = "") {
        NodeP n = std::make_shared<Node>();
        n->k = k;
        n->s = std::move(s);
        n->line = peek().line;
        return n;
    }

    // las anotaciones de tipo se leen y se descartan
    void skipType() {
        if (eat("(")) {
            int d = 1;
            while (d && peek().k != Tok::END) d += is("(") ? 1 : is(")") ? -1 : 0, p++;
        } else if (eat("{")) {
            int d = 1;
            while (d && peek().k != Tok::END) d += is("{") ? 1 : is("}") ? -1 : 0, p++;
        } else {
            eat("?");
            ident();
            while (eat(".")) ident();
            if (eat("<")) {
                int d = 1;
                while (d > 0 && peek().k != Tok::END) {
                    if (is("<")) d++;
                    else if (is(">")) d--;
                    else if (is(">>")) d -= 2;
                    else if (is(">>>")) d -= 3;
                    p++;
                }
            }
        }
        if (eat("->")) skipType();
    }

    NodeP program() {
        NodeP b = make(Node::SEQ);
        while (peek().k != Tok::END) {
            if (eat(";")) continue;
            b->c.push_back(statement());
        }
        return b;
    }

    NodeP block() {
        NodeP b = make(Node::BLOCK);
        need("{");
        while (!eat("}")) {
            if (peek().k == Tok::END) fail("falta '}'");
            if (eat(";")) continue;
            b->c.push_back(statement());
        }
        return b;
    }

    NodeP statement() {
        if (++depth > 200) fail("codigo demasiado anidado");
        NodeP r;
        while (is("public") || is("private") || is("static") || is("override") || is("inline") || is("dynamic") || is("extern")) p++;
        if (is("@")) {  // metadatos @:algo
            p++;
            eat(":");
            ident();
        }
        if (is("import") || is("using") || is("package")) {
            std::string kind = ident(), last;
            while (peek().k == Tok::ID || is(".") || is("*")) {
                if (peek().k == Tok::ID) last = peek().s;
                p++;
            }
            r = make(Node::BLOCK);
        } else if (is("{") && !(peek(1).k != Tok::OP && is(":", 2)) && !is("}", 1)) {
            r = block();
        } else {
            r = expr();
        }
        depth--;
        return r;
    }

    NodeP body() { return is("{") ? block() : statement(); }

    NodeP function(bool allowName) {
        NodeP f = make(Node::FUNC);
        if (allowName && peek().k == Tok::ID) f->s = ident();
        need("(");
        while (!eat(")")) {
            eat("?");
            f->names.push_back(ident());
            if (eat(":")) skipType();
            f->c.push_back(eat("=") ? expr() : nullptr);
            if (!is(")")) need(",");
        }
        if (eat(":")) skipType();
        f->c.push_back(body());
        return f;
    }

    // "(a, b) -> expr" y "x -> expr"
    bool arrowAhead() const {
        if (peek().k == Tok::ID && is("->", 1)) return true;
        if (!is("(")) return false;
        int d = 0;
        for (size_t i = p; i < t.size() && t[i].k != Tok::END; i++) {
            if (t[i].k == Tok::OP && t[i].s == "(") d++;
            else if (t[i].k == Tok::OP && t[i].s == ")" && --d == 0) return i + 1 < t.size() && t[i + 1].s == "->";
        }
        return false;
    }
    NodeP arrow() {
        NodeP f = make(Node::FUNC);
        if (eat("(")) {
            while (!eat(")")) {
                f->names.push_back(ident());
                if (eat(":")) skipType();
                f->c.push_back(nullptr);
                if (!is(")")) need(",");
            }
        } else {
            f->names.push_back(ident());
            f->c.push_back(nullptr);
        }
        need("->");
        NodeP b = body();
        if (b->k != Node::BLOCK) {
            NodeP r = make(Node::RETURN);
            r->c.push_back(b);
            b = r;
        }
        f->c.push_back(b);
        return f;
    }

    NodeP expr() {
        if (++depth > 200) fail("expresion demasiado anidada");
        NodeP a = ternary();
        static const char* AS[] = {"=", "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=", "<<=", ">>=", ">>>=", "?\?="};
        for (const char* op : AS)
            if (is(op)) {
                if (a->k != Node::IDENT && a->k != Node::FIELD && a->k != Node::INDEX) fail("no se puede asignar a eso");
                NodeP n = make(Node::ASSIGN, op);
                p++;
                n->c = {a, expr()};
                a = n;
                break;
            }
        depth--;
        return a;
    }
    NodeP ternary() {
        NodeP c = binary(0);
        if (is("?")) {
            NodeP n = make(Node::TERNARY);
            p++;
            NodeP a = expr();
            need(":");
            n->c = {c, a, expr()};
            return n;
        }
        return c;
    }
    static int prec(const std::string& op) {
        if (op == "??") return 1;
        if (op == "||") return 2;
        if (op == "&&") return 3;
        if (op == "==" || op == "!=" || op == "<" || op == ">" || op == "<=" || op == ">=") return 4;
        if (op == "...") return 5;
        if (op == "|" || op == "&" || op == "^") return 6;
        if (op == "<<" || op == ">>" || op == ">>>") return 7;
        if (op == "+" || op == "-") return 8;
        if (op == "*" || op == "/") return 9;
        if (op == "%") return 10;
        return -1;
    }
    NodeP binary(int min) {
        NodeP a = unary();
        while (true) {
            if (is("is")) {
                p++;
                skipType();
                continue;
            }
            int pr = peek().k == Tok::OP ? prec(peek().s) : -1;
            if (pr < 0 || pr < min) return a;
            NodeP n = make(peek().s == "..." ? Node::RANGE : Node::BINARY, peek().s);
            p++;
            n->c = {a, binary(pr + 1)};
            a = n;
        }
    }
    NodeP unary() {
        if (++depth > 200) fail("expresion demasiado anidada");
        NodeP r;
        if (is("!") || is("-") || is("~")) {
            r = make(Node::UNARY, peek().s);
            p++;
            r->c = {unary()};
        } else if (is("++") || is("--")) {
            r = make(Node::INCDEC, peek().s);
            r->flag = true;  // prefijo
            p++;
            r->c = {unary()};
        } else r = postfix();
        depth--;
        return r;
    }
    NodeP postfix() {
        NodeP a = primary();
        while (true) {
            if (is(".") || is("?.")) {
                bool safe = peek().s == "?.";
                p++;
                NodeP n = make(Node::FIELD, ident());
                n->flag = safe;
                n->c = {a};
                a = n;
            } else if (is("(")) {
                p++;
                NodeP n = make(Node::CALL);
                n->c = {a};
                while (!eat(")")) {
                    n->c.push_back(expr());
                    if (!is(")")) need(",");
                }
                a = n;
            } else if (is("[")) {
                p++;
                NodeP n = make(Node::INDEX);
                n->c = {a, expr()};
                need("]");
                a = n;
            } else if (is("++") || is("--")) {
                NodeP n = make(Node::INCDEC, peek().s);
                p++;
                n->c = {a};
                a = n;
            } else return a;
        }
    }
    NodeP stringNode(const Tok& tk) {
        const std::string& s = tk.s;
        NodeP cat = make(Node::INTERP);
        std::string lit;
        auto flush = [&]() {
            NodeP c = make(Node::CONST);
            c->v = Val(lit);
            cat->c.push_back(c);
            lit.clear();
        };
        for (size_t i = 0; i < s.size(); i++) {
            if (s[i] == '$' && i + 1 < s.size() && s[i + 1] == '$') lit += '$', i++;
            else if (s[i] == '$' && i + 1 < s.size() && s[i + 1] == '{') {
                size_t j = i + 2;
                for (int d = 1; j < s.size(); j++) {
                    if (s[j] == '"' || s[j] == '\'') {
                        char q = s[j++];
                        while (j < s.size() && s[j] != q) j += s[j] == '\\' ? 2 : 1;
                        continue;
                    }
                    d += s[j] == '{' ? 1 : s[j] == '}' ? -1 : 0;
                    if (!d) break;
                }
                if (j >= s.size()) fail("falta '}' en el texto");
                flush();
                Parser sub;
                sub.t = lex(s.substr(i + 2, j - i - 2));
                sub.depth = depth;
                cat->c.push_back(sub.expr());
                i = j;
            } else if (s[i] == '$' && i + 1 < s.size() && (isalpha((unsigned char)s[i + 1]) || s[i + 1] == '_')) {
                size_t j = i + 1;
                while (j < s.size() && (isalnum((unsigned char)s[j]) || s[j] == '_')) j++;
                flush();
                cat->c.push_back(make(Node::IDENT, s.substr(i + 1, j - i - 1)));
                i = j - 1;
            } else lit += s[i];
        }
        flush();
        if (cat->c.size() == 1) return cat->c[0];
        return cat;
    }
    NodeP primary() {
        if (arrowAhead()) return arrow();
        const Tok tk = peek();
        if (tk.k == Tok::NUM) {
            NodeP n = make(Node::CONST);
            n->v = Val(tk.n);
            if (!tk.isFloat) n->v.t = Val::INT;
            p++;
            return n;
        }
        if (tk.k == Tok::STR) {
            NodeP n = make(Node::CONST);
            n->v = Val(tk.s);
            p++;
            return n;
        }
        if (tk.k == Tok::ISTR) {
            p++;
            return stringNode(tk);
        }
        if (eat("(")) {
            NodeP e = expr();
            if (eat(":")) skipType();
            need(")");
            return e;
        }
        if (is("[")) return listLiteral();
        if (is("{")) {
            if (is("}", 1) || is(":", 2)) return objectLiteral();
            return block();
        }
        if (tk.k != Tok::ID) fail("expresion inesperada '" + tk.s + "'");
        std::string w = ident();
        if (w == "true" || w == "false" || w == "null") {
            NodeP n = make(Node::CONST);
            if (w != "null") n->v = Val(w == "true");
            return n;
        }
        if (w == "var" || w == "final") {
            NodeP group = make(Node::SEQ);
            do {
                NodeP n = make(Node::VAR, ident());
                if (eat("(")) {  // propiedades get/set: no soportadas, se ignoran
                    while (!eat(")")) {
                        if (peek().k == Tok::END) fail("falta ')'");
                        p++;
                    }
                }
                if (eat(":")) skipType();
                if (eat("=")) n->c = {expr()};
                group->c.push_back(n);
            } while (eat(","));
            return group->c.size() == 1 ? group->c[0] : group;
        }
        if (w == "function") return function(true);
        if (w == "if") {
            NodeP n = make(Node::IF);
            need("(");
            n->c.push_back(expr());
            need(")");
            n->c.push_back(body());
            size_t save = p;
            eat(";");
            if (eat("else")) n->c.push_back(body());
            else p = save;
            return n;
        }
        if (w == "for") {
            NodeP n = make(Node::FOR);
            need("(");
            n->names.push_back(ident());
            if (eat("=>")) n->names.push_back(ident());
            need("in");
            n->c.push_back(expr());
            need(")");
            n->c.push_back(body());
            return n;
        }
        if (w == "while") {
            NodeP n = make(Node::WHILE);
            need("(");
            n->c.push_back(expr());
            need(")");
            n->c.push_back(body());
            return n;
        }
        if (w == "do") {
            NodeP n = make(Node::DOWHILE);
            n->c.push_back(body());
            eat(";");
            need("while");
            need("(");
            n->c.push_back(expr());
            need(")");
            return n;
        }
        if (w == "break") return make(Node::BREAK);
        if (w == "continue") return make(Node::CONTINUE);
        if (w == "return") {
            NodeP n = make(Node::RETURN);
            if (!is(";") && !is("}") && peek().k != Tok::END) n->c = {expr()};
            return n;
        }
        if (w == "throw") {
            NodeP n = make(Node::THROW);
            n->c = {expr()};
            return n;
        }
        if (w == "cast" || w == "untyped") return unary();
        if (w == "try") {
            NodeP n = make(Node::TRY);
            n->c.push_back(body());
            eat(";");
            while (eat("catch")) {
                need("(");
                n->s = ident();
                if (eat(":")) skipType();
                need(")");
                NodeP b = body();
                if (n->c.size() < 2) n->c.push_back(b);
                eat(";");
            }
            return n;
        }
        if (w == "switch") return switchExpr();
        if (w == "new") {
            NodeP n = make(Node::NEW, ident());
            while (eat(".")) n->s = ident();
            if (is("<")) {
                int d = 0;
                do {
                    d += is("<") ? 1 : is(">") ? -1 : is(">>") ? -2 : 0;
                    p++;
                } while (d > 0 && peek().k != Tok::END);
            }
            need("(");
            while (!eat(")")) {
                n->c.push_back(expr());
                if (!is(")")) need(",");
            }
            return n;
        }
        return make(Node::IDENT, w);
    }
    NodeP switchExpr() {
        NodeP n = make(Node::SWITCH);
        n->c.push_back(expr());
        need("{");
        // c = valor, luego pares (patrones SEQ | nullptr para default, cuerpo)
        while (!eat("}")) {
            NodeP pats = nullptr;
            if (eat("case")) {
                pats = make(Node::SEQ);
                do pats->c.push_back(binary(7));  // "|" separa patrones
                while (eat("|") || eat(","));
                if (eat("if")) {
                    pats->names.push_back("guard");
                    pats->c.push_back(expr());
                }
            } else need("default");
            need(":");
            NodeP b = make(Node::BLOCK);
            while (!is("case") && !is("default") && !is("}")) {
                if (eat(";")) continue;
                if (peek().k == Tok::END) fail("falta '}'");
                b->c.push_back(statement());
            }
            n->c.push_back(pats);
            n->c.push_back(b);
        }
        return n;
    }
    NodeP listLiteral() {
        need("[");
        NodeP n = make(Node::ARRAY);
        while (!eat("]")) {
            n->c.push_back(expr());
            if (n->c.size() == 1 && eat("=>")) {
                n->k = Node::MAP;
                n->c.push_back(expr());
                while (eat(",") && !is("]")) {
                    n->c.push_back(expr());
                    need("=>");
                    n->c.push_back(expr());
                }
                need("]");
                return n;
            }
            if (!is("]")) need(",");
        }
        return n;
    }
    NodeP objectLiteral() {
        need("{");
        NodeP n = make(Node::OBJECT);
        while (!eat("}")) {
            if (peek().k != Tok::ID && peek().k != Tok::STR && peek().k != Tok::ISTR) fail("se esperaba un campo");
            n->names.push_back(t[p++].s);
            need(":");
            n->c.push_back(expr());
            if (!is("}")) need(",");
        }
        return n;
    }
};

Program parse(const std::string& code) {
    Parser p;
    p.t = lex(code);
    return Program{p.program()};
}

// ================================================================ ejecucion
struct Env {
    std::unordered_map<std::string, Val> vars;
    std::shared_ptr<Env> parent;
};
using EnvP = std::shared_ptr<Env>;

struct Func : Obj {
    NodeP node;  // mantiene vivo el arbol
    EnvP env;
    bool callable() const override { return true; }
    std::string show(int) const override { return "function"; }
    Val call(Interp& in, Args& a) override {
        if (in.depth >= MAX_DEPTH) throw Error{"demasiada recursion"};
        EnvP e = std::make_shared<Env>();
        e->parent = env;
        size_t np = node->names.size();
        for (size_t i = 0; i < np; i++) e->vars[node->names[i]] = i < a.size() ? a[i] : node->c[i] ? in.eval(*node->c[i], env) : Val();
        in.depth++;
        struct Guard {
            int& d;
            ~Guard() { d--; }
        } g{in.depth};
        Interp::Flow saved = in.flow;
        in.flow = Interp::NONE;
        in.eval(*node->c[np], e);
        Val r = in.flow == Interp::RETURN ? in.ret : Val();
        in.ret = Val();
        in.flow = saved;
        return r;
    }
};

Interp::Interp() : globals(std::make_shared<Env>()) {}
Interp::~Interp() {
    for (auto& w : captured)
        if (auto e = w.lock()) e->vars.clear();
    globals->vars.clear();
}
void Interp::tick() {
    if (++steps > MAX_STEPS) throw Error{"script detenido: bucle demasiado largo"};
}
bool Interp::has(const std::string& n) const {
    auto it = globals->vars.find(n);
    return it != globals->vars.end() && it->second.t == Val::OBJ && it->second.o->callable();
}
Val Interp::global(const std::string& n) const {
    auto it = globals->vars.find(n);
    return it == globals->vars.end() ? Val() : it->second;
}
void Interp::setGlobal(const std::string& n, const Val& v) { globals->vars[n] = v; }

Val Interp::run(const Program& p) {
    flow = NONE;
    ret = Val();
    Val last = eval(*p.root, globals);
    if (flow == RETURN) last = ret;
    flow = NONE;
    ret = Val();
    return last;
}
Val Interp::call(const Val& fn, Args a) {
    if (fn.t != Val::OBJ || !fn.o->callable()) throw Error{"no es una funcion"};
    tick();
    return fn.o->call(*this, a);
}

Val Interp::lookup(const std::string& name, const EnvP& env) {
    for (Env* e = env.get(); e; e = e->parent.get()) {
        auto it = e->vars.find(name);
        if (it != e->vars.end()) return it->second;
    }
    Val v;
    if (resolve && resolve(name, v)) return v;
    throw Error{"nombre desconocido: " + name};
}

static int32_t toInt(const Val& v) {
    double d = v.toNum();
    return std::isfinite(d) ? (int32_t)(uint32_t)(int64_t)d : 0;
}

Val Interp::binary(const std::string& op, const Val& a, const Val& b) {
    if (op == "+") {
        if (a.t == Val::STR || b.t == Val::STR) {
            std::string r = a.str() + b.str();
            if (r.size() > MAX_STR) throw Error{"texto demasiado largo"};
            steps += (long)(r.size() / 64);
            return Val(r);
        }
    }
    if (op == "==") return Val(same(a, b));
    if (op == "!=") return Val(!same(a, b));
    if (op == "<" || op == ">" || op == "<=" || op == ">=") {
        int c;
        if (a.t == Val::STR && b.t == Val::STR) c = a.s->compare(*b.s);
        else c = a.toNum() < b.toNum() ? -1 : a.toNum() > b.toNum() ? 1 : 0;
        return Val(op == "<" ? c < 0 : op == ">" ? c > 0 : op == "<=" ? c <= 0 : c >= 0);
    }
    if (op == "&") return Val::num(toInt(a) & toInt(b));
    if (op == "|") return Val::num(toInt(a) | toInt(b));
    if (op == "^") return Val::num(toInt(a) ^ toInt(b));
    if (op == "<<") return Val::num((int32_t)((uint32_t)toInt(a) << (toInt(b) & 31)));
    if (op == ">>") return Val::num(toInt(a) >> (toInt(b) & 31));
    if (op == ">>>") return Val::num((double)((uint32_t)toInt(a) >> (toInt(b) & 31)));
    double x = a.toNum(), y = b.toNum(), r;
    bool ints = a.t == Val::INT && b.t == Val::INT;
    if (op == "+") r = x + y;
    else if (op == "-") r = x - y;
    else if (op == "*") r = x * y;
    else if (op == "/") r = x / y, ints = false;
    else if (op == "%") r = std::fmod(x, y);
    else throw Error{"operador no soportado " + op};
    Val v(r);
    if (ints && std::isfinite(r)) v.t = Val::INT;
    return v;
}

void Interp::assignTo(const Node& t, const Val& v, const EnvP& env) {
    if (t.k == Node::IDENT) {
        for (Env* e = env.get(); e; e = e->parent.get()) {
            auto it = e->vars.find(t.s);
            if (it != e->vars.end()) {
                it->second = v;
                return;
            }
        }
        if (assign && assign(t.s, v)) return;
        globals->vars[t.s] = v;
    } else if (t.k == Node::FIELD) {
        Val o = eval(*t.c[0], env);
        if (o.t != Val::OBJ) throw Error{"null no tiene el campo " + t.s};
        o.o->set(*this, t.s, v);
    } else {
        Val o = eval(*t.c[0], env);
        if (o.t != Val::OBJ) throw Error{"no se puede indexar null"};
        o.o->setIndex(*this, eval(*t.c[1], env), v);
    }
}

Val Interp::eval(const Node& n, const EnvP& env) {
    tick();
    try {
        switch (n.k) {
            case Node::CONST: return n.v;
            case Node::IDENT: return lookup(n.s, env);
            case Node::INTERP: {
                std::string r;
                for (auto& c : n.c) {
                    r += eval(*c, env).str();
                    if (r.size() > MAX_STR) throw Error{"texto demasiado largo"};
                }
                return Val(r);
            }
            case Node::SEQ: {  // secuencia en el mismo ambito
                Val last;
                for (auto& c : n.c) {
                    last = eval(*c, env);
                    if (flow != NONE) break;
                }
                return last;
            }
            case Node::BLOCK: {
                EnvP e = std::make_shared<Env>();
                e->parent = env;
                Val last;
                for (auto& c : n.c) {
                    last = eval(*c, e);
                    if (flow != NONE) break;
                }
                return last;
            }
            case Node::VAR: {
                Val v = n.c.empty() ? Val() : eval(*n.c[0], env);
                env->vars[n.s] = v;
                return v;
            }
            case Node::FUNC: {
                auto f = std::make_shared<Func>();
                f->node = std::make_shared<Node>(n);
                f->env = env;
                if (env != globals && (captured.empty() || captured.back().lock() != env)) {
                    if (captured.size() > 4096)
                        captured.erase(std::remove_if(captured.begin(), captured.end(), [](const std::weak_ptr<Env>& w) { return w.expired(); }), captured.end());
                    captured.push_back(env);
                }
                Val v(f);
                if (!n.s.empty()) env->vars[n.s] = v;
                return v;
            }
            case Node::IF:
                if (eval(*n.c[0], env).truthy()) return eval(*n.c[1], env);
                return n.c.size() > 2 ? eval(*n.c[2], env) : Val();
            case Node::TERNARY: return eval(*n.c[eval(*n.c[0], env).truthy() ? 1 : 2], env);
            case Node::WHILE:
            case Node::DOWHILE: {
                bool doWhile = n.k == Node::DOWHILE;
                const Node &cond = *n.c[doWhile ? 1 : 0], &body = *n.c[doWhile ? 0 : 1];
                bool first = doWhile;
                while (first || eval(cond, env).truthy()) {
                    first = false;
                    eval(body, env);
                    if (flow == BREAK) { flow = NONE; break; }
                    if (flow == CONTINUE) flow = NONE;
                    if (flow != NONE) break;
                }
                return Val();
            }
            case Node::FOR: {
                EnvP e = std::make_shared<Env>();
                e->parent = env;
                auto step = [&](const Val& a, const Val& b) {
                    e->vars[n.names[0]] = a;
                    if (n.names.size() > 1) e->vars[n.names[1]] = b;
                    eval(*n.c[1], e);
                    if (flow == BREAK) { flow = NONE; return false; }
                    if (flow == CONTINUE) flow = NONE;
                    return flow == NONE;
                };
                if (n.c[0]->k == Node::RANGE) {
                    long a = (long)eval(*n.c[0]->c[0], env).toNum(), b = (long)eval(*n.c[0]->c[1], env).toNum();
                    for (long i = a; i < b; i++) {
                        tick();
                        if (!step(Val::num((double)i), Val())) break;
                    }
                    return Val();
                }
                Val it = eval(*n.c[0], env);
                if (auto* a = dynamic_cast<Array*>(it.o.get())) {
                    for (size_t i = 0; i < a->v.size(); i++) {
                        tick();
                        bool kv = n.names.size() > 1;
                        if (!step(kv ? Val((int)i) : a->v[i], kv ? a->v[i] : Val())) break;
                    }
                } else if (auto* m = dynamic_cast<Map*>(it.o.get())) {
                    auto items = m->v;
                    for (auto& p : items) {
                        tick();
                        bool kv = n.names.size() > 1;
                        if (!step(kv ? p.first : p.second, p.second)) break;
                    }
                } else if (it.t == Val::OBJ) {  // grupos del juego: length + indice
                    long len = (long)it.o->get(*this, "length").toNum();
                    for (long i = 0; i < len; i++) {
                        tick();
                        if (!step(it.o->index(*this, Val((int)i)), Val())) break;
                    }
                } else throw Error{"no se puede recorrer " + it.str()};
                return Val();
            }
            case Node::BREAK: flow = BREAK; return Val();
            case Node::CONTINUE: flow = CONTINUE; return Val();
            case Node::RETURN:
                ret = n.c.empty() ? Val() : eval(*n.c[0], env);
                flow = RETURN;
                return ret;
            case Node::THROW: throw Error{eval(*n.c[0], env).str()};
            case Node::TRY: {
                try {
                    return eval(*n.c[0], env);
                } catch (const Error& er) {
                    if (steps > MAX_STEPS || n.c.size() < 2) throw;
                    EnvP e = std::make_shared<Env>();
                    e->parent = env;
                    e->vars[n.s] = Val(er.msg);
                    return eval(*n.c[1], e);
                }
            }
            case Node::SWITCH: {
                Val v = eval(*n.c[0], env);
                for (size_t i = 1; i + 1 < n.c.size(); i += 2) {
                    const NodeP& pats = n.c[i];
                    bool match = !pats;
                    if (pats) {
                        size_t np = pats->c.size() - (pats->names.empty() ? 0 : 1);
                        for (size_t k = 0; k < np && !match; k++) {
                            const Node& pt = *pats->c[k];
                            match = (pt.k == Node::IDENT && pt.s == "_") || same(v, eval(pt, env));
                        }
                        if (match && !pats->names.empty()) match = eval(*pats->c.back(), env).truthy();
                    }
                    if (match) return eval(*n.c[i + 1], env);
                }
                return Val();
            }
            case Node::ARRAY: {
                auto a = std::make_shared<Array>();
                for (auto& c : n.c) a->v.push_back(eval(*c, env));
                return Val(a);
            }
            case Node::MAP: {
                auto m = std::make_shared<Map>();
                for (size_t i = 0; i + 1 < n.c.size(); i += 2) {
                    Val k = eval(*n.c[i], env);
                    m->put(k, eval(*n.c[i + 1], env));
                }
                return Val(m);
            }
            case Node::OBJECT: {
                auto m = std::make_shared<Map>();
                m->anon = true;
                for (size_t i = 0; i < n.c.size(); i++) m->put(Val(n.names[i]), eval(*n.c[i], env));
                return Val(m);
            }
            case Node::RANGE: {
                long a = (long)eval(*n.c[0], env).toNum(), b = (long)eval(*n.c[1], env).toNum();
                auto r = std::make_shared<Array>();
                if (b - a > (long)MAX_ITEMS) throw Error{"rango demasiado grande"};
                for (long i = a; i < b; i++) r->v.push_back(Val::num((double)i));
                return Val(r);
            }
            case Node::NEW: {
                Args a;
                for (auto& c : n.c) a.push_back(eval(*c, env));
                if (n.s == "Array") return Val(std::make_shared<Array>());
                if (n.s == "Map" || n.s == "StringMap" || n.s == "IntMap" || n.s == "ObjectMap") return Val(std::make_shared<Map>());
                Val cls = lookup(n.s, env);
                if (cls.t != Val::OBJ) throw Error{"clase desconocida: " + n.s};
                return cls.o->construct(*this, a);
            }
            case Node::FIELD: {
                Val o = eval(*n.c[0], env);
                if (o.t == Val::NUL) {
                    if (n.flag) return Val();
                    throw Error{"null no tiene el campo " + n.s};
                }
                if (o.t == Val::OBJ) return o.o->get(*this, n.s);
                if (o.t == Val::STR) return stringField(o.s, n.s);
                throw Error{"campo desconocido: " + n.s};
            }
            case Node::INDEX: {
                Val o = eval(*n.c[0], env), i = eval(*n.c[1], env);
                if (o.t == Val::STR) {
                    double k = i.toNum();
                    return k >= 0 && k < o.s->size() ? Val(std::string(1, (*o.s)[(size_t)k])) : Val();
                }
                if (o.t != Val::OBJ) throw Error{"no se puede indexar null"};
                return o.o->index(*this, i);
            }
            case Node::CALL: {
                Val f = eval(*n.c[0], env);
                Args a;
                for (size_t i = 1; i < n.c.size(); i++) a.push_back(eval(*n.c[i], env));
                if (f.t != Val::OBJ || !f.o->callable())
                    throw Error{"no es una funcion: " + (n.c[0]->s.empty() ? std::string("?") : n.c[0]->s)};
                return f.o->call(*this, a);
            }
            case Node::UNARY: {
                Val v = eval(*n.c[0], env);
                if (n.s == "!") return Val(!v.truthy());
                if (n.s == "~") return Val::num(~toInt(v));
                Val r(-v.toNum());
                if (v.t == Val::INT) r.t = Val::INT;
                return r;
            }
            case Node::BINARY: {
                Val a = eval(*n.c[0], env);
                if (n.s == "&&") return Val(a.truthy() && eval(*n.c[1], env).truthy());
                if (n.s == "||") return Val(a.truthy() || eval(*n.c[1], env).truthy());
                if (n.s == "??") return a.t != Val::NUL ? a : eval(*n.c[1], env);
                return binary(n.s, a, eval(*n.c[1], env));
            }
            case Node::ASSIGN: {
                Val v;
                if (n.s == "=") v = eval(*n.c[1], env);
                else if (n.s == "?\?=") {
                    Val cur = eval(*n.c[0], env);
                    if (cur.t != Val::NUL) return cur;
                    v = eval(*n.c[1], env);
                } else v = binary(n.s.substr(0, n.s.size() - 1), eval(*n.c[0], env), eval(*n.c[1], env));
                assignTo(*n.c[0], v, env);
                return v;
            }
            case Node::INCDEC: {
                Val old = eval(*n.c[0], env);
                Val v = binary(n.s == "++" ? "+" : "-", old, Val(1));
                assignTo(*n.c[0], v, env);
                return n.flag ? v : old;
            }
        }
    } catch (Error& e) {
        if (!e.line) e.line = n.line;
        throw;
    }
    return Val();
}

}  // namespace hx
