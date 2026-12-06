local ship = require("ship")

-- O provider nativo simula a ondulação pelo contrato gráfico V1 quando o pack ativo pede o b5/t4, com os
-- toques de linkspan.detached_leaves/water_touches. Sem a A2 no host, a carga do provider falha e o jogo segue vanilla.
ship.log.info("Water Ripple: provider nativo do contrato gráfico V1")
