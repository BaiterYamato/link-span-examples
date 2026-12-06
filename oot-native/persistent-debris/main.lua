local ship = require("ship")

-- O provider nativo assume os cacos de pote, caixa e pedra pelo contrato gráfico V1 e os desenha na captura
-- do mundo enquanto a lista do objeto continuar residente. Sem a A2 no host, a carga falha e o jogo segue vanilla.
ship.log.info("Persistent Debris: provider nativo do contrato gráfico V1")
