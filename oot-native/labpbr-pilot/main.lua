local ship = require("ship")

-- Ativa/desativa o catálogo LabPBR de Kokiri registrado via linkspan.oot.materials V1.
ship.hotkeys.register("labpbr_kokiri_toggle", {
    label = "LabPBR Kokiri: ligar/desligar materiais",
}, function()
    local result, failure = ship.native.call("toggle", "")
    if result then
        ship.log.info("LabPBR Kokiri: " .. result)
    else
        ship.log.warn("LabPBR Kokiri: " .. tostring(failure))
    end
end)
