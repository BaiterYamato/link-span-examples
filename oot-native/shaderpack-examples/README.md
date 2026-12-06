# Shaderpacks de exemplo

Origem: Shipwright 668d1c6e9, `soh/soh/Enhancements/Graphics/ShaderPacks/examples`. Os 20 arquivos são cópias idênticas, com os caminhos internos preservados em `packs/`; a cópia não ativa os packs automaticamente. `KokiriUnbound` (nome real) contém os includes locais em `shaders/lib`. `transmission-materials.json` referencia uma textura do jogo pelo nome; nenhum arquivo de textura ou asset do jogo está incluído.

Licença: o `NOTICE-LINKSPAN.md` da origem informa que o Shipwright não publica licença e que as mudanças próprias do Link-Span são CC0; a autoria individual desses shaders não foi verificada. Não presumir redistribuição liberada até esclarecer a proveniência.

Teste: `python -B verify.py` confere presença dos packs, JSON válido, includes resolvidos e ausência de assets do jogo.

## Instalação no Policroma

Quando instalado como `.shipmod`, este pacote inclui `assets/linkspan.shaderpack_examples.o2r` (montado pelo host sob `mod/linkspan.shaderpack_examples/shaderpacks/`), que o Policroma lista e carrega automaticamente via VFS (`linkspan.oot.resources`), sem precisar copiar arquivos manualmente. Para packs externos do usuário, o Policroma continua procurando `shaderpacks/` na pasta de trabalho do processo do jogo (com prioridade sobre o VFS em caso de mesmo nome). Para KokiriBloom, KokiriHaze e KokiriHazeWorld, copie o diretório do pack para `shaderpacks/` ou use um ZIP com `shaders/` na raiz do arquivo. `KokiriLight.hlsl` pode ir diretamente em `shaderpacks/`.

KokiriUnbound precisa ser preparado para incorporar o material do vidro do aquário e as definições HLSL do preset padrão. Execute na pasta deste README:

```sh
python -B prepare_kokiri_unbound.py KokiriUnbound.zip
```

Copie o ZIP gerado para `shaderpacks/` ou extraia o conteúdo dele para `shaderpacks/KokiriUnbound/`, com `shaders/linkspan-v2.json` logo dentro. A pasta-fonte `packs/KokiriUnbound/` ainda contém a regra separada e serve de entrada para o preparo.

No menu Policroma, atualize a lista e selecione o pack. `python -B verify.py` também confere o ZIP preparado e a pasta extraída.
