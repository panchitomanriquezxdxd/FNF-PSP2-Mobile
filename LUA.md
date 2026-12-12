# Scripts Lua para mods (API de Psych Engine)

El motor incluye Lua 5.4 y un **subconjunto** de la API de Psych Engine. Los scripts sencillos y medianos
(textos, sprites, tweens, temporizadores, eventos, tipos de nota) suelen funcionar; los que dependen de
HScript, shaders, video o dialogos no.

Cuando un script usa algo que no existe, sale un aviso en pantalla (una sola vez) y el juego sigue.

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

Prueba rapida: comprime `ejemplos/EjemploLua` en un `.zip`, importalo desde **MODS** y juega Bopeebo.

## Callbacks

`onCreate`, `onCreatePost`, `onDestroy`, `onUpdate(elapsed)`, `onUpdatePost(elapsed)`, `onStartCountdown`,
`onCountdownStarted`, `onCountdownTick(n)`, `onSongStart`, `onEndSong`, `onBeatHit`, `onStepHit`,
`onSectionHit`, `onMoveCamera(quien)`, `onPause`, `onResume`, `onGameOver`, `onGameOverStart`,
`goodNoteHit(id, dir, tipo, sostenida)`, `opponentNoteHit(...)`, `noteMiss(...)`, `noteMissPress(dir)`,
`onGhostTap(dir)`, `onKeyPress(dir)`, `onKeyRelease(dir)`, `onEvent(nombre, v1, v2, tiempo)`,
`onEventPushed(...)`, `onTweenCompleted(tag)`, `onTimerCompleted(tag, hechas, quedan)`, `onRecalculateRating`.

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
- **Camara y juego:** `cameraShake`, `cameraFlash`, `cameraSetTarget`, `triggerEvent`, `startCountdown`,
  `endSong`, `exitSong`, `restartSong`, `characterPlayAnim`, `characterDance`, salud, puntos, fallos.
- **Entrada:** `keyPressed`, `keyJustPressed`, `keyReleased`, `keyboardJustPressed`, `mouseClicked`.
- **Varios:** `playSound` (`sounds/*.ogg`), `precacheImage`, `getRandomInt/Float/Bool`, `getColorFromHex`,
  `debugPrint`, `addLuaScript`, `close`, `checkFileExists`, `stringSplit/Trim/StartsWith/EndsWith`,
  `getDataFromSave`, `setDataFromSave` (solo mientras la app esta abierta).

## Eventos del chart incluidos

`Hey!`, `Set GF Speed`, `Add Camera Zoom`, `Play Animation`, `Screen Shake`, `Change Scroll Speed`,
`Change Character`, `Camera Follow Pos`. Tipos de nota: `Alt Animation`, `Hey!`, `GF Sing`, `No Animation`,
`Hurt Note`.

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
- Sin soporte: HScript (`runHaxeCode`), shaders, video, dialogos, `startTween`, reflexion (`callMethod`...),
  texturas de nota personalizadas, fuentes propias.
