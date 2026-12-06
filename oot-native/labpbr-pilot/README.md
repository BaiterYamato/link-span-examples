# LabPBR Kokiri Pilot (`linkspan.labpbr_pilot`)

Registra as 4 superfícies LabPBR de Kokiri Forest (`spot04_sceneTex_010618`, `spot04_room_0Tex_00C708`, `spot04_room_0Tex_00D508` e `spot04_room_0Tex_010D08`) no serviço genérico `linkspan.oot.materials` V1 (`oot_graphics_services.h` / `graphics-contract.md:205-239`).

- **Mapas via VFS do pacote:** `mod/linkspan.labpbr_pilot/materials/<maps>_{n,s}.png` (nunca pasta `materials/` solta ao lado do executável e nunca assets extraídos de ROM/`oot.o2r`).
- **Flags:** segue `CLAMP_U = 1` (`cms`), `CLAMP_V = 2` (`cmt`) e `ALPHA_CUTOUT = 4` (`texture_edge`). Ausência de par `_n`/`_s` no VFS mantém material neutro.
- **Ciclo de vida:** `acquire` exclusivo na janela de `Init`, alternância por `enable`/`disable`/`toggle` e remoção limpa em `Shutdown`/unload.
