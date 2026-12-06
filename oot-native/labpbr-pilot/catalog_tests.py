"""Valida o catálogo LabPBR de Kokiri e os 8 mapas RGBA8 gerados no archive VFS privado."""
import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import zipfile
import zlib

ROOT = Path(__file__).parent
data = json.loads((ROOT / "data/kokiri-labpbr.json").read_text(encoding="utf-8"))

prefix = data["vfsPrefix"]
assert prefix == "mod/linkspan.labpbr_pilot/materials/", prefix
assert not prefix.startswith("__OTR__") and ".." not in prefix and "\\" not in prefix

flags = data["flags"]
assert flags == {"CLAMP_U": 1, "CLAMP_V": 2, "ALPHA_CUTOUT": 4}, flags

expected = [
    ("Floor", "scenes/shared/spot04_scene/spot04_sceneTex_010618", "kokiri-floor", 32, 32, False, False),
    ("Stone", "scenes/shared/spot04_scene/spot04_room_0Tex_00C708", "kokiri-stone", 32, 16, False, False),
    ("Wood", "scenes/shared/spot04_scene/spot04_room_0Tex_00D508", "kokiri-wood", 16, 32, True, True),
    ("Vegetation", "scenes/shared/spot04_scene/spot04_room_0Tex_010D08", "kokiri-vegetation", 32, 64, True, True),
]
rows = [
    (s["material"], s["texture"], s["maps"], s["width"], s["height"], s["clampV"], s["alphaCutout"])
    for s in data["surfaces"]
]
assert rows == expected, rows
for _, tex, _, w, h, _, _ in rows:
    assert not tex.startswith("__OTR__")
    assert w > 0 and (w & (w - 1)) == 0 and h > 0 and (h & (h - 1)) == 0

maps = data["maps"]
assert maps["normal"] == "{maps}_n.png" and maps["specular"] == "{maps}_s.png"
assert maps["requireBoth"] is True and maps["missingFallback"] == "neutral"

# Nenhum asset extraído de ROM/O2R ou PNG solto no diretório fonte.
assert not any(
    p.suffix.lower() in {".png", ".dds", ".o2r", ".otr", ".z64", ".n64"}
    for p in ROOT.rglob("*")
    if p.is_file() and "build-local" not in p.parts
)


def _decode_png_rgba8(blob: bytes) -> tuple[int, int, bytes]:
    assert blob.startswith(b"\x89PNG\r\n\x1a\n\x00\x00\x00\rIHDR"), "assinatura PNG invalida"
    w, h, depth, color = struct.unpack_from(">IIBB", blob, 16)
    assert depth == 8 and color == 6, f"esperado RGBA8, obtido depth={depth} color={color}"
    idat = bytearray()
    pos = 8
    while pos < len(blob):
        length = struct.unpack_from(">I", blob, pos)[0]
        tag = blob[pos + 4 : pos + 8]
        chunk = blob[pos + 8 : pos + 8 + length]
        pos += 12 + length
        if tag == b"IDAT":
            idat.extend(chunk)
        elif tag == b"IEND":
            break
    raw = zlib.decompress(bytes(idat))
    stride = w * 4
    assert len(raw) == h * (stride + 1)
    pixels = bytearray()
    for y in range(h):
        assert raw[y * (stride + 1)] == 0
        pixels.extend(raw[y * (stride + 1) + 1 : (y + 1) * (stride + 1)])
    return w, h, bytes(pixels)


# Gera e valida o archive privado assets/linkspan.labpbr_pilot.o2r (8 PNGs RGBA8 nao-neutros).
with tempfile.TemporaryDirectory(prefix="labpbr-o2r-") as tmpdir:
    archive_path = Path(tmpdir) / "linkspan.labpbr_pilot.o2r"
    subprocess.run(
        [sys.executable, "-B", str(ROOT / "generate_procedural_maps.py"), str(archive_path)],
        check=True,
    )
    with zipfile.ZipFile(archive_path, "r") as zf:
        names = set(zf.namelist())
        expected_names = set()
        for _, _, stem, w, h, _, _ in expected:
            for suffix in ("_n.png", "_s.png"):
                entry = f"materials/{stem}{suffix}"
                expected_names.add(entry)
                assert entry in names, f"ausente no .o2r: {entry}"
                pw, ph, pixels = _decode_png_rgba8(zf.read(entry))
                assert (pw, ph) == (w, h), f"dimensao divergente em {entry}: {(pw, ph)} != {(w, h)}"
                # Prova que o mapa nao e um dummy neutro constante.
                r_vals = {pixels[i] for i in range(0, len(pixels), 4)}
                g_vals = {pixels[i + 1] for i in range(0, len(pixels), 4)}
                if suffix == "_n.png":
                    assert len(r_vals) > 1 or len(g_vals) > 1, f"normal map constante em {entry}"
                else:
                    assert len(r_vals) > 1, f"specular smoothness constante em {entry}"
        assert names == expected_names, f"entradas inesperadas no .o2r: {names ^ expected_names}"

print("labpbr_pilot_catalog: PASS (4 superficies Kokiri + 8 PNG RGBA8 no .o2r VFS privado)")
