"""Prepara o preset HLSL KokiriUnbound padrão para shaderpacks/."""

import argparse
import json
from pathlib import Path
import zipfile


def build(output: Path):
    # Preparo do preset padrão de Policroma 0.8.1 (ae06e6ae), com os shaders deste exemplo.
    source = Path(__file__).resolve().parent / "packs" / "KokiriUnbound"
    files = {
        file.relative_to(source).as_posix(): file.read_bytes()
        for file in (source / "shaders").rglob("*")
        if file.is_file()
    }
    manifest_path = "shaders/linkspan-v2.json"
    manifest = json.loads(files[manifest_path])
    manifest["transmissionMaterials"] = json.loads((source / "transmission-materials.json").read_bytes())

    for shader_pass in manifest["passes"]:
        shader_pass["inputs"].append("scene.geometryshadow")
        name = shader_pass["file"]
        defines = b"#define KOKIRI_STATIC_SUN_SHADOW 1\n"
        if shader_pass["name"] == "world":
            defines += (
                b"#define KOKIRI_SHADOWED_WATER 1\n"
                b"#define KOKIRI_DEMO_GLASS 1\n"
                b"#define KOKIRI_MIXED_GLASS 1\n"
                b"#define KOKIRI_TRANSMISSION_CONE float3(-0.64, -0.768375, 0.0)\n"
                b"#define KOKIRI_MATERIAL_TRANSMISSION 1\n"
            )
        files[name] = defines + files[name]

    files.pop("shaders/glass.hlsl", None)  # Passe separado do preset com point shadow.
    files[manifest_path] = json.dumps(manifest, ensure_ascii=False, indent=2).encode("utf-8")
    with zipfile.ZipFile(output, "w") as archive:
        for name, data in sorted(files.items()):
            archive.writestr(zipfile.ZipInfo(name), data, compress_type=zipfile.ZIP_DEFLATED)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path, help="Caminho de saída do ZIP")
    build(parser.parse_args().output)
