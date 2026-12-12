-- Se aplica a la cancion Bopeebo del juego base.
function onCreatePost()
    makeLuaText('aviso', 'Lua funciona!', 1280, 0, 130)
    setTextSize('aviso', 40)
    setTextColor('aviso', 'FFDD33')
    addLuaText('aviso')
    runTimer('ocultar', 4)
end

function onTimerCompleted(tag)
    if tag == 'ocultar' then
        doTweenAlpha('fuera', 'aviso', 0, 1, 'linear')
    end
end

function onBeatHit()
    if curBeat % 8 == 0 then
        cameraFlash('game', 'FFFFFF', 0.3)
    end
end

function goodNoteHit(id, direction, noteType, isSustain)
    if combo > 0 and combo % 25 == 0 then
        triggerEvent('Hey!', 'bf', '0.6')
    end
end
