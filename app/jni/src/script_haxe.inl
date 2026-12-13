// Puente entre HScript (hscript.h) y el juego. Se incluye desde script.cpp.
// Los objetos del juego se representan por su ruta ("boyfriend", "miSprite.scale") y se leen/escriben
// con property(); las funciones se resuelven contra la API de Lua del mismo script, asi no se duplican.

static hx::Val runHx(Script& s, const std::string& key, const std::function<hx::Val()>& f) {
    if (s.hsDepth >= 8) return hx::Val();
    if (s.hsDepth == 0) s.hs->resetBudget();
    s.hsDepth++;
    hx::Val r;
    try {
        r = f();
    } catch (const hx::Error& e) {
        s.report("hx:" + key, key + ": " + e.what());
    } catch (const std::bad_alloc&) {
        s.report("hx:" + key, key + ": sin memoria");
    }
    s.hsDepth--;
    return r;
}

static hx::Val valOf(const LVal& v) {
    switch (v.type) {
        case LVal::NUM: return hx::Val::num(v.n);
        case LVal::BOOL: return hx::Val(v.b);
        case LVal::STR: return hx::Val(v.s);
        default: return hx::Val();
    }
}

struct HxObj : hx::Obj {
    Script* s;
    explicit HxObj(Script* sc) : s(sc) {}
    Play& play() const { return *s->play; }
};
// objeto del juego o sprite, identificado por su ruta
struct PathObj : HxObj {
    std::string path;
    PathObj(Script* sc, const std::string& p) : HxObj(sc), path(p) {}
    hx::Val get(hx::Interp& in, const std::string& n) override;
    void set(hx::Interp& in, const std::string& n, const hx::Val& v) override;
    hx::Val index(hx::Interp& in, const hx::Val& i) override;
    std::string show(int) const override { return path; }
};
static hx::Val pathVal(Script* s, const std::string& path) { return hx::Val(std::make_shared<PathObj>(s, path)); }

static LVal lvalOf(const hx::Val& v) {
    if (v.isNum()) return LVal(v.n);
    if (v.t == hx::Val::BOOL) return LVal(v.n != 0);
    if (v.t == hx::Val::STR) return LVal(*v.s);
    if (auto* p = dynamic_cast<PathObj*>(v.o.get())) return LVal(p->path);
    return LVal();
}

// "left" limita el total de elementos: una tabla que se contiene a si misma creceria sin fin
static void toLua(lua_State* L, const hx::Val& v, int depth, int& left) {
    luaL_checkstack(L, 4, "hscript");
    switch (v.t) {
        case hx::Val::NUL: lua_pushnil(L); return;
        case hx::Val::BOOL: lua_pushboolean(L, v.n != 0); return;
        case hx::Val::INT: lua_pushinteger(L, (lua_Integer)v.n); return;
        case hx::Val::FLOAT: lua_pushnumber(L, v.n); return;
        case hx::Val::STR: lua_pushlstring(L, v.s->data(), v.s->size()); return;
        default: break;
    }
    if (auto* p = dynamic_cast<PathObj*>(v.o.get())) {
        lua_pushlstring(L, p->path.data(), p->path.size());
    } else if (auto* a = dynamic_cast<hx::Array*>(v.o.get())) {
        if (depth > 6) return lua_pushnil(L);
        lua_newtable(L);
        for (size_t i = 0; i < a->v.size(); i++) {
            if (--left < 0) break;
            toLua(L, a->v[i], depth + 1, left);
            lua_rawseti(L, -2, (lua_Integer)i + 1);
        }
    } else if (auto* m = dynamic_cast<hx::Map*>(v.o.get())) {
        if (depth > 6) return lua_pushnil(L);
        lua_newtable(L);
        for (auto& kv : m->v) {
            if (--left < 0) break;
            if (kv.first.isNum()) lua_pushinteger(L, (lua_Integer)kv.first.n);
            else {
                std::string k = kv.first.str();
                lua_pushlstring(L, k.data(), k.size());
            }
            toLua(L, kv.second, depth + 1, left);
            lua_rawset(L, -3);
        }
    } else lua_pushnil(L);
}

static void toLua(lua_State* L, const hx::Val& v) {
    int left = 20000;
    toLua(L, v, 0, left);
}

static hx::Val fromLua(lua_State* L, int i, int depth, int& left) {
    i = lua_absindex(L, i);
    switch (lua_type(L, i)) {
        case LUA_TBOOLEAN: return hx::Val(lua_toboolean(L, i) != 0);
        case LUA_TNUMBER: return hx::Val::num(argN(L, i));
        case LUA_TSTRING: {
            size_t n = 0;
            const char* c = lua_tolstring(L, i, &n);
            return hx::Val(std::string(c, n));
        }
        case LUA_TTABLE: {
            if (depth > 6) return hx::Val();
            luaL_checkstack(L, 4, "hscript");
            lua_Integer len = (lua_Integer)lua_rawlen(L, i);
            std::shared_ptr<hx::Map> m;
            auto a = std::make_shared<hx::Array>();
            int count = 0;
            lua_pushnil(L);
            while (lua_next(L, i)) {
                if (++count > 4096 || --left < 0) {
                    lua_pop(L, 2);
                    break;
                }
                bool seq = lua_isinteger(L, -2) && lua_tointeger(L, -2) >= 1 && lua_tointeger(L, -2) <= len;
                if (!seq) {
                    if (!m) m = std::make_shared<hx::Map>(), m->anon = true;
                    hx::Val k = lua_type(L, -2) == LUA_TNUMBER ? hx::Val::num(lua_tonumber(L, -2))
                                                             : hx::Val(std::string(lua_type(L, -2) == LUA_TSTRING ? lua_tostring(L, -2) : "?"));
                    m->put(k, fromLua(L, -1, depth + 1, left));
                }
                lua_pop(L, 1);
            }
            for (lua_Integer k = 1; k <= len && k <= 4096 && --left >= 0; k++) {
                lua_rawgeti(L, i, k);
                if (m) m->put(hx::Val::num((double)k), fromLua(L, -1, depth + 1, left));
                else a->v.push_back(fromLua(L, -1, depth + 1, left));
                lua_pop(L, 1);
            }
            if (m) return hx::Val(m);
            return hx::Val(a);
        }
        default: return hx::Val();
    }
}

static hx::Val fromLua(lua_State* L, int i) {
    int left = 20000;
    return fromLua(L, i, 0, left);
}

static bool hasApi(Script& s, const std::string& name) {
    rawGetGlobal(s.L, name.c_str());
    bool f = lua_isfunction(s.L, -1);
    lua_pop(s.L, 1);
    return f;
}
// llama una funcion de la API (o cualquier global de Lua) del script
static hx::Val callApi(Script& s, const std::string& name, const hx::Args& a) {
    lua_State* L = s.L;
    if (!lua_checkstack(L, (int)std::min<size_t>(a.size(), 64) + 8)) throw hx::Error{"pila llena"};
    int top = lua_gettop(L);
    rawGetGlobal(L, name.c_str());
    if (!lua_isfunction(L, -1)) {
        lua_settop(L, top);
        throw hx::Error{"funcion desconocida: " + name};
    }
    size_t n = std::min<size_t>(a.size(), 64);
    for (size_t i = 0; i < n; i++) toLua(L, a[i]);
    if (protectedCall(s, (int)n, 1) != LUA_OK) {
        const char* e = lua_tostring(L, -1);
        std::string msg = e ? e : "error";
        lua_settop(L, top);
        throw hx::Error{name + ": " + msg};
    }
    hx::Val r = fromLua(L, -1);
    lua_settop(L, top);
    return r;
}

static bool isGameObject(const std::string& n) {
    static const std::set<std::string> names = {"boyfriend", "dad", "gf", "boyfriendGroup", "dadGroup", "gfGroup", "camGame", "camHUD",
        "camOther", "camFollow", "camFollowPos", "iconP1", "iconP2", "healthBar", "healthBarBG", "scoreTxt", "timeBar", "timeBarBG",
        "timeTxt", "botplayTxt", "unspawnNotes", "notes", "eventNotes", "playerStrums", "opponentStrums", "strumLineNotes"};
    return names.count(n) > 0;
}

// nombre visto como miembro de PlayState; false si no es nada del juego
static bool gameMember(Script* s, const std::string& n, hx::Val& out) {
    Play& p = *s->play;
    if (isGameObject(n)) {
        out = pathVal(s, n);
        return true;
    }
    LVal v;
    if (n.find('.') == std::string::npos && !p.obj(n) && property(p, n, nullptr, v)) {
        out = valOf(v);
        return true;
    }
    auto it = s->host->vars.find(n);
    if (it != s->host->vars.end()) {
        out = it->second;
        return true;
    }
    return false;
}

// ---------------------------------------------------------------- tweens y temporizadores
struct HxTween : HxObj {
    std::string tag;
    HxTween(Script* sc, const std::string& t) : HxObj(sc), tag(t) {}
    hx::Val get(hx::Interp&, const std::string& n) override {
        std::string t = tag;
        Play* p = s->play;
        if (n == "cancel" || n == "destroy") return hx::native([p, t](hx::Interp&, hx::Args&) { cancelTweenTag(*p, t); return hx::Val(); });
        if (n == "active" || n == "finished") {
            bool alive = false;
            for (auto& tw : p->tweens) alive |= tw.tag == t;
            return hx::Val(n == "active" ? alive : !alive);
        }
        throw hx::Error{"FlxTween no tiene " + n};
    }
};

static std::function<void()> hxDone(Script* s, const hx::Val& fn, const std::string& tag) {
    if (fn.t != hx::Val::OBJ || !fn.o->callable()) return nullptr;
    return [s, fn, tag]() {
        if (s->closed) return;
        hx::Val handle(std::make_shared<HxTween>(s, tag));
        runHx(*s, "onComplete", [&]() { return s->hs->call(fn, {handle}); });
    };
}
static hx::Val field(const hx::Val& map, const char* name) {
    auto* m = dynamic_cast<hx::Map*>(map.o.get());
    const hx::Val* f = m ? m->find(hx::Val(name)) : nullptr;
    return f ? *f : hx::Val();
}

static hx::Val hxTweenCall(Script* s, const std::string& kind, hx::Args& a) {
    Play& p = *s->play;
    std::string tag = "__hxtw" + std::to_string(++s->host->hxNext);
    bool num = kind == "num", color = kind == "color";
    hx::Val opts = hx::arg(a, num ? 3 : color ? 4 : 3);
    Tween base;
    base.tag = tag;
    base.notify = false;
    base.dur = std::max(0.001, hx::arg(a, num ? 2 : color ? 1 : 2).toNum());
    hx::Val e = field(opts, "ease");
    base.ease = e.t == hx::Val::STR ? *e.s : "linear";
    base.t = -std::max(0.0, field(opts, "startDelay").toNum());
    std::vector<Tween> add;
    if (num) {
        hx::Val fn = hx::arg(a, 4);
        base.from = hx::arg(a, 0).toNum(), base.to = hx::arg(a, 1).toNum();
        base.step = [s, fn](double v) {
            if (!s->closed && fn.t == hx::Val::OBJ) runHx(*s, "FlxTween.num", [&]() { return s->hs->call(fn, {hx::Val(v)}); });
        };
        add.push_back(base);
    } else if (color) {
        if (auto* o = dynamic_cast<PathObj*>(hx::arg(a, 0).o.get())) {
            base.obj = o->path, base.prop = "color", base.isColor = true;
            base.from = (uint32_t)(long long)hx::arg(a, 2).toNum() & 0xFFFFFF;
            base.to = (uint32_t)(long long)hx::arg(a, 3).toNum() & 0xFFFFFF;
            add.push_back(base);
        }
    } else {
        hx::Val target = hx::arg(a, 0);
        auto* props = dynamic_cast<hx::Map*>(hx::arg(a, 1).o.get());
        if (!props) throw hx::Error{"FlxTween.tween necesita {propiedad: valor}"};
        auto* po = dynamic_cast<PathObj*>(target.o.get());
        for (auto& kv : props->v) {
            Tween t = base;
            t.to = kv.second.toNum();
            std::string name = kv.first.str();
            if (po) {
                t.obj = po->path, t.prop = name;
                LVal cur;
                if (!property(p, t.obj + "." + name, nullptr, cur)) {
                    s->report("hxtween:" + name, "tween no soportado: " + t.obj + "." + name);
                    continue;
                }
                t.from = toNum(cur);
            } else if (auto map = std::dynamic_pointer_cast<hx::Map>(target.o)) {
                t.from = field(target, name.c_str()).toNum();
                t.step = [map, name](double v) { map->put(hx::Val(name), hx::Val(v)); };
            } else throw hx::Error{"no se puede hacer tween sobre eso"};
            add.push_back(t);
        }
    }
    if (!add.empty()) add.back().done = hxDone(s, field(opts, "onComplete"), tag);
    for (auto& t : add)
        if (p.tweens.size() < 1024) p.tweens.push_back(t);
    return hx::Val(std::make_shared<HxTween>(s, tag));
}

struct HxTimer : HxObj {
    std::string tag;
    int loops = 1, done = 0;
    explicit HxTimer(Script* sc) : HxObj(sc), tag("__hxtm" + std::to_string(++sc->host->hxNext)) {}
    hx::Val get(hx::Interp&, const std::string& n) override {
        auto self = std::static_pointer_cast<HxTimer>(shared_from_this());
        if (n == "start") return hx::native([self](hx::Interp&, hx::Args& a) {
            Play& p = *self->s->play;
            cancelTimerTag(p, self->tag);
            LuaTimer t;
            t.tag = self->tag;
            t.dur = std::max(0.001, a.empty() ? 1.0 : a[0].toNum());
            t.loops = self->loops = a.size() > 2 ? (int)a[2].toNum() : 1;
            self->done = 0;
            hx::Val fn = hx::arg(a, 1);
            Script* s = self->s;
            std::weak_ptr<HxTimer> weak = self;
            std::shared_ptr<HxTimer> keep = self;  // el callback recibe el propio temporizador
            t.fn = [s, fn, keep](int done) {
                keep->done = done;
                if (!s->closed && fn.t == hx::Val::OBJ)
                    runHx(*s, "FlxTimer", [&]() { return s->hs->call(fn, {hx::Val(std::static_pointer_cast<hx::Obj>(keep))}); });
            };
            if (p.timers.size() < 512) p.timers.push_back(t);
            return hx::Val(std::static_pointer_cast<hx::Obj>(self));
        });
        if (n == "cancel" || n == "destroy") return hx::native([self](hx::Interp&, hx::Args&) { cancelTimerTag(*self->s->play, self->tag); return hx::Val(); });
        if (n == "elapsedLoops") return hx::Val(done);
        if (n == "loopsLeft") return hx::Val(loops > 0 ? loops - done : -1);
        if (n == "loops") return hx::Val(loops);
        if (n == "finished") return hx::Val(loops > 0 && done >= loops);
        throw hx::Error{"FlxTimer no tiene " + n};
    }
};

// ---------------------------------------------------------------- rutas
static std::string baseOf(const std::string& path) { return path.substr(0, path.find_last_of('.')); }
static bool endsIn(const std::string& s, const char* suf) {
    size_t n = strlen(suf);
    return s.size() > n && s.compare(s.size() - n, n, suf) == 0;
}
// metodo que llama una funcion de la API poniendo la ruta como primer argumento
static hx::Val apiMethod(Script* s, const std::string& fn, const std::string& tag) {
    return hx::native([s, fn, tag](hx::Interp&, hx::Args& a) {
        hx::Args full{hx::Val(tag)};
        full.insert(full.end(), a.begin(), a.end());
        return callApi(*s, fn, full);
    });
}
// como apiMethod pero devuelve el propio sprite, para encadenar: new FlxSprite().makeGraphic(...)
static hx::Val chainMethod(Script* s, const std::string& fn, const std::string& tag) {
    hx::Val call = apiMethod(s, fn, tag);
    return hx::native([s, call, tag](hx::Interp& in, hx::Args& a) {
        in.call(call, a);
        return pathVal(s, tag);
    });
}
static int groupSize(Play& p, const std::string& g) {
    if (g == "unspawnNotes" || g == "notes") return (int)p.notes.size();
    if (g == "eventNotes") return (int)p.events.size();
    if (g == "playerStrums" || g == "opponentStrums") return 4;
    if (g == "strumLineNotes") return 8;
    return -1;
}

static void setProp(Script* s, const std::string& full, const hx::Val& v) {
    LVal lv = lvalOf(v), out;
    if (!property(*s->play, full, &lv, out)) s->report("prop:" + full, "propiedad no soportada: " + full);
}

hx::Val PathObj::index(hx::Interp&, const hx::Val& i) {
    std::string g = endsIn(path, ".members") ? baseOf(path) : path;
    int k = (int)i.toNum();
    if (groupSize(play(), g) < 0 || k < 0 || k >= groupSize(play(), g)) return hx::Val();
    return pathVal(s, path + "[" + std::to_string(k) + "]");
}

hx::Val PathObj::get(hx::Interp&, const std::string& n) {
    Script* sc = s;
    std::string me = path, full = path + "." + n;
    auto fn = [&](std::function<hx::Val(hx::Interp&, hx::Args&)> f) { return hx::native(std::move(f)); };
    // --- subobjetos con metodos propios
    if (endsIn(me, ".animation")) {
        std::string tag = baseOf(me);
        if (n == "addByPrefix" || n == "add") return apiMethod(sc, "addAnimationByPrefix", tag);
        if (n == "play") return apiMethod(sc, "playAnim", tag);
        if (n == "addByIndices") return fn([sc, tag](hx::Interp&, hx::Args& a) {  // (nombre, prefijo, indices, sufijo, fps, loop)
            return callApi(*sc, "addAnimationByIndices", {hx::Val(tag), hx::arg(a, 0), hx::arg(a, 1), hx::arg(a, 2),
                                                          a.size() > 4 ? a[4] : hx::Val(24), a.size() > 5 ? a[5] : hx::Val(false)});
        });
        if (n == "exists" || n == "getByName") return fn([sc, tag](hx::Interp&, hx::Args& a) {
            std::string anim = hx::arg(a, 0).str();
            LuaObj* o = sc->play->obj(tag);
            if (o) return hx::Val(o->anims.count(anim) > 0);
            Character* c = charOf(*sc->play, tag);
            return hx::Val(c && c->has(anim));
        });
    }
    if (endsIn(me, ".scale") || endsIn(me, ".offset")) {
        if (n == "set") return fn([sc, me](hx::Interp&, hx::Args& a) {
            hx::Val x = a.empty() ? hx::Val(0) : a[0], y = a.size() > 1 ? a[1] : x;
            setProp(sc, me + ".x", x);
            setProp(sc, me + ".y", y);
            return hx::Val();
        });
    }
    if (endsIn(me, ".scrollFactor") && n == "set") {
        std::string tag = baseOf(me);
        return fn([sc, tag](hx::Interp&, hx::Args& a) {
            hx::Val x = a.empty() ? hx::Val(0) : a[0];
            return callApi(*sc, "setScrollFactor", {hx::Val(tag), x, a.size() > 1 ? a[1] : x});
        });
    }
    // --- camaras
    if (isCamName(me)) {
        if (n == "shake") return apiMethod(sc, "cameraShake", me);
        if (n == "flash") return apiMethod(sc, "cameraFlash", me);
        if (n == "fade") return apiMethod(sc, "cameraFade", me);
    }
    // --- grupos
    int size = groupSize(play(), endsIn(me, ".members") ? baseOf(me) : me);
    if (size >= 0) {
        if (n == "length") return hx::Val(size);
        if (n == "members") return pathVal(sc, full);
        auto self = std::static_pointer_cast<PathObj>(shared_from_this());
        if (n == "forEach" || n == "forEachAlive") return fn([self, size](hx::Interp& in, hx::Args& a) {
            for (int i = 0; i < size; i++) in.call(hx::arg(a, 0), {self->index(in, hx::Val(i))});
            return hx::Val();
        });
    }
    // --- metodos de sprites, textos y personajes
    bool top = me.find('.') == std::string::npos && me.find('[') == std::string::npos;
    if (top) {
        if (n == "loadGraphic") return chainMethod(sc, "loadGraphic", me);
        if (n == "makeGraphic") return chainMethod(sc, "makeGraphic", me);
        if (n == "screenCenter") return apiMethod(sc, "screenCenter", me);
        if (n == "updateHitbox") return apiMethod(sc, "updateHitbox", me);
        if (n == "setGraphicSize") return apiMethod(sc, "setGraphicSize", me);
        if (n == "playAnim") return apiMethod(sc, "playAnim", me);
        if (n == "addOffset") return apiMethod(sc, "addOffset", me);
        if (n == "dance") return apiMethod(sc, "characterDance", me);
        if (n == "setPosition") return fn([sc, me](hx::Interp&, hx::Args& a) {
            setProp(sc, me + ".x", a.empty() ? hx::Val(0) : a[0]);
            setProp(sc, me + ".y", a.size() > 1 ? a[1] : hx::Val(0));
            return hx::Val();
        });
        if (n == "destroy") return fn([sc, me](hx::Interp&, hx::Args&) { return callApi(*sc, "removeLuaSprite", {hx::Val(me), hx::Val(true)}); });
        if (n == "kill" || n == "revive") {
            bool alive = n == "revive";
            return fn([sc, me, alive](hx::Interp&, hx::Args&) { setProp(sc, me + ".visible", hx::Val(alive)); return hx::Val(); });
        }
        if (n == "getMidpoint" || n == "getGraphicMidpoint") return fn([sc, me](hx::Interp&, hx::Args&) {
            auto m = std::make_shared<hx::Map>();
            m->anon = true;
            m->put(hx::Val("x"), callApi(*sc, "getMidpointX", {hx::Val(me)}));
            m->put(hx::Val("y"), callApi(*sc, "getMidpointY", {hx::Val(me)}));
            return hx::Val(m);
        });
        if (n == "setFormat") return fn([sc, me](hx::Interp&, hx::Args& a) {  // (fuente, tamano, color, alineacion)
            if (a.size() > 1) callApi(*sc, "setTextSize", {hx::Val(me), a[1]});
            if (a.size() > 2) callApi(*sc, "setTextColor", {hx::Val(me), a[2]});
            if (a.size() > 3) callApi(*sc, "setTextAlignment", {hx::Val(me), a[3]});
            return pathVal(sc, me);
        });
        if (n == "setBorderStyle") return fn([sc, me](hx::Interp&, hx::Args& a) {
            return callApi(*sc, "setTextBorder", {hx::Val(me), a.size() > 2 ? a[2] : hx::Val(1)});
        });
    }
    // --- propiedades
    LVal v;
    if (property(play(), full, nullptr, v)) return valOf(v);
    if (n == "scale" || n == "scrollFactor" || n == "offset" || n == "animation" || n == "curAnim" || n == "velocity")
        return pathVal(sc, full);
    if (n == "camera") {
        LuaObj* o = play().obj(me);
        return pathVal(sc, o && o->cam == CAM_HUD ? "camHUD" : o && o->cam == CAM_OTHER ? "camOther" : "camGame");
    }
    sc->report("prop:" + full, "propiedad no soportada: " + full);
    return hx::Val();
}

void PathObj::set(hx::Interp&, const std::string& n, const hx::Val& v) {
    if (n == "cameras" || n == "camera") {
        hx::Val cam = v;
        if (auto* a = dynamic_cast<hx::Array*>(v.o.get())) cam = a->v.empty() ? hx::Val() : a->v[0];
        callApi(*s, "setObjectCamera", {hx::Val(path), cam});
    } else if (n == "frames") callApi(*s, "loadFrames", {hx::Val(path), v});
    else if (n == "alignment") callApi(*s, "setTextAlignment", {hx::Val(path), v});
    else if (n == "borderSize") callApi(*s, "setTextBorder", {hx::Val(path), v});
    else if (n == "antialiasing" || n == "font" || n == "borderStyle" || n == "borderColor" || n == "active" || n == "moves") return;
    else setProp(s, path + "." + n, v);
}

// ---------------------------------------------------------------- clases
// objeto hecho de funciones y constantes
struct HxClass : HxObj {
    std::string name;
    std::function<bool(const std::string&, hx::Val&)> getter;
    std::function<bool(const std::string&, const hx::Val&)> setter;
    std::function<hx::Val(hx::Args&)> ctor;
    HxClass(Script* sc, const std::string& n) : HxObj(sc), name(n) {}
    hx::Val get(hx::Interp&, const std::string& n) override {
        hx::Val v;
        if (getter && getter(n, v)) return v;
        s->report("hx:" + name + "." + n, name + "." + n + " no esta soportado");
        return hx::Val();
    }
    void set(hx::Interp&, const std::string& n, const hx::Val& v) override {
        if (!setter || !setter(n, v)) s->report("hx:" + name + "." + n, "no se puede asignar " + name + "." + n);
    }
    hx::Val construct(hx::Interp& in, hx::Args& a) override {
        if (!ctor) return HxObj::construct(in, a);
        return ctor(a);
    }
    std::string show(int) const override { return name; }
};
using HxFn = std::function<hx::Val(hx::Args&)>;
static hx::Val fnVal(HxFn f) {
    return hx::native([f](hx::Interp&, hx::Args& a) { return f(a); });
}
// clase con solo funciones fijas y constantes
static std::shared_ptr<HxClass> tableClass(Script* s, const std::string& name, std::map<std::string, hx::Val> t) {
    auto c = std::make_shared<HxClass>(s, name);
    c->getter = [t](const std::string& n, hx::Val& v) {
        auto it = t.find(n);
        if (it == t.end()) return false;
        v = it->second;
        return true;
    };
    return c;
}

static double argD(const hx::Args& a, size_t i, double def = 0) { return i < a.size() && a[i].t != hx::Val::NUL ? a[i].toNum() : def; }
static double frand() { return (double)rand() / ((double)RAND_MAX + 1); }

static std::string saveName(const std::string& n) { return "hscript/" + n; }

static hx::Val makeClass(Script* s, const std::string& name) {
    using V = hx::Val;
    Play* p = s->play;
    auto api = [s](const std::string& fn) { return fnVal([s, fn](hx::Args& a) { return callApi(*s, fn, a); }); };
    if (name == "FlxSprite") {
        auto c = std::make_shared<HxClass>(s, name);
        c->ctor = [s](hx::Args& a) {
            std::string tag = "__hx" + std::to_string(++s->host->hxNext);
            callApi(*s, "makeLuaSprite", {V(tag), hx::arg(a, 2), V(argD(a, 0)), V(argD(a, 1))});
            return pathVal(s, tag);
        };
        return V(std::static_pointer_cast<hx::Obj>(c));
    }
    if (name == "FlxText") {
        auto c = std::make_shared<HxClass>(s, name);
        c->ctor = [s](hx::Args& a) {  // (x, y, ancho, texto, tamano)
            std::string tag = "__hx" + std::to_string(++s->host->hxNext);
            callApi(*s, "makeLuaText", {V(tag), a.size() > 3 ? a[3] : V(""), V(argD(a, 2)), V(argD(a, 0)), V(argD(a, 1))});
            if (LuaObj* o = s->play->obj(tag)) {
                o->cam = CAM_GAME;
                o->scrollX = o->scrollY = 1;
                o->align = 0;
                o->size = (float)argD(a, 4, 8);
                o->border = 0;
            }
            return pathVal(s, tag);
        };
        return V(std::static_pointer_cast<hx::Obj>(c));
    }
    if (name == "FlxTimer") {
        auto c = std::make_shared<HxClass>(s, name);
        c->ctor = [s](hx::Args&) { return V(std::static_pointer_cast<hx::Obj>(std::make_shared<HxTimer>(s))); };
        return V(std::static_pointer_cast<hx::Obj>(c));
    }
    std::shared_ptr<HxClass> c;
    if (name == "FlxTween") {
        c = tableClass(s, name, {
            {"tween", fnVal([s](hx::Args& a) { return hxTweenCall(s, "tween", a); })},
            {"num", fnVal([s](hx::Args& a) { return hxTweenCall(s, "num", a); })},
            {"color", fnVal([s](hx::Args& a) { return hxTweenCall(s, "color", a); })},
            {"cancelTweensOf", fnVal([p](hx::Args& a) {
                if (auto* o = dynamic_cast<PathObj*>(hx::arg(a, 0).o.get())) {
                    std::string path = o->path;
                    p->tweens.erase(std::remove_if(p->tweens.begin(), p->tweens.end(), [&](const Tween& t) {
                        return t.obj == path || t.obj.rfind(path + ".", 0) == 0;
                    }), p->tweens.end());
                }
                return V();
            })}});
    } else if (name == "FlxEase" || name == "FlxAxes" || name == "FlxTextAlign" || name == "BlendMode") {
        // los valores son sus propios nombres
        c = std::make_shared<HxClass>(s, name);
        c->getter = [](const std::string& n, V& v) {
            std::string l = n;
            for (auto& ch : l) ch = (char)tolower((unsigned char)ch);
            v = V(l);
            return true;
        };
    } else if (name == "FlxTextBorderStyle") {
        c = tableClass(s, name, {{"NONE", V(0)}, {"SHADOW", V(1)}, {"OUTLINE", V(2)}, {"OUTLINE_FAST", V(2)}});
    } else if (name == "FlxColor") {
        std::map<std::string, V> t;
        const std::pair<const char*, uint32_t> cols[] = {{"TRANSPARENT", 0x00000000}, {"WHITE", 0xFFFFFFFF}, {"BLACK", 0xFF000000},
            {"RED", 0xFFFF0000}, {"GREEN", 0xFF008000}, {"LIME", 0xFF00FF00}, {"BLUE", 0xFF0000FF}, {"YELLOW", 0xFFFFFF00},
            {"ORANGE", 0xFFFFA500}, {"PURPLE", 0xFF800080}, {"PINK", 0xFFFFC0CB}, {"MAGENTA", 0xFFFF00FF}, {"CYAN", 0xFF00FFFF},
            {"BROWN", 0xFF8B4513}, {"GRAY", 0xFF808080}};
        for (auto& col : cols) t[col.first] = V::num((double)col.second);
        auto rgb = [](double r, double g, double b, double a) {
            auto k = [](double v) { return (uint32_t)std::max(0.0, std::min(255.0, v)); };
            return V::num((double)((k(a) << 24) | (k(r) << 16) | (k(g) << 8) | k(b)));
        };
        t["fromRGB"] = fnVal([rgb](hx::Args& a) { return rgb(argD(a, 0), argD(a, 1), argD(a, 2), argD(a, 3, 255)); });
        t["fromRGBFloat"] = fnVal([rgb](hx::Args& a) { return rgb(argD(a, 0) * 255, argD(a, 1) * 255, argD(a, 2) * 255, argD(a, 3, 1) * 255); });
        t["fromString"] = fnVal([](hx::Args& a) { return V::num((double)(0xFF000000u | parseColor(hx::arg(a, 0).str()))); });
        t["interpolate"] = fnVal([](hx::Args& a) {
            uint32_t x = (uint32_t)(long long)argD(a, 0), y = (uint32_t)(long long)argD(a, 1), r = 0;
            double f = std::max(0.0, std::min(1.0, argD(a, 2, 0.5)));
            for (int sh = 0; sh < 32; sh += 8) r |= (uint32_t)(((x >> sh) & 255) * (1 - f) + ((y >> sh) & 255) * f) << sh;
            return V::num((double)r);
        });
        c = tableClass(s, name, t);
    } else if (name == "Math") {
        std::map<std::string, V> t = {{"PI", V(3.14159265358979323846)}, {"POSITIVE_INFINITY", V((double)INFINITY)},
                                      {"NEGATIVE_INFINITY", V(-(double)INFINITY)}, {"NaN", V((double)NAN)}};
        auto f1 = [&](const char* n, double (*f)(double), bool toInt) {
            t[n] = fnVal([f, toInt](hx::Args& a) { double r = f(argD(a, 0)); return toInt ? V::num(r) : V(r); });
        };
        f1("floor", [](double x) { return std::floor(x); }, true);
        f1("ceil", [](double x) { return std::ceil(x); }, true);
        f1("round", [](double x) { return std::floor(x + 0.5); }, true);
        f1("ffloor", [](double x) { return std::floor(x); }, false);
        f1("fceil", [](double x) { return std::ceil(x); }, false);
        f1("fround", [](double x) { return std::floor(x + 0.5); }, false);
        f1("abs", [](double x) { return std::fabs(x); }, true);
        f1("sin", [](double x) { return std::sin(x); }, false);
        f1("cos", [](double x) { return std::cos(x); }, false);
        f1("tan", [](double x) { return std::tan(x); }, false);
        f1("asin", [](double x) { return std::asin(x); }, false);
        f1("acos", [](double x) { return std::acos(x); }, false);
        f1("atan", [](double x) { return std::atan(x); }, false);
        f1("sqrt", [](double x) { return std::sqrt(x); }, false);
        f1("exp", [](double x) { return std::exp(x); }, false);
        f1("log", [](double x) { return std::log(x); }, false);
        t["atan2"] = fnVal([](hx::Args& a) { return V(std::atan2(argD(a, 0), argD(a, 1))); });
        t["pow"] = fnVal([](hx::Args& a) { return V(std::pow(argD(a, 0), argD(a, 1))); });
        t["min"] = fnVal([](hx::Args& a) { return V::num(std::min(argD(a, 0), argD(a, 1))); });
        t["max"] = fnVal([](hx::Args& a) { return V::num(std::max(argD(a, 0), argD(a, 1))); });
        t["random"] = fnVal([](hx::Args&) { return V(frand()); });
        t["isNaN"] = fnVal([](hx::Args& a) { return V(std::isnan(argD(a, 0))); });
        t["isFinite"] = fnVal([](hx::Args& a) { return V(std::isfinite(argD(a, 0))); });
        c = tableClass(s, name, t);
    } else if (name == "Std") {
        c = tableClass(s, name, {
            {"int", fnVal([](hx::Args& a) { return V::num(std::trunc(argD(a, 0))); })},
            {"string", fnVal([](hx::Args& a) { return V(hx::arg(a, 0).str()); })},
            {"random", fnVal([](hx::Args& a) { return V::num(std::floor(frand() * std::max(0.0, argD(a, 0)))); })},
            {"parseInt", fnVal([](hx::Args& a) {
                std::string t = hx::arg(a, 0).str();
                char* e = nullptr;
                bool hex = t.rfind("0x", 0) == 0;
                double r = (double)strtoll(t.c_str(), &e, hex ? 16 : 10);
                return e == t.c_str() ? V() : V::num(r);
            })},
            {"parseFloat", fnVal([](hx::Args& a) {
                std::string t = hx::arg(a, 0).str();
                char* e = nullptr;
                double r = strtod(t.c_str(), &e);
                return e == t.c_str() ? V((double)NAN) : V(r);
            })}});
    } else if (name == "StringTools") {
        c = std::make_shared<HxClass>(s, name);
        c->getter = [](const std::string& n, V& v) {
            if (n == "lpad" || n == "rpad") {
                bool left = n == "lpad";
                v = fnVal([left](hx::Args& a) {
                    std::string t = hx::arg(a, 0).str(), pad = hx::arg(a, 1).str();
                    size_t len = (size_t)std::max(0.0, std::min(10000.0, argD(a, 2)));
                    while (!pad.empty() && t.size() < len) t = left ? pad + t : t + pad;
                    return V(t);
                });
                return true;
            }
            if (n == "hex") {
                v = fnVal([](hx::Args& a) {
                    char b[32];
                    snprintf(b, sizeof b, "%0*llX", (int)std::max(0.0, std::min(16.0, argD(a, 1))), (unsigned long long)(long long)argD(a, 0));
                    return V(std::string(b));
                });
                return true;
            }
            std::string m = n;
            v = hx::native([m](hx::Interp& in, hx::Args& a) {
                if (a.empty() || a[0].t != V::STR) throw hx::Error{"StringTools." + m + " necesita un texto"};
                hx::Args rest(a.begin() + 1, a.end());
                return in.call(hx::stringField(a[0].s, m), rest);
            });
            return true;
        };
    } else if (name == "FlxMath") {
        c = tableClass(s, name, {
            {"lerp", fnVal([](hx::Args& a) { return V(argD(a, 0) + (argD(a, 1) - argD(a, 0)) * argD(a, 2)); })},
            {"bound", fnVal([](hx::Args& a) {
                double v = argD(a, 0);
                if (a.size() > 1 && a[1].t != V::NUL) v = std::max(v, a[1].toNum());
                if (a.size() > 2 && a[2].t != V::NUL) v = std::min(v, a[2].toNum());
                return V(v);
            })},
            {"roundDecimal", fnVal([](hx::Args& a) {
                double k = std::pow(10, std::max(0.0, std::min(10.0, argD(a, 1))));
                return V(std::floor(argD(a, 0) * k + 0.5) / k);
            })},
            {"remapToRange", fnVal([](hx::Args& a) {
                double d = argD(a, 2) - argD(a, 1);
                return V(d == 0 ? argD(a, 3) : argD(a, 3) + (argD(a, 0) - argD(a, 1)) / d * (argD(a, 4) - argD(a, 3)));
            })},
            {"fastSin", fnVal([](hx::Args& a) { return V(std::sin(argD(a, 0))); })},
            {"fastCos", fnVal([](hx::Args& a) { return V(std::cos(argD(a, 0))); })}});
    } else if (name == "Paths") {
        // las rutas son nombres: las funciones de la API ya buscan el archivo
        c = std::make_shared<HxClass>(s, name);
        c->getter = [s](const std::string& n, V& v) {
            static const std::set<std::string> same = {"image", "sound", "music", "font", "getSparrowAtlas", "getPackerAtlas",
                "getAtlas", "video", "mods", "modsImages", "inst", "voices", "soundRandom", "formatToSongPath"};
            if (n == "getTextFromFile") v = fnVal([s](hx::Args& a) { return callApi(*s, "getTextFromFile", a); });
            else if (n == "fileExists") v = fnVal([s](hx::Args& a) { return callApi(*s, "checkFileExists", a); });
            else if (same.count(n)) v = fnVal([](hx::Args& a) { return V(hx::arg(a, 0).str()); });
            else return false;
            return true;
        };
    } else if (name == "Conductor" || name == "ClientPrefs" || name == "ClientPrefs.data" || name == "PlayState") {
        c = std::make_shared<HxClass>(s, name);
        c->getter = [s, p, name](const std::string& n, V& v) {
            if (name == "ClientPrefs" && n == "data") {
                v = makeClass(s, "ClientPrefs.data");
                return true;
            }
            if (name == "PlayState" && n == "instance") return s->hs->resolve("game", v);
            if (name == "PlayState" && n == "SONG") {
                auto m = std::make_shared<hx::Map>();
                m->anon = true;
                auto put = [&](const char* k, const V& x) { m->put(V(k), x); };
                put("song", V(p->info.title));
                put("bpm", V(p->bpmAt(0)));
                put("speed", V(p->speed));
                put("player1", V(p->info.p1));
                put("player2", V(p->info.p2));
                put("gfVersion", V(p->info.gfName));
                put("stage", V(p->info.stage));
                put("needsVoices", V(p->needsVoices));
                v = V(m);
                return true;
            }
            LVal out;
            if (!classProperty(*p, name == "ClientPrefs.data" ? "ClientPrefs" : name, n, nullptr, out)) return false;
            v = valOf(out);
            return true;
        };
    } else if (name == "CustomSubstate") {
        c = std::make_shared<HxClass>(s, name);
        c->getter = [api](const std::string& n, V& v) {
            if (n != "openCustomSubstate" && n != "closeCustomSubstate" && n != "insertToCustomSubstate") return false;
            v = api(n);
            return true;
        };
    } else if (name == "FlxG.random") {
        c = tableClass(s, name, {
            {"int", fnVal([](hx::Args& a) {
                double x = std::floor(argD(a, 0)), y = std::floor(argD(a, 1, 2147483647));
                if (y < x) std::swap(x, y);
                return V::num(x + std::floor(frand() * (y - x + 1)));
            })},
            {"float", fnVal([](hx::Args& a) { return V(argD(a, 0) + frand() * (argD(a, 1, 1) - argD(a, 0))); })},
            {"bool", fnVal([](hx::Args& a) { return V(frand() * 100 < argD(a, 0, 50)); })}});
    } else if (name == "FlxG.keys") {
        c = std::make_shared<HxClass>(s, name);
        c->getter = [s, p](const std::string& n, V& v) {
            static const std::map<std::string, bool (*)(const std::string&)> modes = {
                {"pressed", inputKeyHeld}, {"justPressed", inputKeyJustPressed}, {"justReleased", inputKeyJustReleased}};
            auto one = [p](bool (*f)(const std::string&), const std::string& k) {
                std::string key = keyName(k);
                if (key == "space") p->touchSpace = true;
                return key == "any" ? f("left") || f("down") || f("up") || f("right") || f("space") : f(key);
            };
            auto it = modes.find(n);
            if (it != modes.end()) {  // FlxG.keys.justPressed.SPACE
                auto k = std::make_shared<HxClass>(s, "FlxG.keys." + n);
                auto f = it->second;
                k->getter = [one, f](const std::string& key, V& out) {
                    out = V(one(f, key));
                    return true;
                };
                v = V(std::static_pointer_cast<hx::Obj>(k));
                return true;
            }
            for (auto& m : modes) {
                std::string any = "any" + std::string(1, (char)toupper((unsigned char)m.first[0])) + m.first.substr(1);
                if (n != any) continue;
                auto f = m.second;
                v = fnVal([one, f](hx::Args& a) {
                    if (auto* arr = dynamic_cast<hx::Array*>(hx::arg(a, 0).o.get()))
                        for (auto& k : arr->v)
                            if (one(f, k.str())) return V(true);
                    return V(false);
                });
                return true;
            }
            return false;
        };
    } else if (name == "FlxG.mouse") {
        c = std::make_shared<HxClass>(s, name);
        c->getter = [](const std::string& n, V& v) {
            if (n == "x" || n == "screenX") v = V((double)gTap.x);
            else if (n == "y" || n == "screenY") v = V((double)gTap.y);
            else if (n == "justPressed" || n == "pressed" || n == "justReleased") v = V(gTap.valid);
            else return false;
            return true;
        };
        c->setter = [](const std::string& n, const V&) { return n == "visible"; };
    } else if (name == "FlxG.sound.music") {
        c = std::make_shared<HxClass>(s, name);
        c->getter = [s, p](const std::string& n, V& v) {
            if (n == "time") v = V(p->songPos);
            else if (n == "length") v = V(p->inst ? p->inst->frames() / 44.1 : p->lastNoteEnd);
            else if (n == "volume") v = V((double)audioSongVolume());
            else if (n == "pause" || n == "resume" || n == "stop") {
                std::string fn = n == "pause" ? "pauseSound" : n == "resume" ? "resumeSound" : "stopSound";
                v = fnVal([s, fn](hx::Args&) { return callApi(*s, fn, {V("")}); });
            } else if (n == "fadeIn") v = fnVal([s](hx::Args& a) { return callApi(*s, "musicFadeIn", a); });
            else if (n == "fadeOut") v = fnVal([s](hx::Args& a) { return callApi(*s, "musicFadeOut", a); });
            else return false;
            return true;
        };
        c->setter = [](const std::string& n, const V& v) {
            if (n != "volume") return false;
            audioSongSetVolume((float)v.toNum());
            return true;
        };
    } else if (name == "FlxG.sound") {
        c = std::make_shared<HxClass>(s, name);
        c->getter = [s](const std::string& n, V& v) {
            if (n == "music") v = makeClass(s, "FlxG.sound.music");
            else if (n == "play") v = fnVal([s](hx::Args& a) {  // (nombre, volumen, loop)
                return callApi(*s, "playSound", {hx::arg(a, 0), V(argD(a, 1, 1)), V(""), V(hx::arg(a, 2).truthy())});
            });
            else if (n == "playMusic") v = fnVal([s](hx::Args& a) {
                return callApi(*s, "playMusic", {hx::arg(a, 0), V(argD(a, 1, 1)), V(a.size() > 2 ? a[2].truthy() : true)});
            });
            else return false;
            return true;
        };
    } else if (name == "FlxG.save.data") {
        c = std::make_shared<HxClass>(s, name);
        c->getter = [](const std::string& n, V& v) {
            loadSave();
            auto it = gSaveData.find(saveName(n));
            v = it == gSaveData.end() ? V() : valOf(it->second);
            return true;
        };
        c->setter = [s](const std::string& n, const V& v) {
            callApi(*s, "setDataFromSave", {V("hscript"), V(n), v});
            return true;
        };
    } else if (name == "FlxG.save") {
        c = std::make_shared<HxClass>(s, name);
        c->getter = [s](const std::string& n, V& v) {
            if (n == "data") v = makeClass(s, "FlxG.save.data");
            else if (n == "flush") v = fnVal([](hx::Args&) { flushSave(); return V(); });
            else return false;
            return true;
        };
    } else if (name == "FlxG") {
        c = std::make_shared<HxClass>(s, name);
        c->getter = [s, p](const std::string& n, V& v) {
            if (n == "width") v = V(GW);
            else if (n == "height") v = V(GH);
            else if (n == "random" || n == "keys" || n == "mouse" || n == "sound" || n == "save") v = makeClass(s, "FlxG." + n);
            else if (n == "camera") v = pathVal(s, "camGame");
            else if (n == "state") return s->hs->resolve("game", v);
            else if (n == "elapsed") v = V((double)p->lastDt);
            else return false;
            return true;
        };
    }
    if (!c) return V();
    return V(std::static_pointer_cast<hx::Obj>(c));
}

// lista de dibujo de la camara del juego, para "members.indexOf(dadGroup)"
struct HxMembers : HxObj {
    using HxObj::HxObj;
    hx::Val get(hx::Interp&, const std::string& n) override {
        Script* sc = s;
        if (n == "indexOf") return fnVal([sc](hx::Args& a) { return callApi(*sc, "getObjectOrder", {hx::arg(a, 0)}); });
        if (n == "length") return hx::Val((int)play().worldOrder.size());
        throw hx::Error{"members no tiene " + n};
    }
};

static std::string tagArg(const hx::Args& a, size_t i) {
    auto* o = dynamic_cast<PathObj*>(hx::arg(a, i).o.get());
    if (!o) throw hx::Error{"se esperaba un sprite"};
    return o->path;
}
// funciones de PlayState / del preset de Psych que no estan en la API de Lua
static bool stateFunction(Script* s, const std::string& n, hx::Val& v) {
    using V = hx::Val;
    Play* p = s->play;
    if (n == "members") {
        v = V(std::static_pointer_cast<hx::Obj>(std::make_shared<HxMembers>(s)));
    } else if (n == "add" || n == "addBehindGF" || n == "addBehindDad" || n == "addBehindBF") {
        std::string before = n == "addBehindGF" ? "~gf" : n == "addBehindDad" ? "~dad" : n == "addBehindBF" ? "~bf" : "";
        v = fnVal([s, p, before](hx::Args& a) {
            std::string tag = tagArg(a, 0);
            callApi(*s, "addLuaSprite", {V(tag), V(true)});
            LuaObj* o = p->obj(tag);
            if (o && o->cam == CAM_GAME && !before.empty()) {
                auto& list = p->worldOrder;
                list.erase(std::remove(list.begin(), list.end(), tag), list.end());
                list.insert(std::find(list.begin(), list.end(), before), tag);
            }
            return V();
        });
    } else if (n == "insert") {
        v = fnVal([s](hx::Args& a) {
            std::string tag = tagArg(a, 1);
            callApi(*s, "addLuaSprite", {V(tag), V(true)});
            return callApi(*s, "setObjectOrder", {V(tag), hx::arg(a, 0)});
        });
    } else if (n == "remove") {
        v = fnVal([s](hx::Args& a) {
            return callApi(*s, "removeLuaSprite", {V(tagArg(a, 0)), V(a.size() > 1 && a[1].truthy())});
        });
    } else if (n == "setVar") {
        v = fnVal([s](hx::Args& a) {
            if (s->host->vars.size() < 4096) s->host->vars[hx::arg(a, 0).str()] = hx::arg(a, 1);
            return hx::arg(a, 1);
        });
    } else if (n == "getVar") {
        v = fnVal([s](hx::Args& a) {
            auto it = s->host->vars.find(hx::arg(a, 0).str());
            return it == s->host->vars.end() ? V() : it->second;
        });
    } else if (n == "removeVar") {
        v = fnVal([s](hx::Args& a) { return V(s->host->vars.erase(hx::arg(a, 0).str()) > 0); });
    } else if (n == "createCallback" || n == "createGlobalCallback") {
        bool global = n == "createGlobalCallback";
        v = fnVal([s, global](hx::Args& a) {  // (nombre, funcion)
            hx::Val fn = hx::arg(a, 1);
            if (fn.t == V::OBJ && fn.o->callable()) s->host->addCallback(*s, hx::arg(a, 0).str(), fn, global);
            return V();
        });
    } else if (n == "addHaxeLibrary") {
        v = fnVal([](hx::Args&) { return V(); });
    } else if (n == "trace") {
        v = fnVal([p, s](hx::Args& a) { p->debugPrint(s->name + ": " + hx::arg(a, 0).str()); return V(); });
    } else if (n == "getLuaObject") {
        v = fnVal([s, p](hx::Args& a) { return p->obj(hx::arg(a, 0).str()) ? pathVal(s, hx::arg(a, 0).str()) : V(); });
    } else if (n == "addTextToDebug") {
        v = fnVal([p](hx::Args& a) { p->debugPrint(hx::arg(a, 0).str()); return V(); });
    } else return false;
    return true;
}

// "game": el PlayState
struct HxGame : HxObj {
    using HxObj::HxObj;
    hx::Val get(hx::Interp&, const std::string& n) override {
        hx::Val v;
        if (n == "camera") return pathVal(s, "camGame");
        if (n == "variables") {
            auto m = std::make_shared<HxClass>(s, "variables");
            Script* sc = s;
            m->getter = [sc](const std::string& k, hx::Val& out) {
                const char* fn = k == "get" ? "getVar" : k == "set" ? "setVar" : k == "remove" ? "removeVar" : nullptr;
                if (k == "exists") out = fnVal([sc](hx::Args& a) { return hx::Val(sc->host->vars.count(hx::arg(a, 0).str()) > 0); });
                else return fn && stateFunction(sc, fn, out);
                return true;
            };
            return hx::Val(std::static_pointer_cast<hx::Obj>(m));
        }
        if (stateFunction(s, n, v) || gameMember(s, n, v)) return v;
        if (play().obj(n)) return pathVal(s, n);
        if (hasApi(*s, n)) {
            Script* sc = s;
            std::string name = n;
            return fnVal([sc, name](hx::Args& a) { return callApi(*sc, name, a); });
        }
        s->report("hx:game." + n, "game." + n + " no esta soportado");
        return hx::Val();
    }
    void set(hx::Interp&, const std::string& n, const hx::Val& v) override {
        LVal lv = lvalOf(v), out;
        if (!property(play(), n, &lv, out)) s->host->vars[n] = v;
    }
};

static void initInterp(Script& s) {
    s.hs.reset(new hx::Interp());
    Script* sc = &s;
    s.hs->resolve = [sc](const std::string& n, hx::Val& v) {
        if (n == "game" || n == "this") {
            v = hx::Val(std::static_pointer_cast<hx::Obj>(std::make_shared<HxGame>(sc)));
            return true;
        }
        v = makeClass(sc, n);
        if (v.t != hx::Val::NUL) return true;
        if (stateFunction(sc, n, v) || gameMember(sc, n, v)) return true;
        // variables globales y funciones de la API de Lua
        rawGetGlobal(sc->L, n.c_str());
        int type = lua_type(sc->L, -1);
        if (type == LUA_TFUNCTION) {
            lua_pop(sc->L, 1);
            std::string name = n;
            v = fnVal([sc, name](hx::Args& a) { return callApi(*sc, name, a); });
            return true;
        }
        if (type != LUA_TNIL) v = fromLua(sc->L, -1);
        lua_pop(sc->L, 1);
        return type != LUA_TNIL;
    };
    s.hs->assign = [sc](const std::string& n, const hx::Val& v) {
        LVal cur, out, lv = lvalOf(v);
        if (!property(*sc->play, n, nullptr, cur)) return false;
        property(*sc->play, n, &lv, out);
        return true;
    };
}

// ---------------------------------------------------------------- funciones de Lua relacionadas
static const hx::Program* compile(Script& s, const std::string& code) {
    auto it = s.programs.find(code);
    if (it != s.programs.end()) return &it->second;
    if (s.programs.size() >= 256) s.programs.clear();
    try {
        return &s.programs.emplace(code, hx::parse(code)).first->second;
    } catch (const hx::Error& e) {
        s.report("hxp:" + e.msg, "runHaxeCode: " + e.what());
        return nullptr;
    }
}
LUAFN(runHaxeCode) {
    Script& s = S(L);
    std::string code = argS(L, 1), func = argS(L, 3);
    if (!s.hs) initInterp(s);
    if (lua_istable(L, 2)) {  // variables que se pasan al script
        lua_pushnil(L);
        while (lua_next(L, 2)) {
            if (lua_type(L, -2) == LUA_TSTRING) s.hs->setGlobal(lua_tostring(L, -2), fromLua(L, -1));
            lua_pop(L, 1);
        }
    }
    hx::Args args;
    for (lua_Integer i = 1; lua_istable(L, 4) && i <= (lua_Integer)lua_rawlen(L, 4) && i <= 32; i++) {
        lua_rawgeti(L, 4, i);
        args.push_back(fromLua(L, -1));
        lua_pop(L, 1);
    }
    const hx::Program* prog = compile(s, code);
    if (!prog) return 0;
    hx::Program copy = *prog;  // el codigo podria vaciar la cache
    hx::Val r = runHx(s, "runHaxeCode", [&]() {
        hx::Val v = s.hs->run(copy);
        if (!func.empty()) v = s.hs->call(s.hs->global(func), args);
        return v;
    });
    toLua(L, r);
    return 1;
}
LUAFN(runHaxeFunction) {
    Script& s = S(L);
    std::string func = argS(L, 1);
    if (!s.hs || !s.hs->has(func)) {
        s.report("hxf:" + func, "runHaxeFunction: no existe " + func);
        return 0;
    }
    hx::Args args;
    for (lua_Integer i = 1; lua_istable(L, 2) && i <= (lua_Integer)lua_rawlen(L, 2) && i <= 32; i++) {
        lua_rawgeti(L, 2, i);
        args.push_back(fromLua(L, -1));
        lua_pop(L, 1);
    }
    toLua(L, runHx(s, func, [&]() { return s.hs->call(s.hs->global(func), args); }));
    return 1;
}
static int l_hxCallback(lua_State* L) {
    Scripts* host = S(L).host;
    size_t i = (size_t)lua_tointeger(L, lua_upvalueindex(1));
    if (i >= host->callbacks.size()) return 0;
    Scripts::Callback cb = host->callbacks[i];
    if (cb.s->closed) return 0;
    hx::Args args;
    for (int k = 1; k <= lua_gettop(L) && k <= 32; k++) args.push_back(fromLua(L, k));
    toLua(L, runHx(*cb.s, cb.name, [&]() { return cb.s->hs->call(cb.fn, args); }));
    return 1;
}
