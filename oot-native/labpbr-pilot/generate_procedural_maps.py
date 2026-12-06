"""Gera de forma deterministica os 4 pares LabPBR RGBA8 procedurais para Kokiri.

Os mapas sao sintetizados puramente por funcoes matematicas (sem ler ROM ou oot.o2r),
com variacao real de normais (RG), AO (B), altura (A) e smoothness/F0/SSS no mapa especular.
Empacotados em assets/linkspan.labpbr_pilot.o2r para montagem privada automatica pelo host A3
sob o prefixo VFS mod/linkspan.labpbr_pilot/materials/.
"""

import argparse
import json
import math
from pathlib import Path
import struct
import zipfile
import zlib

ROOT = Path(__file__).resolve().parent


def _clamp_u8(value: float) -> int:
    return max(0, min(255, int(round(value))))


def _png_chunk(tag: bytes, payload: bytes) -> bytes:
    crc = zlib.crc32(tag + payload) & 0xFFFFFFFF
    return struct.pack(">I", len(payload)) + tag + payload + struct.pack(">I", crc)


def encode_png_rgba8(width: int, height: int, rgba: bytes) -> bytes:
    assert len(rgba) == width * height * 4
    rows = bytearray()
    stride = width * 4
    for y in range(height):
        rows.append(0)  # filtro None
        rows.extend(rgba[y * stride : (y + 1) * stride])
    ihdr = struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)
    return (
        b"\x89PNG\r\n\x1a\n"
        + _png_chunk(b"IHDR", ihdr)
        + _png_chunk(b"IDAT", zlib.compress(bytes(rows), level=9))
        + _png_chunk(b"IEND", b"")
    )


def _floor_sample(u: float, v: float) -> tuple[tuple[int, int, int, int], tuple[int, int, int, int]]:
    # Solo/grama periodico (32x32, wrap XY): micro-ondulacoes de relva + cascalho sutil.
    h = 0.55 * math.sin(4.0 * u) * math.sin(4.0 * v) + 0.30 * math.cos(7.0 * u - 5.0 * v)
    nx = -0.24 * math.cos(4.0 * u) * math.sin(4.0 * v) + 0.16 * math.sin(7.0 * u - 5.0 * v)
    ny = -0.24 * math.sin(4.0 * u) * math.cos(4.0 * v) - 0.12 * math.sin(7.0 * u - 5.0 * v)
    ao = 236.0 + 18.0 * h
    height = 200.0 + 40.0 * h
    smooth = 44.0 + 16.0 * h
    return (
        (_clamp_u8(127.5 * (1.0 + nx)), _clamp_u8(127.5 * (1.0 + ny)), _clamp_u8(ao), _clamp_u8(height)),
        (_clamp_u8(smooth), 10, 0, 255),
    )


def _stone_sample(u: float, v: float) -> tuple[tuple[int, int, int, int], tuple[int, int, int, int]]:
    # Alvenaria/pedra (32x16, wrap XY): blocos escalonados com chanfro nas juntas.
    row = int(math.floor(2.0 * v / math.tau)) % 2
    bx = ((2.0 * u / math.tau) + (0.5 if row else 0.0)) % 1.0
    by = (2.0 * v / math.tau) % 1.0
    edge_x = min(bx, 1.0 - bx)
    edge_y = min(by, 1.0 - by)
    groove = min(edge_x, edge_y)
    in_mortar = groove < 0.10
    nx = 0.0
    ny = 0.0
    if edge_x < 0.14:
        nx = 0.34 if bx < 0.5 else -0.34
    if edge_y < 0.16:
        ny = 0.36 if by < 0.5 else -0.36
    grain = 0.12 * math.sin(6.0 * u + 3.0 * v)
    nx += 0.08 * math.cos(6.0 * u + 3.0 * v)
    ny += 0.06 * math.sin(4.0 * u - 4.0 * v)
    ao = 165.0 if in_mortar else (240.0 + 12.0 * grain)
    height = 140.0 if in_mortar else (228.0 + 18.0 * grain)
    smooth = 26.0 if in_mortar else (64.0 + 18.0 * grain)
    return (
        (_clamp_u8(127.5 * (1.0 + nx)), _clamp_u8(127.5 * (1.0 + ny)), _clamp_u8(ao), _clamp_u8(height)),
        (_clamp_u8(smooth), 14, 0, 255),
    )


def _wood_sample(u: float, v: float) -> tuple[tuple[int, int, int, int], tuple[int, int, int, int]]:
    # Madeira com veios verticais (16x32, clamp V): sulcos ao longo de U e anel suave em V.
    ring = math.sin(5.0 * u + 0.65 * math.sin(2.0 * v))
    ridge = 0.35 * math.sin(10.0 * u)
    h = 0.65 * ring + ridge
    nx = -0.30 * math.cos(5.0 * u + 0.65 * math.sin(2.0 * v)) - 0.14 * math.cos(10.0 * u)
    ny = -0.07 * math.cos(2.0 * v) * math.cos(5.0 * u)
    ao = 226.0 + 24.0 * h
    height = 205.0 + 36.0 * h
    smooth = 54.0 + 18.0 * h
    return (
        (_clamp_u8(127.5 * (1.0 + nx)), _clamp_u8(127.5 * (1.0 + ny)), _clamp_u8(ao), _clamp_u8(height)),
        (_clamp_u8(smooth), 12, 0, 255),
    )


def _vegetation_sample(u: float, v: float) -> tuple[tuple[int, int, int, int], tuple[int, int, int, int]]:
    # Folhagem (32x64, clamp V, cutout): nervura central + veios diagonais + SSS leve (canal B).
    vein = math.sin(4.0 * u + 6.0 * v) * 0.5 + math.sin(4.0 * u - 6.0 * v) * 0.5
    rib = math.cos(2.0 * u)
    h = 0.55 * vein + 0.45 * rib
    nx = -0.22 * math.cos(4.0 * u + 6.0 * v) - 0.18 * math.sin(2.0 * u)
    ny = -0.20 * math.cos(4.0 * u - 6.0 * v)
    ao = 232.0 + 20.0 * h
    height = 210.0 + 35.0 * h
    smooth = 84.0 + 20.0 * h
    sss = 32  # subsuperficie suave para folhagem LabPBR 1.3
    return (
        (_clamp_u8(127.5 * (1.0 + nx)), _clamp_u8(127.5 * (1.0 + ny)), _clamp_u8(ao), _clamp_u8(height)),
        (_clamp_u8(smooth), 13, sss, 255),
    )


SAMPLERS = {
    "kokiri-floor": _floor_sample,
    "kokiri-stone": _stone_sample,
    "kokiri-wood": _wood_sample,
    "kokiri-vegetation": _vegetation_sample,
}


def generate_maps_dict() -> dict[str, bytes]:
    catalog = json.loads((ROOT / "data/kokiri-labpbr.json").read_text(encoding="utf-8"))
    files: dict[str, bytes] = {}
    for surface in catalog["surfaces"]:
        stem = surface["maps"]
        width = int(surface["width"])
        height = int(surface["height"])
        sampler = SAMPLERS[stem]
        normal = bytearray()
        specular = bytearray()
        for y in range(height):
            v = math.tau * (y + 0.5) / height
            for x in range(width):
                u = math.tau * (x + 0.5) / width
                n_px, s_px = sampler(u, v)
                normal.extend(n_px)
                specular.extend(s_px)
        files[f"materials/{stem}_n.png"] = encode_png_rgba8(width, height, bytes(normal))
        files[f"materials/{stem}_s.png"] = encode_png_rgba8(width, height, bytes(specular))
    return files


def build_archive(output: Path) -> None:
    output.parent.mkdir(parents=True, exist_ok=True)
    files = generate_maps_dict()
    with zipfile.ZipFile(output, "w") as archive:
        for name, data in sorted(files.items()):
            info = zipfile.ZipInfo(name, date_time=(2026, 1, 1, 0, 0, 0))
            archive.writestr(info, data, compress_type=zipfile.ZIP_DEFLATED, compresslevel=9)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path, help="Caminho de saida do archive .o2r")
    build_archive(parser.parse_args().output)
