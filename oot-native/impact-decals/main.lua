local ship = require("ship")

-- O provider nativo observa explosões e varridas pelo contrato gráfico V1 e publica as marcas em
-- linkspan.impact_decals/decals (b7). Sem a A2 no host, a carga do provider falha e o jogo segue vanilla.
ship.log.info("Impact Decals: provider nativo do contrato gráfico V1")
