**English** · [Português (Brasil)](README.pt-BR.md)

# Fairy Light Color

Tints fairy point lights from each fairy's aura. Navi keeps its original light radii; Kokiri, healing and fountain
fairies receive a radius-100 glow light when no positive-radius no-glow light is already present. Fountain fairies
means the small healing fairies spawned at fountains, not the Great Fairy character.

## Coexistence with WW-Style

Version 0.2.1 suppresses its added glow while another mod supplies a positive-radius no-glow light on the same
non-Navi fairy. The existing check covers Kokiri, healing and fountain fairies. Fairy Light Color still tints the
fairy's lights; it does not disable WW-Style or change its settings.

The user tested this behavior in-game with WW-Style's **Other Fairy Light Casting** option: the fairy had a single
light. This check identifies the same fairy's no-glow light, not arbitrary nearby lights. When WW-Style is enabled
after Fairy Light Color, hook order can leave both lights active for the first update; the positive no-glow radius
persists and subsequent updates suppress the extra glow.

## Shader pack light cap

A host with Fairy Light Cap support exposes the integer CVar `gShaderPack.FairyLightCap`:

- `0` (default): no fairy limit; the pack uses its original light selection.
- A positive value: Navi's active lights have priority. At most that many non-Navi fairy lights may fill the
  remaining slots, after other point lights such as torches. Navi counts separately from the cap.

The pack has eight point-light slots. Navi can displace a non-fairy light if all eight were occupied; other fairies
cannot displace non-fairy lights. The cap counts active light entries, not actors. It affects the shader pack's
captured lights only; it does not hide fairy sprites or remove the game's own lights.

For an A/B, keep the same pack, scene and camera: compare `gShaderPack.FairyLightCap = 0` with `1` and `3`, then
restore `0`. Check Navi, Kokiri fairies, healing/fountain fairies and nearby torches, including a scene with more
than eight eligible lights. Repeat with **Other Fairy Light Casting** on and off. These checks remain manual.

## Controls and build

Press **J** to toggle. The native `status` function reports `lit`, `deferred`, aura and light values; the Lua
entrypoint logs status periodically. The DLL requires native ABI 1.2 and the exact host layout id.

Use the matching host SDK and a separate build directory:

```powershell
cmake -S oot-native/fairy-light-color -B build-fairy-only -A x64 -DOOT_NATIVE_SDK=<matching-sdk>/OotNativeSdk.cmake
cmake --build build-fairy-only --config Release --target linkspan_fairy_light_color
```

This builds only the mod DLL. The host cap needs a subsequent host build by the worker that owns the shared host
build directory. Do not use the mod's `package.ps1` with a custom build directory: it expects the example repository's
`build` directory and replaces its staging directory.
