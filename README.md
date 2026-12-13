# FNF Mobile (Android) - port de FNF-Mobile-PSP-2

Antes Funcionaba con `FNF_PS2.ISO` (ejecutable MIPS de PS2 compilado, sin codigo fuente), asi que
no se puede recompilar para ARM. Este proyecto es un **motor nuevo en C++/SDL2** que lee los assets del
ISO (sprites, atlas Sparrow, charts JSON, OGG) y corre en Android **armeabi-v7a** y **arm64-v8a**.

## Controles
| Accion | Tactil | Teclado (por defecto) | Mando |
|---|---|---|---|
| Notas | 4 columnas inferiores | D F J K y flechas | Cruceta, X A Y B, LB LT RT RB, sticks |
| Pausa | Boton arriba a la derecha | Esc / Enter | START |
| Menus | Tocar | Flechas o WASD, Enter, Esc | Cruceta o stick, A, B |
| Opciones / Mods | Botones | O / M | Y / X |
| Reiniciar | Menu de pausa | R | Menu de pausa |

- Las teclas y botones de las notas se cambian en **OPCIONES -> CONTROLES**.
- Al usar teclado o mando se ocultan los botones tactiles; vuelven al tocar la pantalla.
- Si el mando se desconecta en plena cancion, el juego se pone en pausa.
- El gesto "atras" de Android pausa la partida o vuelve al menu anterior.
- Opciones: offset de audio (si las notas llegan antes que la musica, sube el valor), downscroll, ghost tap.

## Compilar los APK
**Opcion A - GitHub Actions (sin instalar nada):** sube esta carpeta a tu repo (junto al ISO) y mira la pestana
Actions -> "Build APK" -> artefacto `FNF-Mobile-APKs` (un APK por ABI + universal).

**Opcion B - Android Studio / linea de comandos:**
```
tools/fetch_sdl.sh          # descarga SDL2 en app/jni/SDL
./gradlew assembleRelease   # requiere Android SDK + NDK (r26) y JDK 17
```
APKs en `app/build/outputs/apk/release/`: `app-armeabi-v7a-release.apk`, `app-arm64-v8a-release.apk`, `app-universal-release.apk`.
Firman con la keystore de debug (`~/.android/debug.keystore`); cambiala en `app/build.gradle` para publicar.

## Mods
Los mods usan una estructura compatible con **Psych Engine**. Se instalan de 3 maneras:
1. En el juego: **MODS -> IMPORTAR ZIP** (selector de archivos de Android; elige uno o varios `.zip`).
2. Copiando la carpeta o el `.zip` a la carpeta de mods (la ruta se muestra en la pantalla MODS; en Android es
   `Android/data/com.fnfmobile.game/files/mods/`). Los `.zip` se importan solos al abrir MODS o con RECARGAR.
3. En PC (pruebas): carpeta `mods/` junto al ejecutable, o la ruta de la variable `FNF_MODS_DIR`.

En la pantalla MODS puedes activar/desactivar cada mod; sus canciones aparecen al final de la lista del modo libre.

```
<Mod>/songs/<cancion>/Inst.ogg, Voices.ogg
<Mod>/data/<cancion>/<cancion>.json (normal), <cancion>-easy.json, <cancion>-hard.json   (tambien vale songs/<cancion>/*.json)
<Mod>/characters/<nombre>.json            (formato Psych)  + images/<image del json>.png y .xml (atlas Sparrow)
<Mod>/images/icons/icon-<nombre>.png      (2 iconos lado a lado: normal | perdiendo)
<Mod>/weeks/*.json                        (opcional, solo para el titulo de las canciones)
<Mod>/pack.json                           (opcional: {"name": "Nombre visible"})
<Mod>/stages/<nombre>.json                (opcional, formato propio, ver abajo)
```
El chart indica `player1`, `player2`, `gfVersion` y `stage`. Si un personaje falta o no carga, se usa bf/dad/gf del juego base.
No importa si las carpetas/archivos van en mayusculas o minusculas.

Stage propio (`stages/<nombre>.json`; rutas relativas a `images/`, posiciones = pies centrados en 1280x720):
```
{"layers": ["stage/fondo", "stage/mesa"], "fg": "stage/frente",
 "bf": [1000, 650], "opponent": [260, 650], "girlfriend": [640, 600], "hide_girlfriend": false}
```
Si el stage no existe se usa uno del juego base (`spooky`, `rooftop`, `carlos` o el teatro por defecto).

**Scripts Lua, HScript (Haxe) y eventos del chart**: ver [LUA.md](LUA.md).

**Limitaciones**: solo audio `.ogg` (no mp3/wav); no hay shaders ni video; los personajes deben usar atlas Sparrow (`.xml`),
no Adobe Animate (`Animation.json`); la API de Psych Engine no está completa (cobertura en LUA.md).

## Assets
`app/src/main/assets` se extrajo con `tools/extract_iso.py FNF_PS2.ISO app/src/main/assets` (sin el ELF).

## Prueba en PC
SDL2 + los fuentes de `app/jni/src` (ver main.cpp): `--auto --song bopeebo` simula un jugador perfecto;
`--headless --shotdir dir --shots 100,600` guarda capturas.
