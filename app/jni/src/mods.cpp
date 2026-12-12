#include "mods.h"

#include <SDL.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/types.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>

#include "third_party/json.hpp"
#include "third_party/stb_image.h"

#ifdef __ANDROID__
#include <jni.h>
#endif

using nlohmann::json;

static std::string gModsDir;
static std::vector<ModInfo> gMods;

static std::string lowerS(std::string s) {
    for (auto& c : s) c = (char)tolower((unsigned char)c);
    return s;
}
static bool isDir(const std::string& p) {
    struct stat st;
    return stat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}
static bool isFile(const std::string& p) {
    struct stat st;
    return stat(p.c_str(), &st) == 0 && S_ISREG(st.st_mode);
}
static std::vector<std::string> listDir(const std::string& p) {
    std::vector<std::string> v;
    DIR* d = opendir(p.c_str());
    if (!d) return v;
    while (dirent* e = readdir(d)) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        v.push_back(e->d_name);
    }
    closedir(d);
    std::sort(v.begin(), v.end());
    return v;
}
static void mkdirs(const std::string& path) {
    for (size_t i = 1; i <= path.size(); i++)
        if (i == path.size() || path[i] == '/') mkdir(path.substr(0, i).c_str(), 0755);
}
static std::vector<uint8_t> slurp(const std::string& p) {
    std::vector<uint8_t> v;
    FILE* f = fopen(p.c_str(), "rb");
    if (!f) return v;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n > 0) {
        v.resize((size_t)n);
        size_t got = fread(v.data(), 1, (size_t)n, f);
        v.resize(got);
    }
    fclose(f);
    return v;
}

std::string findCI(const std::string& root, const std::string& rel) {
    std::string cur = root;
    size_t pos = 0;
    while (pos <= rel.size()) {
        size_t e = rel.find('/', pos);
        if (e == std::string::npos) e = rel.size();
        std::string comp = rel.substr(pos, e - pos);
        pos = e + 1;
        if (comp.empty() || comp == ".") continue;
        if (comp == "..") return "";
        std::string exact = cur + "/" + comp;
        struct stat st;
        if (stat(exact.c_str(), &st) == 0) {
            cur = exact;
            continue;
        }
        std::string lc = lowerS(comp), found;
        for (auto& n : listDir(cur))
            if (lowerS(n) == lc) { found = n; break; }
        if (found.empty()) return "";
        cur += "/" + found;
    }
    return cur;
}

static std::string gCurrentRoot;
void modSetCurrent(const std::string& root) { gCurrentRoot = root; }
const std::string& modCurrent() { return gCurrentRoot; }

std::vector<std::string> modListFiles(const std::string& dir, const std::string& suffix) {
    std::vector<std::string> v;
    for (auto& n : listDir(dir))
        if (n.size() >= suffix.size() && lowerS(n.substr(n.size() - suffix.size())) == suffix) v.push_back(dir + "/" + n);
    return v;
}

std::string modFind(const std::string& rel) {
    if (!gCurrentRoot.empty()) {
        std::string p = findCI(gCurrentRoot, rel);
        if (!p.empty()) return p;
    }
    for (auto& m : gMods) {
        if (!m.enabled) continue;
        std::string p = findCI(m.root, rel);
        if (!p.empty()) return p;
    }
    return "";
}

// ---------------------------------------------------------------- zip
static uint32_t rd32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24); }
static uint32_t rd16(const uint8_t* p) { return p[0] | (p[1] << 8); }

static bool safeName(const std::string& n) {
    if (n.empty() || n[0] == '/' || n.find(':') != std::string::npos) return false;
    size_t pos = 0;
    while (pos <= n.size()) {
        size_t e = n.find('/', pos);
        if (e == std::string::npos) e = n.size();
        if (n.substr(pos, e - pos) == "..") return false;
        pos = e + 1;
    }
    return true;
}

static bool extractZip(const std::string& zipPath, const std::string& outDir) {
    FILE* f = fopen(zipPath.c_str(), "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    long tail = std::min<long>(sz, 70000);
    std::vector<uint8_t> t((size_t)tail);
    fseek(f, sz - tail, SEEK_SET);
    if (fread(t.data(), 1, (size_t)tail, f) != (size_t)tail) { fclose(f); return false; }
    long eocd = -1;
    for (long i = tail - 22; i >= 0; i--)
        if (rd32(&t[i]) == 0x06054b50) { eocd = i; break; }
    if (eocd < 0) { fclose(f); return false; }
    uint32_t total = rd16(&t[eocd + 10]), cdSize = rd32(&t[eocd + 12]), cdOff = rd32(&t[eocd + 16]);
    if (cdSize > (uint32_t)sz || cdOff > (uint32_t)sz) { fclose(f); return false; }  // zip corrupto
    std::vector<uint8_t> cd(cdSize);
    fseek(f, (long)cdOff, SEEK_SET);
    if (fread(cd.data(), 1, cdSize, f) != cdSize) { fclose(f); return false; }
    size_t p = 0;
    int okCount = 0;
    mkdirs(outDir);
    for (uint32_t i = 0; i < total && p + 46 <= cd.size(); i++) {
        if (rd32(&cd[p]) != 0x02014b50) break;
        uint32_t method = rd16(&cd[p + 10]), csize = rd32(&cd[p + 20]), usize = rd32(&cd[p + 24]);
        uint32_t nlen = rd16(&cd[p + 28]), elen = rd16(&cd[p + 30]), clen = rd16(&cd[p + 32]), loff = rd32(&cd[p + 42]);
        if (p + 46 + nlen > cd.size()) break;
        std::string name((const char*)&cd[p + 46], nlen);
        p += 46 + nlen + elen + clen;
        for (auto& c : name) if (c == '\\') c = '/';
        if (name.empty() || name.back() == '/') continue;  // directorio
        if (!safeName(name) || csize == 0xFFFFFFFFu || usize == 0xFFFFFFFFu) continue;
        uint8_t lh[30];
        fseek(f, (long)loff, SEEK_SET);
        if (fread(lh, 1, 30, f) != 30 || rd32(lh) != 0x04034b50) continue;
        long dataOff = (long)loff + 30 + (long)rd16(lh + 26) + (long)rd16(lh + 28);
        if (csize > (uint32_t)sz || usize > 256u * 1024u * 1024u) continue;
        std::vector<uint8_t> comp(csize);
        fseek(f, dataOff, SEEK_SET);
        if (csize && fread(comp.data(), 1, csize, f) != csize) continue;
        std::vector<uint8_t> outData;
        if (method == 0) outData = comp;
        else if (method == 8) {
            int olen = 0;
            char* o = stbi_zlib_decode_noheader_malloc((const char*)comp.data(), (int)csize, &olen);
            if (!o) continue;
            outData.assign((uint8_t*)o, (uint8_t*)o + olen);
            free(o);
        } else continue;
        std::string dst = outDir + "/" + name;
        size_t sl = dst.rfind('/');
        if (sl != std::string::npos) mkdirs(dst.substr(0, sl));
        FILE* w = fopen(dst.c_str(), "wb");
        if (!w) continue;
        fwrite(outData.data(), 1, outData.size(), w);
        fclose(w);
        okCount++;
    }
    fclose(f);
    return okCount > 0;
}

static bool endsWithCI(const std::string& s, const std::string& suf) {
    return s.size() >= suf.size() && lowerS(s.substr(s.size() - suf.size())) == suf;
}

bool modsPending() {
    for (auto& n : listDir(gModsDir))
        if (endsWithCI(n, ".zip") && isFile(gModsDir + "/" + n)) return true;
    return false;
}

int modsImportZips() {
    int count = 0;
    for (auto& n : listDir(gModsDir)) {
        if (!endsWithCI(n, ".zip")) continue;
        std::string zp = gModsDir + "/" + n;
        if (!isFile(zp)) continue;
        std::string base = n.substr(0, n.size() - 4);
        std::string out = gModsDir + "/" + base;
        if (isDir(out)) {  // ya existia: no pisar
            rename(zp.c_str(), (zp + ".imported").c_str());
            continue;
        }
        bool extracted = false;
        try {
            extracted = extractZip(zp, out);
        } catch (const std::exception& e) {  // falta de memoria o zip raro: no cerrar el juego
            SDL_Log("Error al extraer %s: %s", zp.c_str(), e.what());
        }
        if (extracted) {
            rename(zp.c_str(), (zp + ".imported").c_str());
            count++;
        } else {
            SDL_Log("No se pudo importar %s", zp.c_str());
            rename(zp.c_str(), (zp + ".error").c_str());
        }
    }
    return count;
}

// ---------------------------------------------------------------- escaneo
static std::string disabledPath() {
    char* p = SDL_GetPrefPath("FNF", "FNFMobile");
    std::string s = p ? std::string(p) + "mods.cfg" : "mods.cfg";
    if (p) SDL_free(p);
    return s;
}

static bool hasModDirs(const std::string& r) {
    for (const char* d : {"songs", "data", "characters", "images", "weeks", "stages", "scripts", "custom_events",
                          "custom_notetypes", "sounds"})
        if (!findCI(r, d).empty()) return true;
    return false;
}

void modsRescan() {
    std::set<std::string> disabled;
    {
        std::vector<uint8_t> d = slurp(disabledPath());
        std::string s(d.begin(), d.end()), line;
        size_t pos = 0;
        while (pos < s.size()) {
            size_t e = s.find('\n', pos);
            if (e == std::string::npos) e = s.size();
            line = s.substr(pos, e - pos);
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (!line.empty()) disabled.insert(line);
            pos = e + 1;
        }
    }
    gMods.clear();
    for (auto& n : listDir(gModsDir)) {
        std::string p = gModsDir + "/" + n;
        if (!isDir(p) || lowerS(n) == "scripts") continue;  // mods/scripts = scripts globales sueltos
        ModInfo m;
        m.dir = n;
        m.root = p;
        if (!hasModDirs(p)) {  // zip con una carpeta raiz: usarla
            std::vector<std::string> subs;
            for (auto& s : listDir(p))
                if (isDir(p + "/" + s)) subs.push_back(s);
            if (subs.size() == 1 && hasModDirs(p + "/" + subs[0])) m.root = p + "/" + subs[0];
            else if (!isFile(p + "/pack.json")) continue;
        }
        m.name = n;
        std::string pj = findCI(m.root, "pack.json");
        if (!pj.empty()) {
            std::vector<uint8_t> d = slurp(pj);
            json j = json::parse(d.begin(), d.end(), nullptr, false);
            if (j.is_object() && j.contains("name") && j["name"].is_string()) m.name = j["name"].get<std::string>();
            if (j.is_object() && j.contains("runsGlobally") && j["runsGlobally"].is_boolean())
                m.global = j["runsGlobally"].get<bool>();
        }
        m.enabled = disabled.count(n) == 0;
        gMods.push_back(m);
    }
}

void modsSaveEnabled() {
    FILE* f = fopen(disabledPath().c_str(), "w");
    if (!f) return;
    for (auto& m : gMods)
        if (!m.enabled) fprintf(f, "%s\n", m.dir.c_str());
    fclose(f);
}

static std::string slugOf(const std::string& name) {
    std::string s = lowerS(name);
    for (auto& c : s) if (c == ' ') c = '-';
    return s;
}
static std::string prettify(const std::string& s) {
    std::string r = s;
    bool up = true;
    for (auto& c : r) {
        if (c == '-' || c == '_') c = ' ';
        if (up && isalpha((unsigned char)c)) c = (char)toupper((unsigned char)c);
        up = (c == ' ');
    }
    return r;
}

static std::string findChart(const std::string& root, const std::string& dirName, const std::string& diff) {
    std::vector<std::string> cands;
    std::string sl = lowerS(dirName);
    if (diff == "normal") cands = {sl + ".json", sl + "-normal.json", "normal.json"};
    else cands = {sl + "-" + diff + ".json", diff + ".json"};
    for (const char* base : {"data", "songs"}) {
        std::string d = findCI(root, std::string(base) + "/" + dirName);
        if (d.empty() || !isDir(d)) continue;
        for (auto& c : cands) {
            std::string p = findCI(d, c);
            if (!p.empty() && isFile(p)) return p;
        }
    }
    return "";
}

std::vector<ModSong> modsSongs() {
    std::vector<ModSong> out;
    for (auto& m : gMods) {
        if (!m.enabled) continue;
        std::map<std::string, std::pair<std::string, std::string>> meta;  // slug -> titulo, icono
        std::string wd = findCI(m.root, "weeks");
        if (!wd.empty())
            for (auto& n : listDir(wd)) {
                if (!endsWithCI(n, ".json")) continue;
                std::vector<uint8_t> d = slurp(wd + "/" + n);
                json j = json::parse(d.begin(), d.end(), nullptr, false);
                if (!j.is_object() || !j.contains("songs") || !j["songs"].is_array()) continue;
                for (auto& s : j["songs"])
                    if (s.is_array() && !s.empty() && s[0].is_string())
                        meta[slugOf(s[0].get<std::string>())] = {s[0].get<std::string>(),
                                                                  s.size() > 1 && s[1].is_string() ? s[1].get<std::string>() : ""};
            }
        std::string sd = findCI(m.root, "songs");
        int cnt = 0;
        if (!sd.empty())
            for (auto& dn : listDir(sd)) {
                std::string dp = sd + "/" + dn;
                if (!isDir(dp)) continue;
                ModSong ms;
                ms.modName = m.name;
                ms.root = m.root;
                ms.slug = dn;
                ms.inst = findCI(dp, "Inst.ogg");
                if (ms.inst.empty()) continue;
                ms.voices = findCI(dp, "Voices.ogg");
                if (ms.voices.empty()) ms.voices = findCI(dp, "Voices-Player.ogg");
                for (const char* d : {"easy", "normal", "hard"}) {
                    std::string c = findChart(m.root, dn, d);
                    if (!c.empty()) ms.charts[d] = c;
                }
                if (ms.charts.empty()) continue;
                auto it = meta.find(slugOf(dn));
                ms.title = it != meta.end() ? it->second.first : prettify(dn);
                ms.icon = it != meta.end() ? it->second.second : "";
                out.push_back(ms);
                cnt++;
            }
        m.songCount = cnt;
    }
    return out;
}

// ---------------------------------------------------------------- init
const std::string& modsDir() { return gModsDir; }
std::vector<ModInfo>& modsList() { return gMods; }

void modsInit() {
#ifdef __ANDROID__
    const char* base = SDL_AndroidGetExternalStoragePath();
    if (!base) base = SDL_AndroidGetInternalStoragePath();
    gModsDir = std::string(base ? base : ".") + "/mods";
#else
    const char* env = getenv("FNF_MODS_DIR");
    gModsDir = env ? env : "mods";
#endif
    mkdirs(gModsDir);
    std::string readme = gModsDir + "/LEEME.txt";
    if (!isFile(readme)) {
        FILE* f = fopen(readme.c_str(), "w");
        if (f) {
            fputs("Pon aqui carpetas de mods (formato Psych Engine) o archivos .zip.\n"
                  "Los .zip se importan solos al abrir la pantalla MODS del juego.\n"
                  "Estructura: <Mod>/songs/<cancion>/Inst.ogg y Voices.ogg, <Mod>/data/<cancion>/<cancion>.json,\n"
                  "<Mod>/characters/*.json, <Mod>/images/... (solo audio .ogg).\n", f);
            fclose(f);
        }
    }
    modsImportZips();
    modsRescan();
}

bool modsOpenPicker() {
#ifdef __ANDROID__
    JNIEnv* env = (JNIEnv*)SDL_AndroidGetJNIEnv();
    jobject act = (jobject)SDL_AndroidGetActivity();
    if (!env || !act) return false;
    jclass c = env->GetObjectClass(act);
    jmethodID m = env->GetMethodID(c, "openModPicker", "()V");
    bool ok = false;
    if (m) {
        env->CallVoidMethod(act, m);
        ok = true;
    }
    if (env->ExceptionCheck()) env->ExceptionClear();
    env->DeleteLocalRef(c);
    env->DeleteLocalRef(act);
    return ok;
#else
    return false;
#endif
}
