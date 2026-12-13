# Scripts para mods: Lua y HScript (API de Psych Engine)

El motor incluye Lua 5.4 y un interprete propio de **HScript** (el Haxe que usan los mods). Funciona con
scripts `.lua`, scripts `.hx` y `runHaxeCode`. No es Psych Engine por dentro (es C++, sin HaxeFlixel), asi que
lo que depende de sus clases internas no funciona: mira la lista de limites al final.

Cuando un script usa algo que no existe, sale un aviso en pantalla (una sola vez) y el juego sigue.

## Cobertura de la API de Lua

De los 236 nombres de funcion que registra Psych Engine (commit `5c67ced`):

| Estado | Cuantas |
|---|---|
| Funcionan (algunas de forma parcial) | 204 |
| Se aceptan pero no hacen nada | 10 |
| Shaders: devuelven falso/0 y avisan | 16 |
| No soportadas: avisan | 6 |

- **No hacen nada:** `setTextFont`, `setTextItalic`, `setTextAutoSize`, `setTextHeight`, `setTimeBarColors`,
  `updateScoreText`, `updateHitboxFromGroup`, `addCharacterToList`, `addHaxeLibrary`, `startVideo` (salta el
  video y sigue la cancion).
- **No soportadas:** `makeFlxAnimateSprite`, `loadAnimateAtlas`, `addAnimationBySymbol`,
  `addAnimationBySymbolIndices`, `noteTweenDirection`, `getPixelColor`.
- **Parciales:** las propiedades (`getProperty` y compania) solo cubren las de este motor; `createInstance`
  solo crea `FlxSprite` y `FlxText`; `addToGroup`/`removeFromGroup` solo sirven para sprites y notas.

## Donde van los scripts

```
<Mod>/scripts/*.lua                  todas las canciones del mod (o todas, con "runsGlobally": true en pack.json)
<Mod>/data/<cancion>/*.lua           solo esa cancion (vale tambien para canciones del juego base)
<Mod>/songs/<cancion>/*.lua          igual que el anterior
<Mod>/stages/<stage>.lua             cuando el chart usa ese stage
<Mod>/custom_notetypes/<tipo>.lua    cuando el chart usa ese tipo de nota
<Mod>/custom_events/<evento>.lua     cuando el chart usa ese evento
mods/scripts/*.lua                   scripts sueltos, para todas las canciones
```

En todas esas carpetas valen tambien los archivos `.hx`.

Prueba rapida: comprime `ejemplos/EjemploLua` en un `.zip`, importalo desde **MODS** y juega Bopeebo.

## Callbacks

`onCreate`, `onCreatePost`, `onDestroy`, `onUpdate(elapsed)`, `onUpdatePost(elapsed)`, `onStartCountdown`,
`onCountdownStarted`, `onCountdownTick(n)`, `onSongStart`, `onEndSong`, `onBeatHit`, `onStepHit`,
`onSectionHit`, `onMoveCamera(quien)`, `onPause`, `onResume`, `onGameOver`, `onGameOverStart`,
`goodNoteHit(id, dir, tipo, sostenida)`, `opponentNoteHit(...)`, `noteMiss(...)`, `noteMissPress(dir)`,
`onGhostTap(dir)`, `onKeyPress(dir)`, `onKeyRelease(dir)`, `onEvent(nombre, v1, v2, tiempo)`,
`onEventPushed(...)`, `onSpawnNote(id, dir, tipo, sostenida, tiempo)`, `onSoundFinished(tag)`,
`onTweenCompleted(tag)`, `onTimerCompleted(tag, hechas, quedan)`, `onRecalculateRating`, `onKeyPressPre`,
`onKeyReleasePre`, `goodNoteHitPre`, `opponentNoteHitPre`, `eventEarlyTrigger(nombre, v1, v2, tiempo)`,
`preUpdateScore`, `onUpdateScore`, `onGameOverConfirm`, `onNextDialogue`, `onSkipDialogue`,
`onCustomSubstateCreate/CreatePost/Update/UpdatePost/Destroy`.

`return Function_Stop` funciona en `onStartCountdown`, `onEndSong`, `onPause` y `onGameOver`.

## Funciones

- **Propiedades:** `getProperty`, `setProperty`, `getPropertyFromGroup`, `setPropertyFromGroup`
  (`unspawnNotes`, `notes`, `playerStrums`, `opponentStrums`, `strumLineNotes`), `getPropertyFromClass`,
  `setPropertyFromClass` (parcial: ClientPrefs, PlayState, Conductor, FlxG).
- **Sprites:** `makeLuaSprite`, `makeAnimatedLuaSprite`, `makeGraphic`, `addLuaSprite`, `removeLuaSprite`,
  `addAnimationByPrefix`, `addAnimationByIndices`, `playAnim`, `addOffset`, `scaleObject`, `setGraphicSize`,
  `updateHitbox`, `setScrollFactor`, `screenCenter`, `setObjectCamera`, `setObjectOrder`, `getObjectOrder`.
- **Textos:** `makeLuaText`, `addLuaText`, `removeLuaText`, `setTextString`, `getTextString`, `setTextSize`,
  `setTextWidth`, `setTextColor`, `setTextAlignment`, `setTextBorder` (fuente del juego, solo ASCII).
- **Tweens y timers:** `doTweenX/Y/Alpha/Angle/Zoom/Color`, `noteTweenX/Y/Alpha/Angle`, `cancelTween`,
  `runTimer`, `cancelTimer`.
- **Mas tweens y efectos:** `startTween` (varias propiedades, `ease` y `onComplete`), `cameraFade`,
  `setBlendMode` (`add`, `multiply`), `loadGraphic`, `loadFrames`, `setHealthBarColors`, `objectsOverlap`.
- **Sonido con tags:** `playSound(nombre, volumen, tag, bucle)`, `playMusic` (`music/*.ogg`), `stopSound`,
  `pauseSound`, `resumeSound`, `soundFadeIn/Out/Cancel`, `set/getSoundVolume`, `set/getSoundTime`,
  `luaSoundExists`, `precacheSound`, `precacheMusic`. Todos los archivos en `.ogg`.
- **Entre scripts:** `callOnLuas`, `callScript`, `setOnLuas`, `getGlobalFromScript`, `setGlobalFromScript`,
  `isRunning`, `removeLuaScript`.
- **Camara y juego:** `cameraShake`, `cameraFlash`, `cameraSetTarget`, `triggerEvent`, `startCountdown`,
  `endSong`, `exitSong`, `restartSong`, `characterPlayAnim`, `characterDance`, salud, puntos, fallos.
- **Entrada:** `keyPressed`, `keyJustPressed`, `keyReleased`, `keyboardJustPressed`, `mouseClicked`.
- **Varios:** `playSound` (`sounds/*.ogg`), `precacheImage`, `getRandomInt/Float/Bool`, `getColorFromHex`,
  `debugPrint`, `addLuaScript`, `close`, `checkFileExists`, `getTextFromFile` (solo archivos de mods),
  `stringSplit/Trim/StartsWith/EndsWith`.
- **Datos guardados:** `initSaveData`, `setDataFromSave`, `getDataFromSave`, `flushSaveData`, `eraseSaveData`.
  Se conservan al cerrar el juego (maximo 256 KB).

- **Camara:** `set/add/getCameraFollowPoint`, `set/add/getCameraScroll`, `getScreenPositionX/Y`.
- **Puntuacion:** `setRatingPercent`, `setRatingName`, `setRatingFC`.
- **Gamepad:** `gamepadPressed/JustPressed/Released`, `anyGamepad...`, `gamepadAnalogX/Y`.
- **Archivos:** `saveFile`, `deleteFile` (solo datos como `.txt` o `.json`, dentro de `mods/`),
  `directoryFileList`, `getModSetting` (`data/settings.json`).
- **Dialogos y subestados:** `startDialogue` (caja de texto sencilla, sin retratos; `data/<cancion>/<nombre>.json`),
  `openCustomSubstate`, `closeCustomSubstate`, `insertToCustomSubstate`.
- **Otros:** `setVar/getVar/removeVar`, `loadSong`, `callOnScripts`, `callOnHScript`, `addHScript`,
  `removeHScript`, `runHaxeCode`, `runHaxeFunction`, `createInstance`, `addInstance`, `callMethod`,
  `callMethodFromClass`, `instanceArg`, `loadMultipleFrames`, `setSoundPitch`, `musicFadeIn/Out`.

## HScript (Haxe)

```haxe
import flixel.FlxSprite;

var cuadro:FlxSprite;
function onCreatePost() {
    cuadro = new FlxSprite(100, 120).makeGraphic(80, 60, FlxColor.RED);
    cuadro.cameras = [camHUD];
    add(cuadro);
    FlxTween.tween(cuadro, {x: 500}, 1, {ease: FlxEase.quadOut});
}
function goodNoteHit(note) { if (note.noteData == 0) FlxG.camera.zoom += 0.03; }
```

- **Lenguaje:** variables, funciones y funciones anonimas, flechas `->`, `if`, `for`, `while`, `switch`,
  `try/catch`, arrays, mapas, objetos `{a: 1}`, `'texto $variable'`, `??`, `?.`. Las anotaciones de tipo e
  `import` se ignoran.
- **Objetos:** `game` (y sus campos sin `game.`), `FlxG`, `FlxSprite`, `FlxText`, `FlxTween`, `FlxEase`,
  `FlxTimer`, `FlxColor`, `FlxMath`, `Math`, `Std`, `StringTools`, `Paths`, `Conductor`, `ClientPrefs`,
  `PlayState`, `CustomSubstate`.
- **Funciones:** `add`, `insert`, `remove`, `addBehindGF/Dad/BF`, `setVar`, `getVar`, `createCallback`,
  `createGlobalCallback`, y cualquier funcion de la API de Lua por su nombre.
- **No hay:** clases propias (`class`), arrays por comprension `[for ...]`, expresiones regulares,
  `FlxSpriteGroup`/`FlxTypedGroup`, `new FlxCamera`, `new Character`, `Alphabet`, `Achievements`,
  `File`/`FileSystem`, `Type`/`Reflect`, `FlxRuntimeShader`, `FlxAnimate`.

## Eventos del chart incluidos

`Hey!`, `Set GF Speed`, `Add Camera Zoom`, `Play Animation`, `Screen Shake`, `Change Scroll Speed`,
`Change Character`, `Camera Follow Pos`. Tipos de nota: `Alt Animation`, `Hey!`, `GF Sing`, `No Animation`,
`Hurt Note`.

## Texturas de nota propias

En un tipo de nota se puede usar `setPropertyFromGroup('unspawnNotes', i, 'texture', 'misNotas')`, que carga
`images/misNotas.png` + `.xml` (atlas Sparrow con los nombres de Psych: `purple0`, `blue0`, `green0`, `red0`,
`purple hold piece`, `purple hold end`, etc.). Tambien valen `multSpeed` y `angle` por nota.
No afecta a los receptores.

## Barra espaciadora (mecanicas de esquivar)

Si un script consulta la tecla `SPACE`, aparece un boton tactil a la izquierda. En mando es `R3` o `SELECT`.

## Escenarios

Un `stages/<nombre>.json` de Psych Engine (sin `layers`), o un `stages/<nombre>.lua`, usa coordenadas de
mundo y camara que sigue a quien canta. En los escenarios del juego base la camara es fija y los sprites
de Lua usan coordenadas de pantalla (1280x720).

## Diferencias y limites

- Psych usa LuaJIT (5.1); aqui es Lua 5.4. Hay compatibilidad para `unpack`, `math.pow`, `table.getn` y
  `string.format('%d', ...)`, pero una division puede imprimirse como `2.0` en vez de `2`.
- Por seguridad no existen `io`, `os.execute`, `require`, `dofile` ni `load`.
- Un bucle infinito o un consumo excesivo de memoria detiene la llamada con un error.
- Sin soporte: shaders, video, atlas de Animate, direccion de los receptores, texturas de receptores y
  salpicaduras de nota.
