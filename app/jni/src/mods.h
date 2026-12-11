// Soporte de mods (estructura compatible con Psych Engine):
//   <mods>/<Mod>/songs/<cancion>/{Inst.ogg,Voices.ogg}
//   <mods>/<Mod>/data/<cancion>/<cancion>[-easy|-hard].json   (o songs/<cancion>/*.json)
//   <mods>/<Mod>/characters/<nombre>.json  +  images/characters/<atlas>.png/.xml
//   <mods>/<Mod>/images/icons/icon-<nombre>.png
//   <mods>/<Mod>/weeks/*.json (opcional: titulos), pack.json (opcional: {"name": "..."}), stages/<n>.json (opcional)
#pragma once
#include <map>
#include <string>
#include <vector>

struct ModInfo {
    std::string dir;   // nombre de la carpeta
    std::string name;  // nombre visible
    std::string root;  // ruta absoluta de la raiz real del mod
    bool enabled = true;
    int songCount = 0;
};
struct ModSong {
    std::string modName, slug, title, icon;
    std::map<std::string, std::string> charts;  // easy/normal/hard -> ruta absoluta
    std::string inst, voices;
};

void modsInit();                 // crea la carpeta, importa zips y escanea
int modsImportZips();            // devuelve cuantos zips importo
void modsRescan();
const std::string& modsDir();
std::vector<ModInfo>& modsList();
void modsSaveEnabled();
std::vector<ModSong> modsSongs();            // canciones de los mods activos
std::string modFind(const std::string& rel); // busca en mods activos sin distinguir mayusculas; "" si no esta
std::string findCI(const std::string& root, const std::string& rel);
bool modsOpenPicker();           // Android: abre el selector de archivos para importar .zip
bool modsPending();              // hay .zip nuevos en la carpeta de mods
