# Fly Camera (ferramenta de debug)

Câmera livre de debug para OoT, como mod nativo de ferramenta. Até o build N01 ela fazia parte do host
(`Mouse.cpp`, `FlyCamera.h` e as teclas no LUS) e o hook ficava instalado sempre. Desde o SDK v1 (decisão D5) o
host traz só o serviço `linkspan.oot.camera`; sem este mod não há hook, tecla nem toggle de câmera livre.

## Uso

- `F8` liga e desliga, com `gDeveloperTools.DebugEnabled=1`, a janela do jogo em foco e Link no chão.
  No console, `gDeveloperTools.FlyCameraToggle 1` faz o mesmo e volta a 0.
- `W`/`S` andam para frente e para trás na direção da vista, `A`/`D` para os lados, `Espaço` sobe,
  `Ctrl` desce e `Shift` triplica a velocidade. O mouse gira a vista.
- Enquanto voa, a porta 0 do controle chega neutra ao jogo. Ao sair com uma tecla de voo segurada, a porta segue
  neutra até soltar.
- A posse cai sozinha em troca de cena, cutscene ou quando o jogo ativa outra câmera.

## Diferenças para a versão do host

- Não exige mais `EnableMouse`: o mod prende e esconde o cursor por Win32 (`ClipCursor`, `ShowCursor`,
  `SetCursorPos`) na thread do jogo.
- Sem checagem de menu ImGui aberto, pausa ou velocidade do Link: o SDK não publica esses estados sem ponteiro
  de struct do jogo. Para usar o menu, desligue com `F8`.
- Só Windows: em outro sistema o provider recusa o init.

## Build e testes

```
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -DOOT_NATIVE_SDK=<build do host>/native-sdk/Release/OotNativeSdk.cmake
cmake --build build --config Release
ctest --test-dir build -C Release
```

`fly_camera` testa o controlador com serviços e plataforma falsos; `fly_camera_provider` carrega a DLL e confere
o descriptor e os dois hooks.
