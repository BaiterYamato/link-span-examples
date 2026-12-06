# Migração isolada (fase 1)

Esta base (389a8f2) não tem `oot-native/policroma`: os arquivos aqui são uma unidade nova e não modificam o mod Policroma existente nem a seleção de ponte (`BridgeSelection.h`). `Prepare` espelha os limites, cópias e conversões de `ActivateProgram` em `PolicromaBridge.cpp` (Shipwright 668d1c6e9) até antes de `ActivateWorldPass`, e recebe `ApplyPackManifest` por callback. `PackManifest.h`, `PassSource.h`, `PackHistory.h` e `PolicromaBridge.h` são cópias byte a byte da árvore do host (mesmo blob git). A validação v2/v3 completa de `PackManifest.h` depende de nlohmann/json e ainda não é exercitada pelos testes desta unidade. Nada aqui se conecta ao host; o contrato A1 define a integração (fase 2).

`data/kokiri-labpbr.json` transcreve os quatro registros de `include/fast/labpbr_kokiri.h` (libultraship 80c41ecd) e as regras de casamento e de mapas (`FindKokiriLabPbrSurface`, `LoadKokiriLabPbrMaps`). Não inclui mapas nem assets do jogo. O piloto `oot-native/labpbr-pilot` não existe nesta base; viria de `GFX-PBR-001-examples` (commit f4612a2), que contém shaders, scripts de geração a partir do O2R local, pacotes e patch Policroma. Nenhum arquivo do piloto foi copiado nesta fase.

Testes: `bridge_prepare` (C++) e `labpbr_catalog` (Python; com `-DLABPBR_KOKIRI_HEADER=<labpbr_kokiri.h>` compara também com o header).

## Carregamento no SDK gráfico A3

O menu usa `list`, `load` e `off`. O catálogo lê pastas e ZIPs em `shaderpacks/` no diretório de trabalho do jogo e entradas privadas de mods em `mod/*/shaderpacks/*` via `linkspan.oot.resources`. Um pack externo reconhecido tem prioridade sobre o homônimo no VFS.

- Link-Span aceita o manifesto v2/v3 com passes HLSL ou fragmentos GLSL `.fsh`, ou o shader único `shaders/linkspan-final-v1.hlsl`.
- O tradutor Iris de `ae06e6ae` aceita a família de programas `deferred`, `composite` e `final`, incluindo `.vsh` associados e o subconjunto de `shaders.properties` implementado pelo doador. Os passes traduzidos vão ao serviço `world_graph` V1. A compatibilidade depende dos recursos do pack e do backend.
- As fixtures em `packs/` são as do doador para testes de tradução. Os exemplos HLSL são preparados pelo pacote Shaderpack Examples.

O build do provider usa `libzip`, `nlohmann_json` e os diretórios de fonte fixados em `POLICROMA_GLSLANG_DIR` (15.1.0) e `POLICROMA_SPIRV_CROSS_DIR` (`vulkan-sdk-1.4.304.0`). Para validação fora da árvore completa, informe `SHADERPACK_EXAMPLES_DIR` com a árvore integrável dos exemplos. A pasta `mod/` do build contém o manifesto, o Lua e as licenças GLSL que acompanham a DLL no pacote.
