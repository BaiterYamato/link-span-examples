"""Gera o archive VFS privado assets/linkspan.shaderpack_examples.o2r com os exemplos HLSL.

Quando o host A3 monta mods/<mod>/assets/linkspan.shaderpack_examples.o2r, o conteudo fica
acessivel no VFS em mod/linkspan.shaderpack_examples/shaderpacks/... sem copia manual para
<cwd>/shaderpacks/. KokiriUnbound entra ja preparado via prepare_kokiri_unbound.py.
"""

import argparse
from pathlib import Path
import tempfile
import zipfile

import prepare_kokiri_unbound

ROOT = Path(__file__).resolve().parent
PACKS = ROOT / "packs"


def build_archive(output: Path) -> None:
    output.parent.mkdir(parents=True, exist_ok=True)
    entries: dict[str, bytes] = {}

    for pack_name in ("KokiriBloom", "KokiriHaze", "KokiriHazeWorld"):
        base = PACKS / pack_name
        for file in sorted((base / "shaders").rglob("*")):
            if file.is_file():
                rel = file.relative_to(base).as_posix()
                entries[f"shaderpacks/{pack_name}/{rel}"] = file.read_bytes()

    for file in sorted((PACKS / "KokiriSnapshots" / "shaders").iterdir()):
        entries[f"shaderpacks/KokiriSnapshots/shaders/{file.name}"] = file.read_bytes()
    shared_world = PACKS / "KokiriUnbound" / "shaders" / "lib" / "world.hlsli"
    entries["shaderpacks/KokiriSnapshots/shaders/lib/world.hlsli"] = shared_world.read_bytes()

    entries["shaderpacks/KokiriLight.hlsl"] = (PACKS / "KokiriLight.hlsl").read_bytes()

    with tempfile.TemporaryDirectory(prefix="o2r-unbound-") as tmpdir:
        unbound_zip = Path(tmpdir) / "KokiriUnbound.zip"
        prepare_kokiri_unbound.build(unbound_zip)
        with zipfile.ZipFile(unbound_zip, "r") as zf:
            for name in sorted(zf.namelist()):
                entries[f"shaderpacks/KokiriUnbound/{name}"] = zf.read(name)

    with zipfile.ZipFile(output, "w") as out_zip:
        for name, data in sorted(entries.items()):
            info = zipfile.ZipInfo(name, date_time=(2026, 1, 1, 0, 0, 0))
            out_zip.writestr(info, data, compress_type=zipfile.ZIP_DEFLATED, compresslevel=9)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path, help="Caminho de saida do archive .o2r")
    build_archive(parser.parse_args().output)
