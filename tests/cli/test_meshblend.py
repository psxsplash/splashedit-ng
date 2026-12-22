# Semi-transparent materials ("blend" on a mesh material), exported and read
# back: Tri flag 0x10 with the GPU's blend mode in the two bits above it, STP
# on every colour of a texture a blended material draws with and on no other,
# splashpack v34 only when something blends, and the same picture data for an
# opaque material that shares the texture.
import json, os, shutil, struct, subprocess
import splashdiff
from support import TESTS as here
from support.splashpack import field

COURTYARD = os.path.join(here, '..', 'examples', 'courtyard')
MODES = {'half': 0, 'add': 1, 'subtract': 2, 'addQuarter': 3}


def meshes(objects):
    for o in objects:
        for c in o.get('components', []):
            if c['type'] == 'mesh':
                yield o['name'], c
        yield from meshes(o.get('children', []))


def flags(pack, name):
    return {splashdiff.tri_fields(t)['flags'] for o, n in zip(pack.objects, pack.names) if n == name for t in o['tris']}


def clut(pack, name):
    t = splashdiff.tri_fields(next(o for o, n in zip(pack.objects, pack.names) if n == name)['tris'][0])
    c = next(c for c in pack.cluts if (c['x'], c['y']) == (t['clutX'], t['clutY']))
    return struct.unpack('<%dH' % (len(c['data']) // 2), c['data'])


def test_meshblend(cli, check, tmp_path):
    base = json.load(open(os.path.join(COURTYARD, 'courtyard.scene'), encoding='utf-8'))
    project = os.path.join(tmp_path, 'courtyard')
    shutil.copytree(COURTYARD, project)
    byTexture = {}
    for name, m in meshes(base['objects']):
        byTexture.setdefault(m['materials'][0]['texture'], []).append(name)
    shared = next(t for t, n in byTexture.items() if t and len(n) >= 2)
    other = next(t for t, n in byTexture.items() if t and t != shared)
    blended, opaque, elsewhere = byTexture[shared][0], byTexture[shared][1], byTexture[other][0]

    def export(edit, tag):
        s = json.loads(json.dumps(base))
        edit(dict(meshes(s['objects'])))
        scene = os.path.join(project, tag + '.scene')
        out = os.path.join(tmp_path, tag + '.splashpack')
        json.dump(s, open(scene, 'w', encoding='utf-8'))
        r = subprocess.run([cli, 'export', scene, '-o', out], capture_output=True, text=True)
        check('%s exports' % tag, r.returncode == 0, (r.stdout + r.stderr)[-500:])
        return splashdiff.Pack(out)

    plain = export(lambda m: None, 'plain')
    check('nothing blends: no blend flag, an older pack version', field(plain.d, 'version') < 34 and
          not any(f & 0x70 for n in plain.names for f in flags(plain, n)), field(plain.d, 'version'))
    check('nothing blends: no STP on the shared texture', not any(w > 0x8000 for w in clut(plain, blended)), clut(plain, blended)[:8])

    for mode, gpu in MODES.items():
        p = export(lambda m: m[blended]['materials'][0].update(blend=mode), mode)
        check('%s: splashpack v34' % mode, field(p.d, 'version') == 34, field(p.d, 'version'))
        check('%s: flag 0x10 and GPU mode %d on every triangle of it' % (mode, gpu),
              {f & 0xf0 for f in flags(p, blended)} == {0x10 | gpu << 5}, flags(p, blended))
        check('%s: not on an object that shares its texture' % mode, not any(f & 0x70 for f in flags(p, opaque)), flags(p, opaque))
        words = clut(p, blended)
        check('%s: STP on every colour of its texture' % mode, any(words) and all(w == 0 or w & 0x8000 for w in words), words[:8])
        check('%s: the same colours as before' % mode, [w & 0x7fff for w in words] == [w & 0x7fff for w in clut(plain, blended)], words[:8])
        check('%s: one CLUT for both objects' % mode, clut(p, opaque) == words and len(p.cluts) == len(plain.cluts), len(p.cluts))
        check('%s: no STP on another texture' % mode, not any(w > 0x8000 for w in clut(p, elsewhere)), clut(p, elsewhere)[:8])

    def bare(m):
        m[blended]['materials'][0].update(texture='', blend='subtract')
    p = export(bare, 'untextured')
    check('an untextured material blends too', {f & 0x70 for f in flags(p, blended)} == {0x10 | 2 << 5}, flags(p, blended))

    # A palette sidecar that sets STP on a colour picks what blends: that
    # colour only, black as 0x0001, and flag 0x80 so the rest fogs as opaque.
    with open(os.path.join(project, shared + '.palette.json'), 'w') as f:
        json.dump({'version': 1, 'source': 'quantize', 'entries': {'1': {'color': '#ff0000', 'stp': True}, '2': '#000000'}}, f)
    p = export(lambda m: m[blended]['materials'][0].update(blend='half'), 'sidecar')
    words = clut(p, blended)
    check('a sidecar\'s STP colour is the only one that blends', [i for i, w in enumerate(words) if w & 0x8000] == [1] and words[2] == 1, words[:8])
    check('and its triangles say so', {f & 0xf0 for f in flags(p, blended)} == {0x90}, flags(p, blended))

    bad = json.loads(json.dumps(base))
    dict(meshes(bad['objects']))[blended]['materials'][0]['blend'] = 'glass'
    scene = os.path.join(tmp_path, 'bad.scene')
    json.dump(bad, open(scene, 'w', encoding='utf-8'))
    r = subprocess.run([cli, 'export', scene, '-o', os.path.join(tmp_path, 'bad.splashpack')], capture_output=True, text=True)
    check('an unknown blend is refused by name', r.returncode != 0 and 'glass' in r.stdout + r.stderr, (r.stdout + r.stderr)[-300:])
