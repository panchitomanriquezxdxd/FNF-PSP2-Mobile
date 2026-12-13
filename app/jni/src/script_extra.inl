// Resto de la API de Lua de Psych Engine. Se incluye desde script.cpp (despues de script_haxe.inl).

// ---------------------------------------------------------------- camara
LUAFN(setCameraFollowPoint) { P(L).camTargetX = (float)argN(L, 1), P(L).camTargetY = (float)argN(L, 2); return 0; }
LUAFN(addCameraFollowPoint) { P(L).camTargetX += (float)argN(L, 1), P(L).camTargetY += (float)argN(L, 2); return 0; }
LUAFN(getCameraFollowX) { pushNum(L, P(L).camTargetX); return 1; }
LUAFN(getCameraFollowY) { pushNum(L, P(L).camTargetY); return 1; }
LUAFN(setCameraScroll) { P(L).scrollX = (float)argN(L, 1), P(L).scrollY = (float)argN(L, 2); return 0; }
LUAFN(addCameraScroll) { P(L).scrollX += (float)argN(L, 1), P(L).scrollY += (float)argN(L, 2); return 0; }
LUAFN(getCameraScrollX) { pushNum(L, P(L).scrollX); return 1; }
LUAFN(getCameraScrollY) { pushNum(L, P(L).scrollY); return 1; }
static int screenPos(lua_State* L, bool y) {
    std::string tag = argS(L, 1);
    int cam = camOf(argS(L, 2, "game"));
    Play& p = P(L);
    double r = 0;
    if (LuaObj* o = p.obj(tag)) {
        float scroll = y ? p.scrollY * o->scrollY : p.scrollX * o->scrollX;
        r = (y ? o->y : o->x) - (cam == CAM_GAME ? scroll : 0);
    } else if (Character* c = charOf(p, tag)) {
        r = (y ? c->ay - c->refH - p.scrollY * c->scrollFactor : c->ax - c->refW / 2 - p.scrollX * c->scrollFactor);
    }
    pushNum(L, r);
    return 1;
}
LUAFN(getScreenPositionX) { return screenPos(L, false); }
LUAFN(getScreenPositionY) { return screenPos(L, true); }

// ---------------------------------------------------------------- puntuacion
LUAFN(setRatingPercent) { P(L).ratingPct = std::max(0.0, std::min(1.0, argN(L, 1))); return 0; }
LUAFN(setRatingName) {
    P(L).ratingName = argS(L, 1);
    S(L).host->setGlobal("ratingName", P(L).ratingName);
    return 0;
}
LUAFN(setRatingFC) {
    P(L).ratingFC = argS(L, 1);
    S(L).host->setGlobal("ratingFC", P(L).ratingFC);
    return 0;
}

// ---------------------------------------------------------------- textos
LUAFN(getTextSize) { LuaObj* o = textArg(L); pushNum(L, o ? o->size : 0); return 1; }
LUAFN(getTextWidth) { LuaObj* o = textArg(L); pushNum(L, o ? (o->width > 0 ? o->width : textWidth(o->text, o->size / 16.f)) : 0); return 1; }
LUAFN(getTextFont) { lua_pushstring(L, textArg(L) ? "vcr.ttf" : ""); return 1; }

// ---------------------------------------------------------------- sonido
LUAFN(setSoundPitch) { audioSoundSetPitch(soundId(L), (float)argN(L, 2, 1)); return 0; }
LUAFN(getSoundPitch) { lua_pushnumber(L, audioSoundGetPitch(soundId(L))); return 1; }
LUAFN(musicFadeIn) { audioSongFade(argN(L, 1, 1), volArg(L, 2, 0), volArg(L, 3, 1)); return 0; }
LUAFN(musicFadeOut) { audioSongFade(argN(L, 1, 1), audioSongVolume(), volArg(L, 2, 0)); return 0; }

// ---------------------------------------------------------------- gamepad
static std::string padArg(lua_State* L, int i) { return "pad:" + lower(argS(L, i)); }
LUAFN(anyGamepadPressed) { lua_pushboolean(L, inputKeyHeld(padArg(L, 1))); return 1; }
LUAFN(anyGamepadJustPressed) { lua_pushboolean(L, inputKeyJustPressed(padArg(L, 1))); return 1; }
LUAFN(anyGamepadReleased) { lua_pushboolean(L, inputKeyJustReleased(padArg(L, 1))); return 1; }
// el primer argumento es el numero de mando: se consideran todos como uno
LUAFN(gamepadPressed) { lua_pushboolean(L, inputKeyHeld(padArg(L, 2))); return 1; }
LUAFN(gamepadJustPressed) { lua_pushboolean(L, inputKeyJustPressed(padArg(L, 2))); return 1; }
LUAFN(gamepadReleased) { lua_pushboolean(L, inputKeyJustReleased(padArg(L, 2))); return 1; }
LUAFN(gamepadAnalogX) { lua_pushnumber(L, inputPadAxis(argB(L, 2, true) ? 0 : 2)); return 1; }
LUAFN(gamepadAnalogY) { lua_pushnumber(L, inputPadAxis(argB(L, 2, true) ? 1 : 3)); return 1; }
LUAFN(mouseReleased) { lua_pushboolean(L, gTap.valid); return 1; }

// ---------------------------------------------------------------- variables compartidas
LUAFN(setVar) {
    auto& vars = S(L).host->vars;
    if (vars.size() < 4096) vars[argS(L, 1)] = fromLua(L, 2);
    lua_settop(L, 2);
    return 1;
}
LUAFN(getVar) {
    auto& vars = S(L).host->vars;
    auto it = vars.find(argS(L, 1));
    if (it == vars.end()) lua_pushnil(L);
    else toLua(L, it->second);
    return 1;
}
LUAFN(removeVar) { lua_pushboolean(L, S(L).host->vars.erase(argS(L, 1)) > 0); return 1; }

// ---------------------------------------------------------------- alias antiguos
LUAFN(getPropertyLuaSprite) {
    std::string path = argS(L, 1) + "." + argS(L, 2);
    LVal out;
    return result(L, property(P(L), path, nullptr, out), out, path);
}
LUAFN(setPropertyLuaSprite) {
    std::string path = argS(L, 1) + "." + argS(L, 2);
    LVal v = toVal(L, 3), out;
    lua_pushboolean(L, property(P(L), path, &v, out));
    return 1;
}
LUAFN(addAnimationByIndicesLoop) {
    lua_settop(L, 5);
    lua_pushboolean(L, 1);
    return l_addAnimationByIndices(L);
}

// ---------------------------------------------------------------- scripts
static std::string scriptPath(const std::string& name, const char* ext) {
    std::string n = name;
    size_t len = strlen(ext);
    if (n.size() < len || n.compare(n.size() - len, len, ext) != 0) n += ext;
    return modFind(n);
}
LUAFN(addHScript) {
    std::string path = scriptPath(argS(L, 1), ".hx");
    if (!path.empty()) S(L).host->add(path);
    else S(L).report("add:" + argS(L, 1), "script no encontrado: " + argS(L, 1));
    return 0;
}
LUAFN(removeHScript) {
    std::string n = argS(L, 1);
    if (n.size() < 3 || n.compare(n.size() - 3, 3, ".hx") != 0) n += ".hx";
    lua_pushboolean(L, S(L).host->remove(n));
    return 1;
}
LUAFN(getRunningScripts) {
    lua_newtable(L);
    int i = 1;
    for (auto& s : S(L).host->running()) {
        lua_pushstring(L, s.c_str());
        lua_rawseti(L, -2, i++);
    }
    return 1;
}
LUAFN(setOnScripts) {
    S(L).host->setGlobal(argS(L, 1), toVal(L, 2));
    S(L).host->setHx(argS(L, 1), toVal(L, 2));
    return 0;
}
LUAFN(setOnHScript) { S(L).host->setHx(argS(L, 1), toVal(L, 2)); return 0; }
static int callOn(lua_State* L, int which) {
    bool skipSelf = argB(L, 4, true);
    S(L).host->callOthers(skipSelf ? &S(L) : nullptr, argS(L, 1), tableArgs(L, 2), which);
    return 0;
}
LUAFN(callOnScripts) { return callOn(L, SCR_ALL); }
LUAFN(callOnHScript) { return callOn(L, SCR_HX); }

// ---------------------------------------------------------------- archivos (solo dentro de la carpeta de mods)
static bool safeRel(const std::string& p) {
    if (p.empty() || p.size() > 200 || p[0] == '/' || p.find(':') != std::string::npos || p.find('\\') != std::string::npos) return false;
    for (size_t a = 0; a <= p.size();) {
        size_t b = p.find('/', a);
        if (b == std::string::npos) b = p.size();
        std::string part = p.substr(a, b - a);
        if (part == ".." || part == ".") return false;
        a = b + 1;
    }
    return true;
}
// donde se escribe "ruta": mods/<ruta> si empieza por el nombre de un mod, si no dentro del mod de la cancion
static std::string writePath(Play& p, std::string rel) {
    if (rel.rfind("mods/", 0) == 0) rel.erase(0, 5);
    if (!safeRel(rel)) return "";
    // solo archivos de datos: un script no puede crear ni borrar codigo, imagenes o sonidos
    size_t dot = rel.find_last_of('.');
    std::string ext = dot == std::string::npos ? "" : lower(rel.substr(dot));
    if (ext != ".txt" && ext != ".json" && ext != ".csv" && ext != ".xml" && ext != ".cfg" && ext != ".dat" && ext != ".sav") return "";
    std::string first = lower(rel.substr(0, rel.find('/')));
    for (auto& m : modsList())
        if (lower(m.dir) == first) return modsDir() + "/" + rel;
    return (p.info.modRoot.empty() ? modsDir() : p.info.modRoot) + "/" + rel;
}
LUAFN(saveFile) {
    std::string path = writePath(P(L), argS(L, 1)), content = argS(L, 2);
    bool ok = false;
    if (path.empty() || content.size() > 256 * 1024) S(L).report("save:" + argS(L, 1), "saveFile: ruta o tamano no permitido: " + argS(L, 1));
    else if (FILE* f = fopen(path.c_str(), "wb")) {
        ok = fwrite(content.data(), 1, content.size(), f) == content.size();
        fclose(f);
    }
    lua_pushboolean(L, ok);
    return 1;
}
LUAFN(deleteFile) {
    std::string path = writePath(P(L), argS(L, 1));
    lua_pushboolean(L, !path.empty() && remove(path.c_str()) == 0);
    return 1;
}
LUAFN(directoryFileList) {
    std::string rel = argS(L, 1);
    if (rel.rfind("mods/", 0) == 0) rel.erase(0, 5);
    while (!rel.empty() && rel.back() == '/') rel.pop_back();
    std::string dir;
    if (rel.empty() || rel == "mods") dir = modsDir();
    else if (safeRel(rel)) {
        dir = findCI(modsDir(), rel);
        if (dir.empty()) dir = modFind(rel);
    }
    lua_newtable(L);
    if (DIR* d = dir.empty() ? nullptr : opendir(dir.c_str())) {
        std::vector<std::string> names;
        while (dirent* e = readdir(d))
            if (e->d_name[0] != '.' && names.size() < 4096) names.push_back(e->d_name);
        closedir(d);
        std::sort(names.begin(), names.end());
        for (size_t i = 0; i < names.size(); i++) {
            lua_pushstring(L, names[i].c_str());
            lua_rawseti(L, -2, (lua_Integer)i + 1);
        }
    }
    return 1;
}
LUAFN(getModSetting) {
    std::string key = argS(L, 1), mod = lower(argS(L, 2)), root = P(L).info.modRoot;
    if (!mod.empty())
        for (auto& m : modsList())
            if (lower(m.dir) == mod) root = m.root;
    std::string path = root.empty() ? "" : findCI(root, "data/settings.json");
    std::vector<uint8_t> d;
    if (!path.empty()) d = readFile(path);
    nlohmann::json j = nlohmann::json::parse(d.begin(), d.end(), nullptr, false, true);
    if (j.is_array())
        for (auto& it : j) {
            if (!it.is_object() || !it.contains("save") || !it["save"].is_string() || it["save"].get<std::string>() != key) continue;
            const nlohmann::json v = it.contains("value") ? it["value"] : nlohmann::json();
            if (v.is_boolean()) lua_pushboolean(L, v.get<bool>());
            else if (v.is_number()) pushNum(L, v.get<double>());
            else if (v.is_string()) lua_pushstring(L, v.get<std::string>().c_str());
            else lua_pushnil(L);
            return 1;
        }
    lua_pushnil(L);
    return 1;
}

// ---------------------------------------------------------------- cancion, video, dialogo, subestados
LUAFN(loadSong) {
    Play& p = P(L);
    p.wantSong = argS(L, 1);
    if (p.wantSong.empty()) p.wantSong = p.info.slug;
    int d = (int)argN(L, 2, -1);
    p.wantDiff = d == 0 ? "easy" : d == 1 ? "normal" : d == 2 ? "hard" : p.diff;
    return 0;
}
// no hay reproductor de video: se sigue como si hubiera terminado
LUAFN(startVideo) {
    S(L).report("video", "startVideo: este motor no reproduce video, se salta");
    P(L).pendingResume = true;
    if (!P(L).countdownStarted) P(L).countdownHeld = true;
    lua_pushboolean(L, 0);
    return 1;
}
LUAFN(startDialogue) {
    std::string file = argS(L, 1);
    bool ok = P(L).startDialogue(file);
    if (!ok) {
        S(L).report("dlg:" + file, "dialogo no encontrado o vacio: " + file);
        P(L).pendingResume = true;
        if (!P(L).countdownStarted) P(L).countdownHeld = true;
    }
    lua_pushboolean(L, ok);
    return 1;
}
LUAFN(openCustomSubstate) {
    P(L).openSubstate(argS(L, 1), argB(L, 2));
    return 0;
}
LUAFN(closeCustomSubstate) {
    lua_pushboolean(L, P(L).closeSubstate());
    return 1;
}
LUAFN(insertToCustomSubstate) {
    Play& p = P(L);
    std::string tag = argS(L, 1);
    LuaObj* o = p.substate.empty() ? nullptr : p.obj(tag);
    if (o) {
        for (auto* v : {&p.worldOrder, &p.hudOrder, &p.otherOrder}) v->erase(std::remove(v->begin(), v->end(), tag), v->end());
        o->cam = CAM_OTHER;
        o->added = true;
        int pos = (int)argN(L, 2, -1);
        if (pos < 0 || pos > (int)p.substateObjs.size()) pos = (int)p.substateObjs.size();
        p.substateObjs.erase(std::remove(p.substateObjs.begin(), p.substateObjs.end(), tag), p.substateObjs.end());
        p.substateObjs.insert(p.substateObjs.begin() + std::min<size_t>(pos, p.substateObjs.size()), tag);
    }
    lua_pushboolean(L, o != nullptr);
    return 1;
}
LUAFN(loadMultipleFrames) {
    LuaObj* o = P(L).obj(argS(L, 1));
    if (!o || !lua_istable(L, 2)) return 0;
    std::unique_ptr<Atlas> all(new Atlas());
    for (lua_Integer i = 1; i <= (lua_Integer)lua_rawlen(L, 2) && i <= 16; i++) {
        lua_rawgeti(L, 2, i);
        std::string img = argS(L, -1);
        lua_pop(L, 1);
        std::string png = findImage(img, ".png"), xml = findImage(img, ".xml");
        Atlas a;
        if (png.empty() || xml.empty() || !a.load(xml, png, 1)) {
            S(L).report("img:" + img, "atlas no encontrado: images/" + img);
            continue;
        }
        for (Frame f : a.frames) {
            f.page += (int)all->pages.size();
            all->frames.push_back(f);
        }
        all->pages.insert(all->pages.end(), a.pages.begin(), a.pages.end());
    }
    if (all->frames.empty()) return 0;
    o->anims.clear();
    o->cur.clear();
    o->graphic = false;
    o->atlas = std::move(all);
    return 0;
}

// ---------------------------------------------------------------- grupos
LUAFN(addToGroup) {
    std::string tag = argS(L, 2);
    if (LuaObj* o = P(L).obj(tag)) addToCamera(P(L), tag, *o, true);
    return 0;
}
LUAFN(removeFromGroup) {
    std::string g = argS(L, 1);
    int i = (int)argN(L, 2, -1);
    Play& p = P(L);
    if ((g == "notes" || g == "unspawnNotes") && i >= 0 && i < (int)p.notes.size()) {
        Note& n = p.notes[i];
        n.done = n.hit = true;
        n.holding = false;
    }
    return 0;
}

// ---------------------------------------------------------------- reflexion (createInstance, callMethod...)
static const char* INSTANCE_ARG = "##PSYCHLUA_INSTANCE##";
static std::string shortClass(const std::string& c) { return c.substr(c.find_last_of('.') + 1); }
static hx::Interp& reflectInterp(Script& s) {
    if (!s.hs) initInterp(s);
    return *s.hs;
}
static hx::Val walk(Script& s, hx::Val cur, const std::string& path, size_t from) {
    while (from <= path.size() && !path.empty()) {
        size_t dot = path.find('.', from);
        if (dot == std::string::npos) dot = path.size();
        std::string part = path.substr(from, dot - from);
        if (cur.t != hx::Val::OBJ) throw hx::Error{"no existe: " + path};
        cur = cur.o->get(*s.hs, part);
        from = dot + 1;
    }
    return cur;
}
static hx::Val instanceValue(Script& s, hx::Val v) {
    if (v.t != hx::Val::STR || v.s->rfind(INSTANCE_ARG, 0) != 0) return v;
    std::string rest = v.s->substr(strlen(INSTANCE_ARG) + 2);
    size_t cls = rest.find("::");
    std::string path = rest.substr(0, cls), first = path.substr(0, path.find('.'));
    hx::Val root;
    if (cls != std::string::npos) return walk(s, makeClass(&s, shortClass(rest.substr(cls + 2))), path, 0);
    if (s.play->obj(first)) root = pathVal(&s, first);
    else if (!gameMember(&s, first, root)) throw hx::Error{"no existe: " + first};
    return first.size() == path.size() ? root : walk(s, root, path, first.size() + 1);
}
static hx::Args reflectArgs(lua_State* L, int i) {
    hx::Args a;
    for (lua_Integer k = 1; lua_istable(L, i) && k <= (lua_Integer)lua_rawlen(L, i) && k <= 32; k++) {
        lua_rawgeti(L, i, k);
        a.push_back(instanceValue(S(L), fromLua(L, -1)));
        lua_pop(L, 1);
    }
    return a;
}
static int callReflected(lua_State* L, const std::string& cls, const std::string& path, int argsAt) {
    Script& s = S(L);
    reflectInterp(s);
    hx::Val r = runHx(s, "callMethod", [&]() {
        hx::Val target;
        std::string first = path.substr(0, path.find('.'));
        if (!cls.empty()) {
            target = walk(s, makeClass(&s, shortClass(cls)), path, 0);
        } else {
            if (s.play->obj(first)) target = pathVal(&s, first);
            else if (!gameMember(&s, first, target) && !stateFunction(&s, first, target)) {
                if (first.size() == path.size() && hasApi(s, first)) return callApi(s, first, reflectArgs(L, argsAt));
                throw hx::Error{"no existe: " + first};
            }
            if (first.size() < path.size()) target = walk(s, target, path, first.size() + 1);
        }
        return s.hs->call(target, reflectArgs(L, argsAt));
    });
    toLua(L, r);
    return 1;
}
LUAFN(callMethod) { return callReflected(L, "", argS(L, 1), 2); }
LUAFN(callMethodFromClass) { return callReflected(L, argS(L, 1), argS(L, 2), 3); }
LUAFN(instanceArg) {
    std::string r = std::string(INSTANCE_ARG) + "::" + argS(L, 1);
    if (!lua_isnoneornil(L, 2)) r += "::" + argS(L, 2);
    lua_pushstring(L, r.c_str());
    return 1;
}
LUAFN(createInstance) {
    Script& s = S(L);
    std::string tag = argS(L, 1), cls = shortClass(argS(L, 2));
    tag.erase(std::remove(tag.begin(), tag.end(), '.'), tag.end());
    reflectInterp(s);
    bool ok = false;
    if (!tag.empty() && !s.play->obj(tag)) {
        hx::Val r = runHx(s, "createInstance", [&]() {
            hx::Val c = makeClass(&s, cls);
            if ((cls != "FlxSprite" && cls != "FlxText") || c.t != hx::Val::OBJ) throw hx::Error{"createInstance: clase no soportada " + cls};
            hx::Args a = reflectArgs(L, 3);
            return c.o->construct(*s.hs, a);
        });
        if (auto* made = dynamic_cast<PathObj*>(r.o.get())) {
            auto node = s.play->objs.extract(made->path);
            if (!node.empty()) {
                node.key() = tag;
                s.play->objs.insert(std::move(node));
                ok = true;
            }
        }
    }
    lua_pushboolean(L, ok);
    return 1;
}
LUAFN(addInstance) {
    std::string tag = argS(L, 1);
    if (LuaObj* o = P(L).obj(tag)) addToCamera(P(L), tag, *o, argB(L, 2));
    return 0;
}

// ---------------------------------------------------------------- lo que este motor no puede hacer
static void noShaders(lua_State* L) { S(L).report("shader", "los shaders no estan disponibles en este motor"); }
LUAFN(shaderFalse) { noShaders(L); lua_pushboolean(L, 0); return 1; }
LUAFN(shaderZero) { noShaders(L); lua_pushinteger(L, 0); return 1; }
LUAFN(shaderTable) { noShaders(L); lua_newtable(L); return 1; }
