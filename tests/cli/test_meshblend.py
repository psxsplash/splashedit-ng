# Semi-transparent materials ("blend" on a mesh material), exported and read
# back: Tri flag 0x10 with the GPU's blend mode in the two bits above it, STP
# on every colour of a texture a blended material draws with and on no other,
# splashpack v34 only when something blends, and the same picture data for an
# opaque material that shares the texture.
import json, os, struct, subprocess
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
    byTexture = {}
    for name, m in meshes(base['objects']):
        byTexture.setdefault(m['materials'][0]['texture'], []).append(name)
    shared = next(t for t, n in byTexture.items() if t and len(n) >= 2)
    other = next(t for t, n in byTexture.items() if t and t != shared)
    blended, opaque, elsewhere = byTexture[shared][0], byTexture[shared][1], byTexture[other][0]

    def export(edit, tag):
        s = json.loads(json.dumps(base))
        edit(dict(meshes(s['objects'])))
        scene = os.path.join(COURTYARD, 'meshblend_%s_%d.scene' % (tag, os.getpid()))
        out = os.path.join(tmp_path, tag + '.splashpack')
        try:
            json.dump(s, open(scene, 'w', encoding='utf-8'))
            r = subprocess.run([cli, 'export', scene, '-o', out], capture_output=True, text=True)
        finally:
            os.remove(scene)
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
              {f & 0x70 for f in flags(p, blended)} == {0x10 | gpu << 5}, flags(p, blended))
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

    bad = json.loads(json.dumps(base))
    dict(meshes(bad['objects']))[blended]['materials'][0]['blend'] = 'glass'
    scene = os.path.join(tmp_path, 'bad.scene')
    json.dump(bad, open(scene, 'w', encoding='utf-8'))
    r = subprocess.run([cli, 'export', scene, '-o', os.path.join(tmp_path, 'bad.splashpack')], capture_output=True, text=True)
    check('an unknown blend is refused by name', r.returncode != 0 and 'glass' in r.stdout + r.stderr, (r.stdout + r.stderr)[-300:])
