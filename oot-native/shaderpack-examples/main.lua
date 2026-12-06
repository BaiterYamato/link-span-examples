local ship = require("ship")

-- Pacote de shaderpacks de exemplo (KokiriBloom, KokiriHaze, KokiriHazeWorld, KokiriLight.hlsl e KokiriUnbound).
-- Somente conteúdo de exemplo em packs/; não ativa nem substitui o grafo do mundo automaticamente.
if ship.log and ship.log.debug then
    ship.log.debug("shaderpack-examples carregado (fontes dos exemplos em packs/)")
end
