local ship = require("ship")

-- O provider nativo ajusta o gorro pelo oot.player.limb_transform do contrato gráfico V1.
-- Sem a A2 no host, a carga do provider falha e o jogo segue vanilla.
ship.log.info("Hat Physics: provider nativo do contrato gráfico V1")
