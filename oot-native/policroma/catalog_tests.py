"""Confere o catálogo LabPBR de Kokiri (4 chaves e regras de casamento).

Uso: python catalog_tests.py [--header labpbr_kokiri.h]
Com --header, compara também com o inicializador KokiriLabPbrSurfaces da libultraship.
"""
import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).parent
data = json.loads((ROOT / 'data/kokiri-labpbr.json').read_text(encoding='utf-8'))
surfaces = data['surfaces']
FIELDS = ('texture', 'maps', 'width', 'height', 'clampT', 'textureEdge')
expected = [
    ('scenes/shared/spot04_scene/spot04_sceneTex_010618', 'kokiri-floor', 32, 32, False, False),
    ('scenes/shared/spot04_scene/spot04_room_0Tex_00C708', 'kokiri-stone', 32, 16, False, False),
    ('scenes/shared/spot04_scene/spot04_room_0Tex_00D508', 'kokiri-wood', 16, 32, True, True),
    ('scenes/shared/spot04_scene/spot04_room_0Tex_010D08', 'kokiri-vegetation', 32, 64, True, True),
]

# 4 chaves, na ordem do enum KokiriLabPbrMaterial, sem repetição.
assert [s['material'] for s in surfaces] == ['Floor', 'Stone', 'Wood', 'Vegetation']
assert [tuple(s[k] for k in FIELDS) for s in surfaces] == expected
assert len({s['texture'] for s in surfaces}) == 4 and len({s['maps'] for s in surfaces}) == 4

# Regras de FindKokiriLabPbrSurface e LoadKokiriLabPbrMaps.
match = data['match']
assert match['textureType'] == 'RGBA16bpp' and match['hByteScale'] == 1.0 and match['vPixelScale'] == 1.0
assert set(match['rejectFlags']) == {'TEX_FLAG_LOAD_AS_RAW', 'TEX_FLAG_LOAD_AS_IMG'}
assert match['tileEqualsTexture'] is True
assert set(match['exactFields']) == {'texture', 'width', 'height', 'clampT', 'textureEdge'}
maps = data['maps']
assert maps['normal'] == '{maps}_n.png' and maps['specular'] == '{maps}_s.png' and maps['requireBoth'] is True
# textureEdge só com clampT nesta tabela; dimensões potência de 2.
for s in surfaces:
    assert s['textureEdge'] == s['clampT']
    assert all(v > 0 and v & (v - 1) == 0 for v in (s['width'], s['height']))

# O pacote não leva mapas nem assets do jogo nesta fase.
assert not any(p.suffix.lower() in {'.png', '.dds', '.o2r', '.otr', '.z64', '.n64'} for p in ROOT.rglob('*')
               if p.is_file() and 'build-local' not in p.parts)

if '--header' in sys.argv:
    header = Path(sys.argv[sys.argv.index('--header') + 1]).read_text(encoding='utf-8')
    body = header[header.index('KokiriLabPbrSurfaces{{'):]
    body = body[:body.index('}};')]
    rows = []
    for m in re.finditer(r'\{\s*"([^"]+)",\s*"([^"]+)",\s*(\d+),\s*(\d+)(?:,\s*(true|false),\s*(true|false))?\s*\}', body):
        rows.append((m[1], m[2], int(m[3]), int(m[4]), m[5] == 'true', m[6] == 'true'))
    assert rows == expected, rows
    assert re.search(r'enum class KokiriLabPbrMaterial : uint8_t \{ Floor, Stone, Wood, Vegetation, None \}', header)
    print('catálogo confere com o header')
print('catálogo LabPBR ok: 4 superfícies')
