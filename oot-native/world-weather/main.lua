local ship = require("ship")

-- O provider nativo faz todo o trabalho pelo contrato gráfico V1 (vento e umidade em
-- linkspan.world_weather/weather). Sem a A2 no host, a carga do provider falha e o jogo segue vanilla.
ship.log.info("World Weather: provider nativo do contrato gráfico V1")
