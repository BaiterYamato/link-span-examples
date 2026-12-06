local ship = require("ship")

-- O provider nativo assume as pontas de arbusto e as folhas de árvore pelo contrato gráfico V1 e publica
-- linkspan.detached_leaves/water_touches. Sem a A2 no host, a carga do provider falha e o jogo segue vanilla.
ship.log.info("Detached Leaves: provider nativo do contrato gráfico V1")
