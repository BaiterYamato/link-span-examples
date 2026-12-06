"""Valida a integridade do pacote shaderpack-examples sem depender do host."""
import json
import re
from pathlib import Path
import subprocess
import sys
import tempfile
import zipfile

ROOT = Path(__file__).parent
BASE = ROOT / "packs"

def verify_passes(manifest, data):
    version = data.get("version")
    if type(version) is not int or version not in (2, 3):
        raise ValueError(f"versão inválida em {manifest}")
    passes = data.get("passes")
    if not isinstance(passes, list) or not 1 <= len(passes) <= (8 if version == 2 else 16):
        raise ValueError(f"quantidade de passes inválida em {manifest}")
    pack_root = manifest.parent.parent.resolve()
    for index, entry in enumerate(passes):
        if not isinstance(entry, dict):
            raise ValueError(f"passe {index} inválido em {manifest}")
        for field in ("name", "file", "inputs"):
            if field not in entry:
                raise ValueError(f"passe {index} sem campo obrigatório {field} em {manifest}")
        if not isinstance(entry["name"], str) or not entry["name"]:
            raise ValueError(f"nome inválido no passe {index} em {manifest}")
        inputs = entry["inputs"]
        if not isinstance(inputs, list) or len(inputs) > (4 if version == 2 else 16) or not all(
            isinstance(item, str) for item in inputs
        ):
            raise ValueError(f"inputs inválidos no passe {index} em {manifest}")
        shader = entry["file"]
        if not isinstance(shader, str) or not re.fullmatch(
            r"shaders/(?:[A-Za-z0-9_. -]+/)*[A-Za-z0-9_. -]+\.hlsl", shader
        ) or any(part in (".", "..") or part.endswith((".", " ")) for part in shader.split("/")):
            raise ValueError(f"file inválido no passe {index} em {manifest}")
        target = (pack_root / shader).resolve()
        if pack_root not in target.parents or not target.is_file():
            raise ValueError(f"shader ausente ou fora do pack: {shader} em {manifest}")


def verify_prepared_unbound():
    source = BASE / "KokiriUnbound"
    material = json.loads((source / "transmission-materials.json").read_text(encoding="utf-8"))
    expected_files = {f.relative_to(source).as_posix() for f in (source / "shaders").rglob("*") if f.is_file()}
    expected_files.discard("shaders/glass.hlsl")
    with tempfile.TemporaryDirectory(prefix="verify-kokiri-", dir=Path.cwd()) as directory:
        staging = Path(directory)
        prepared = staging / "KokiriUnbound.zip"
        subprocess.run(
            [sys.executable, "-B", str(ROOT / "prepare_kokiri_unbound.py"), str(prepared)], check=True
        )
        extracted = staging / "KokiriUnbound"
        with zipfile.ZipFile(prepared) as archive:
            assert len(archive.namelist()) == len(expected_files) and set(archive.namelist()) == expected_files
            archive.extractall(extracted)
        manifest_path = extracted / "shaders/linkspan-v2.json"
        manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
        verify_passes(manifest_path, manifest)
        assert manifest["transmissionMaterials"] == material and len(material) == 1
        assert material[0]["scene"] == 73
        assert material[0]["texture"] == "objects/object_fish/gFishingAquariumGlassTex"
        for shader_pass in manifest["passes"]:
            name = shader_pass["file"]
            shader = (extracted / name).read_bytes()
            assert shader_pass["inputs"][-1] == "scene.geometryshadow"
            assert shader.startswith(b"#define KOKIRI_STATIC_SUN_SHADOW 1\n")
            assert shader.endswith((source / name).read_bytes())
            if shader_pass["name"] == "world":
                for define in (
                    b"KOKIRI_SHADOWED_WATER 1",
                    b"KOKIRI_DEMO_GLASS 1",
                    b"KOKIRI_MIXED_GLASS 1",
                    b"KOKIRI_TRANSMISSION_CONE float3(-0.64, -0.768375, 0.0)",
                    b"KOKIRI_MATERIAL_TRANSMISSION 1",
                ):
                    assert b"#define " + define + b"\n" in shader
        for include in expected_files:
            if include.endswith(".hlsli"):
                assert (extracted / include).read_bytes() == (source / include).read_bytes()


def main():
    # 1. Manifesto e main.lua presentes e válidos.
    manifest = (ROOT / "manifest.toml").read_text(encoding="utf-8")
    assert 'id = "linkspan.shaderpack_examples"' in manifest
    assert 'entrypoint = "main.lua"' in manifest
    main_lua = (ROOT / "main.lua").read_text(encoding="utf-8")
    assert main_lua.startswith('local ship = require("ship")')

    # 2. Todos os 6 itens obrigatórios presentes em packs/.
    required = [
        "KokiriBloom/shaders/linkspan-v2.json",
        "KokiriHaze/shaders/linkspan-v2.json",
        "KokiriHazeWorld/shaders/linkspan-v2.json",
        "KokiriLight.hlsl",
        "KokiriUnbound/shaders/linkspan-v2.json",
        "KokiriUnbound/transmission-materials.json",
    ]
    for rel in required:
        assert (BASE / rel).is_file(), f"arquivo obrigatorio ausente: {rel}"

    # 3. JSONs válidos + validação de passes/arquivos em linkspan-v2.json e schema de transmission-materials.json.
    json_count = 0
    for f in sorted(BASE.rglob("*.json")):
        data = json.loads(f.read_text(encoding="utf-8"))
        json_count += 1
        if f.name == "linkspan-v2.json":
            verify_passes(f, data)
        elif f.name == "transmission-materials.json":
            items = data.get("materials", data) if isinstance(data, dict) else data
            assert isinstance(items, list) and len(items) >= 1, f"transmission-materials vazio: {f}"
            for item in items:
                assert isinstance(item.get("scene"), int) and item["scene"] >= 0, item
                tex = item.get("texture", "")
                assert isinstance(tex, str) and tex and not tex.startswith("__OTR__"), item
                assert isinstance(item.get("light"), list) and len(item["light"]) == 4, item

    # 4. Includes HLSL internos resolvidos sem dependência externa.
    hlsl_count = 0
    include_count = 0
    for f in sorted(BASE.rglob("*.hlsl*")):
        txt = f.read_text(encoding="utf-8")
        hlsl_count += 1
        for inc in re.findall(r'^\s*#include\s+"([^"]+)"', txt, re.M):
            dest = (BASE / "KokiriUnbound/shaders" / inc.lstrip("/")) if inc.startswith("/") else (f.parent / inc)
            assert dest.is_file(), f"include ausente: {f} -> {inc} ({dest})"
            assert BASE.resolve() in dest.resolve().parents, f"include escapa de packs/: {dest}"
            include_count += 1

    # 5. Nenhum asset de jogo/ROM ou binário de textura no pacote.
    forbidden = {".png", ".jpg", ".jpeg", ".dds", ".o2r", ".otr", ".z64", ".n64"}
    for f in ROOT.rglob("*"):
        if f.is_file() and "build-local" not in f.parts:
            assert f.suffix.lower() not in forbidden, f"asset proibido no pacote: {f}"

    verify_prepared_unbound()
    with tempfile.TemporaryDirectory(prefix="verify-o2r-", dir=Path.cwd()) as o2r_dir:
        o2r_path = Path(o2r_dir) / "linkspan.shaderpack_examples.o2r"
        subprocess.run(
            [sys.executable, "-B", str(ROOT / "build_examples_o2r.py"), str(o2r_path)], check=True
        )
        with zipfile.ZipFile(o2r_path, "r") as archive:
            names = set(archive.namelist())
            for required in (
                "shaderpacks/KokiriBloom/shaders/linkspan-v2.json",
                "shaderpacks/KokiriHaze/shaders/linkspan-v2.json",
                "shaderpacks/KokiriHazeWorld/shaders/linkspan-v2.json",
                "shaderpacks/KokiriLight.hlsl",
                "shaderpacks/KokiriUnbound/shaders/linkspan-v2.json",
                "shaderpacks/KokiriUnbound/shaders/unbound.hlsl",
                "shaderpacks/KokiriSnapshots/shaders/linkspan-v2.json",
                "shaderpacks/KokiriSnapshots/shaders/snapshots.hlsl",
                "shaderpacks/KokiriSnapshots/shaders/lib/world.hlsli",
            ):
                assert required in names, f"ausente no .o2r de exemplos: {required}"
            unbound_manifest = json.loads(archive.read("shaderpacks/KokiriUnbound/shaders/linkspan-v2.json"))
            assert len(unbound_manifest.get("transmissionMaterials", [])) == 1
    print(f"shaderpack_examples_verify: PASS (jsons={json_count}, hlsl={hlsl_count}, includes={include_count}, "
          "KokiriUnbound ZIP + pasta + VFS .o2r)")


if __name__ == "__main__":
    main()
