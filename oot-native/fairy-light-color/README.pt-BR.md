[English](README.md) · **Português (Brasil)**

# Fairy Light Color

Colore as luzes pontuais das fadas com a cor de suas auras. A Navi mantém seus raios originais; fadas dos Kokiri,
de cura e das fontes recebem uma luz com brilho de raio 100 quando nenhuma luz sem brilho de raio positivo já
está presente. Fadas das fontes são as pequenas fadas de cura geradas nelas, não a personagem Grande Fada.

## Coexistência com WW-Style

A versão 0.2.1 suprime o brilho adicional quando outro mod fornece uma luz sem brilho de raio positivo na mesma
fada que não é a Navi. A verificação existente cobre as fadas dos Kokiri, de cura e das fontes. Fairy Light Color
continua colorindo as luzes da fada; ele não desativa o WW-Style nem muda suas opções.

O usuário testou esse comportamento em jogo com a opção **Other Fairy Light Casting** do WW-Style: a fada ficou
com uma luz só. A verificação identifica a luz sem brilho da mesma fada, não luzes arbitrárias próximas. Se o
WW-Style for ligado depois do Fairy Light Color, a ordem dos hooks pode deixar ambas as luzes ativas no primeiro
update; o raio positivo sem brilho persiste e os updates seguintes suprimem o brilho adicional.

## Limite de luzes do pack

Um host com suporte a Fairy Light Cap oferece a CVar inteira `gShaderPack.FairyLightCap`:

- `0` (padrão): sem limite de fadas; o pack usa a seleção original de luzes.
- Valor positivo: as luzes ativas da Navi têm prioridade. No máximo esse número de luzes de outras fadas pode
  preencher as vagas restantes, depois das outras luzes pontuais, como tochas. A Navi não consome esse limite.

O pack tem oito vagas de luz pontual. A Navi pode deslocar uma luz que não é de fada se as oito vagas já estiverem
ocupadas; as demais fadas não deslocam luzes que não são de fada. O limite conta entradas de luz ativas, não atores.
Afeta somente as luzes capturadas pelo pack; não esconde os sprites das fadas nem remove as luzes do próprio jogo.

Para o A/B, mantenha o mesmo pack, cena e câmera: compare `gShaderPack.FairyLightCap = 0` com `1` e `3` e depois
restaure `0`. Observe Navi, fadas dos Kokiri, de cura/fontes e tochas próximas, incluindo uma cena com mais de oito
luzes elegíveis. Repita com **Other Fairy Light Casting** ligada e desligada. Essas verificações seguem manuais.

## Controles e compilação

Pressione **J** para alternar. A função nativa `status` informa `lit`, `deferred`, aura e valores de luz; o ponto de
entrada Lua registra o status periodicamente. A DLL exige ABI nativa 1.2 e o layout id exato do host.

Use o SDK correspondente ao host e um diretório de build separado:

```powershell
cmake -S oot-native/fairy-light-color -B build-fairy-only -A x64 -DOOT_NATIVE_SDK=<sdk-correspondente>/OotNativeSdk.cmake
cmake --build build-fairy-only --config Release --target linkspan_fairy_light_color
```

Isso compila somente a DLL do mod. O limite no host exige um build posterior pelo worker responsável pelo diretório
compartilhado do host. Não use `package.ps1` do mod com build personalizado: ele espera o diretório `build` do
repositório de exemplos e substitui seu diretório de staging.
