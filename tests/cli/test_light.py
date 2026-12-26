# Export light/light.scene plus variations and read the point light table, the
# dynamic-lighting object flags and the light tracks back the way psxsplash's
# splashpack.cpp does, and check that runtime lights are left out of a
# runtime-lit mesh's bake.
import json, math, os, struct, subprocess
from support import TESTS as here
from support.splashpack import cstr, field


def obj(s, name):
    return next(o for o in s['objects'] if o['name'] == name)


def comp(s, name):
    return obj(s, name)['components'][0]


def read(d):
    version = field(d, 'version')
    nlua, ngo = struct.unpack_from('<HH', d, 4)
    header = 156 if version >= 25 else 148 if version >= 24 else 144
    objs = []
    for i in range(ngo):
        o = header + nlua * 8 + i * 92
        mesh, = struct.unpack_from('<I', d, o)
        poly, = struct.unpack_from('<H', d, o + 52)
        flags, = struct.unpack_from('<I', d, o + 56)
        colours = [d[mesh + t * 52 + 24:mesh + t * 52 + 36] for t in range(poly)]
        tris = [d[mesh + t * 52:mesh + t * 52 + 52] for t in range(poly)]
        objs.append(dict(flags=flags, colours=colours, tris=tris))
    names = d[field(d, 'nameTableOffset'):]
    objnames = []
    p = 0
    for i in range(ngo):
        n = names[p]
        objnames.append(names[p + 1:p + 1 + n].decode())
        p += n + 2
    lights = []
    table = field(d, 'lightTableOffset') if version >= 24 else 0
    if table:
        count, = struct.unpack_from('<H', d, table)
        for i in range(count):
            x, y, z, rad, inten, r, g, b, fl, _, noff = struct.unpack_from('<iiiiHBBBBHI', d, table + 4 + i * 28)
            lights.append(dict(pos=(x, y, z), radius=rad, intensity=inten, rgb=(r, g, b), flags=fl,
                               name=cstr(d, noff)))
    return version, table, dict(zip(objnames, objs)), lights


def corners(tri):
    return [struct.unpack_from('<hhh', tri, i * 6) for i in range(3)]


# v0's normal, and v1's and v2's the way psxsplash's vertexnormal.hh unpacks them.
def normals(tri):
    v0 = struct.unpack_from('<hhh', tri, 18)
    bits = int.from_bytes(bytes([tri[27], tri[31], tri[35]]) + tri[42:44], 'little')
    out = [v0]
    for k in range(2):
        n = bits >> 20 * k
        x, y, z = n & 0x7F, n >> 7 & 0x7F, n >> 14 & 0x3F
        out.append(((x ^ 0x40) - 0x40, (y ^ 0x40) - 0x40, (z ^ 0x20) - 0x20))
    return [v0] * 3 if bits == 0 else [v0] + [(x * 65, y * 65, z * 132) for x, y, z in out[1:]]


def angle(a, b):
    d = sum(x * y for x, y in zip(a, b)) / (math.hypot(*a) * math.hypot(*b))
    return math.degrees(math.acos(max(-1, min(1, d))))


# A 2 m square wall facing -z in four squares, whose rim normals lean out by 45 degrees, as a
# model shaded smooth into its neighbours has them.
def wallObj(path, scale=1, sheet=False):
    with open(path, 'w') as f:
        for y in range(3):
            for x in range(3):
                f.write('v %f %f 0\n' % ((x - 1) * scale, (y - 1) * scale))
        for y in range(3):
            for x in range(3):
                n = (x - 1, y - 1, -1)
                f.write('vn %f %f %f\n' % tuple(c / math.hypot(*n) for c in n))
        for y in range(2):
            for x in range(2):
                a, b, c, e = (y * 3 + x + 1, y * 3 + x + 2, y * 3 + x + 5, y * 3 + x + 4)
                f.write('f %d//%d %d//%d %d//%d\nf %d//%d %d//%d %d//%d\n' % (a, a, c, c, b, b, a, a, e, e, c, c))
        if sheet:  # the same squares seen from behind, normals turned round
            for y in range(3):
                for x in range(3):
                    f.write('v %f %f 0\nvn 0 0 1\n' % ((x - 1) * scale, (y - 1) * scale))
            for y in range(2):
                for x in range(2):
                    a, b, c, e = (9 + y * 3 + x + 1, 9 + y * 3 + x + 2, 9 + y * 3 + x + 5, 9 + y * 3 + x + 4)
                    f.write('f %d//%d %d//%d %d//%d\nf %d//%d %d//%d %d//%d\n' % (a, a, b, b, c, c, a, a, c, c, e, e))


# The table holds 16; extra lights are dropped with a warning.
def many(s):
    for i in range(18):
        s['objects'].append({'name': 'P%02d' % i, 'active': True,
                             'transform': {'position': [0, 20, i], 'rotation': [0, 0, 0, 1], 'scale': [1, 1, 1]},
                             'components': [{'type': 'light', 'kind': 'point', 'runtime': True, 'range': 1}],
                             'children': []})


# Light tracks (types 14-18): no target name, the track's fourth byte is the
# light's index in the runtime table, keys in the light table's own units.
def tracks(d, countOff, tableOff, animation):
    n, = struct.unpack_from('<H', d, countOff)
    table, = struct.unpack_from('<I', d, tableOff)
    out = []
    for i in range(n):
        doff, = struct.unpack_from('<I', d, table + i * 12)
        ntr, = struct.unpack_from('<B', d, doff + 2)
        troff, = struct.unpack_from('<I', d, doff + 4)
        for t in range(ntr):
            typ, nk, tnl, li, tnoff, kfoff = struct.unpack_from('<BBBBII', d, troff + t * 12)
            keys = [struct.unpack_from('<Hhhh', d, kfoff + k * 8) for k in range(nk)]
            out.append(dict(type=typ, index=li, namelen=tnl, nameoff=tnoff, keys=keys))
    return out


def key(f, v):
    return {'frame': f, 'value': v}


def lightScene(s, target='Spare', intensity=1.5):
    s['cutscenes'] = [{'name': 'Glow', 'durationFrames': 60, 'audioEvents': [], 'tracks': [
        {'type': 'lightPosition', 'target': target, 'keyframes': [key(30, [1, 2, -3]), key(0, [0, 0.5, 0])]},
        {'type': 'lightColor', 'target': target, 'keyframes': [key(0, [1, 0.2, 0])]},
        {'type': 'lightIntensity', 'target': target, 'keyframes': [key(0, [intensity, 0, 0])]},
        {'type': 'lightRadius', 'target': target, 'keyframes': [key(0, [4, 0, 0]), key(10, [-1, 0, 0])]},
        {'type': 'lightEnabled', 'target': target, 'keyframes': [key(0, [1, 0, 0]), key(20, [0.2, 0, 0])]}]}]
    s['animations'] = [{'name': 'Pulse', 'durationFrames': 30, 'tracks': [
        {'type': 'lightIntensity', 'target': 'Red', 'keyframes': [key(0, [0, 0, 0]), key(15, [2, 0, 0])]}]}]


def test_light(cli, tmp_path, check):
    tmp = str(tmp_path)

    base = json.load(open(os.path.join(here, 'light', 'light.scene')))
    def export(edit=lambda s: None):
        s = json.loads(json.dumps(base))
        for o in s['objects']:
            for c in o['components']:
                if c['type'] == 'mesh':
                    c['mesh'] = os.path.join(here, 'light', c['mesh'])
                    for m in c['materials']:
                        m['texture'] = os.path.join(here, 'light', m['texture'])
        edit(s)
        path = os.path.join(tmp, 'l.scene')
        json.dump(s, open(path, 'w'))
        out = os.path.join(tmp, 'l.splashpack')
        if os.path.exists(out):
            os.remove(out)
        r = subprocess.run([cli, 'export', path, '-o', out], capture_output=True, text=True)
        return r, (open(out, 'rb').read() if r.returncode == 0 else b'')
    r, d = export()
    check('export', r.returncode == 0, r.stderr)
    version, table, objs, lights = read(d)
    check('version 27', version == 27, version)
    check('light table offset set and aligned', table != 0 and table % 4 == 0, table)
    check('disabled runtime light still exported', [l['name'] for l in lights] == ['Red', 'Spare'], lights)
    red = lights[0]
    check('position fp12 / gte, y negated', red['pos'] == (0, round(-0.5 / 100 * 4096), round(2.8 / 100 * 4096)), red)
    check('radius fp12 / gte', red['radius'] == round(3.0 / 100 * 4096), red)
    check('intensity 4.12', red['intensity'] == 8192, red)
    check('colour bytes', red['rgb'] == (255, 51, 26), red)
    check('enabled flag', red['flags'] == 1 and lights[1]['flags'] == 0, lights)
    check('auto + reached -> dynamicLit', objs['Lit']['flags'] & 0x30000 == 0x10000, hex(objs['Lit']['flags']))
    check('auto + out of range -> not lit', objs['Far']['flags'] & 0x30000 == 0, hex(objs['Far']['flags']))
    check('smooth -> both bits', objs['Smooth']['flags'] & 0x30000 == 0x30000, hex(objs['Smooth']['flags']))
    check('off -> not lit', objs['Unlit']['flags'] & 0x30000 == 0, hex(objs['Unlit']['flags']))
    check('directional is not a runtime light', all(l['name'] != 'Sun' for l in lights), lights)
    # Bake: a runtime-lit mesh leaves the runtime light out of its vertex colours,
    # a mesh that is not runtime-lit bakes it.
    _, d_baked = export(lambda s: comp(s, 'Red').update(runtime=False))
    _, d_none = export(lambda s: s['objects'].remove(obj(s, 'Red')))
    objs_baked = read(d_baked)[2]
    objs_none = read(d_none)[2]
    check('lit mesh: runtime light not baked', objs['Lit']['colours'] == objs_none['Lit']['colours'])
    check('lit mesh: baked light changes colours (control)', objs_baked['Lit']['colours'] != objs_none['Lit']['colours'])
    check('off mesh: runtime light still baked', objs['Unlit']['colours'] == objs_baked['Unlit']['colours'])
    # The normals the lights use. Lit has one shade a triangle: its face's normal, so the
    # triangles of a flat wall agree whatever its vertex normals do. Smooth has each corner's own.
    def model(name, **kw):
        wallObj(os.path.join(tmp, name + '.obj'), **kw)
        subprocess.run([cli, 'import', os.path.join(tmp, name + '.obj'), '--project', tmp], check=True, capture_output=True)
        return next(os.path.join(root, f) for root, _, files in os.walk(os.path.join(tmp, 'models', name)) for f in files)
    flatWall = model('wall')
    def walls(smoothNormals=False, scale=(1, 1, 1), wall=flatWall):
        def edit(s):
            for n in ('Lit', 'Smooth', 'Unlit'):
                comp(s, n).update(mesh=wall, smoothNormals=smoothNormals)
                obj(s, n)['transform']['scale'] = list(scale)
        r, d = export(edit)
        check('wall exports', r.returncode == 0, r.stderr)
        return read(d)[2]
    w = walls()
    check('flat: every triangle of the wall has its face normal', all(normals(t) == [(0, 0, -4096)] * 3 for t in w['Lit']['tris']),
          [normals(t) for t in w['Lit']['tris']])
    check('flat, control: an unlit wall keeps its corner normals', any(normals(t)[0] != (0, 0, -4096) for t in w['Unlit']['tris']))
    at = {}
    for t in w['Smooth']['tris']:
        for p, n in zip(corners(t), normals(t)):
            at.setdefault(p, set()).add(n)
    check('smooth: one normal a corner, in all its triangles', len(at) == 9 and all(len(v) == 1 for v in at.values()), at)
    def lean(p):  # PSX axes: y down
        return (p[0], p[1], -max(abs(c) for q in at for c in q))
    check('smooth: each corner its own normal', all(angle(next(iter(v)), lean(p)) < 1.5 for p, v in at.items()),
          {p: (v, angle(next(iter(v)), lean(p))) for p, v in at.items()})
    # Scaled 3 to 1 along x, the lean along x is a third.
    w = walls(scale=(3, 1, 1))
    tilt = [n for t in w['Smooth']['tris'] for p, n in zip(corners(t), normals(t)) if p[1] == 0 and p[0] > 0]
    check('smooth: a scaled mesh has the scaled surface\'s normals', tilt and all(angle(n, (1, 0, -3)) < 1.5 for n in tilt), tilt)
    check('flat: scaled, still the face normal', all(normals(t) == [(0, 0, -4096)] * 3 for t in w['Lit']['tris']))
    # No normal ever comes out as nothing, which would leave the triangle dark.
    w = walls(scale=(1, 1, 0))
    check('scaled to nothing along its normal: still faces -z', all(n[2] < -4000 for k in ('Lit', 'Smooth') for t in w[k]['tris'] for n in normals(t)[:1]),
          [normals(t) for t in w['Smooth']['tris']])
    w = walls(smoothNormals=True, wall=model('sheet', sheet=True))
    check('smooth normals of a two-sided sheet: each side keeps one', len(w['Smooth']['tris']) == 16 and
          all(math.hypot(*n) > 4000 for t in w['Smooth']['tris'] for n in normals(t)), [normals(t) for t in w['Smooth']['tris']])
    w = walls(wall=model('tiny', scale=0.001))
    check('flat: a wall of 1 mm squares has its face normal', all(normals(t)[0] == (0, 0, -4096) for t in w['Lit']['tris']))
    # Start active: bit 0 of the object flags. Off keeps the object in the pack
    # with the bit clear; the default sets it.
    _, d_sa = export(lambda s: obj(s, 'Unlit').update(startActive=False))
    objs_sa = read(d_sa)[2]
    check('start active by default -> flag bit 0', all(o['flags'] & 1 for o in objs.values()), {k: hex(o['flags']) for k, o in objs.items()})
    check('startActive off -> exported, bit 0 clear', 'Unlit' in objs_sa and objs_sa['Unlit']['flags'] & 1 == 0, hex(objs_sa.get('Unlit', {}).get('flags', -1)))
    check('startActive off leaves other flags', objs_sa['Unlit']['flags'] | 1 == objs['Unlit']['flags'] and objs_sa['Lit']['flags'] == objs['Lit']['flags'])
    # Hidden: bit 6 of the object flags, and nothing else changes in the pack.
    def hide(s):
        next(c for c in obj(s, 'Unlit')['components'] if c['type'] == 'mesh')['hidden'] = True
    _, d_h = export(hide)
    objs_h = read(d_h)[2]
    check('hidden -> bit 6', objs_h['Unlit']['flags'] == objs['Unlit']['flags'] | 0x40, hex(objs_h['Unlit']['flags']))
    check('one byte of the pack changes', len(d_h) == len(d) and sum(a != b for a, b in zip(d, d_h)) == 1)
    # No runtime lights -> no light table.
    _, d23 = export(lambda s: [comp(s, n).update(runtime=False) for n in ('Red', 'Spare')])
    v, t, o23, l23 = read(d23)
    check('baked-only scene has no light table', t == 0 and not l23, (v, t))
    check('no dynamic flags without runtime lights', all(x['flags'] & 0x30000 == 0 for x in o23.values()))
    r, d = export(many)
    check('cap at 16', len(read(d)[3]) == 16 and 'PS1 holds 16' in r.stderr + r.stdout, (len(read(d)[3]), r.stderr))
    # Only point lights run on the console.
    r, _ = export(lambda s: comp(s, 'Sun').update(runtime=True))
    check('runtime directional refused', r.returncode != 0 and 'point' in r.stderr, r.stderr)
    r, _ = export(lambda s: comp(s, 'Lit').update(dynamicLighting='sometimes'))
    check('unknown dynamicLighting refused', r.returncode != 0, r.stderr)
    r, d = export(lightScene)
    check('light tracks export', r.returncode == 0, r.stderr)
    cs = tracks(d, 84, 88, False)
    check('light track types 14-18', [t['type'] for t in cs] == [14, 15, 16, 17, 18], cs)
    check('light index byte = table index of Spare', all(t['index'] == 1 for t in cs), cs)
    check('light tracks carry no name', all(t['namelen'] == 0 and t['nameoff'] == 0 for t in cs), cs)
    check('position keys sorted, fp12 / gte, y negated',
          [k[1:] for k in cs[0]['keys']] == [(0, round(-0.5 / 100 * 4096), 0),
                                            (round(1 / 100 * 4096), round(-2 / 100 * 4096), round(-3 / 100 * 4096))] and
          [k[0] & 0x1FFF for k in cs[0]['keys']] == [0, 30], cs[0])
    check('colour keys 0..255', cs[1]['keys'][0][1:] == (255, 51, 0), cs[1])
    check('intensity key 4.12', cs[2]['keys'][0][1:] == (6144, 0, 0), cs[2])
    check('radius key fp12 / gte, negative -> 0', [k[1] for k in cs[3]['keys']] == [round(4 / 100 * 4096), 0], cs[3])
    check('enabled keys 0/1', [k[1] for k in cs[4]['keys']] == [1, 0], cs[4])
    an = tracks(d, 104, 108, True)
    check('animation light track indexes Red', [(t['type'], t['index']) for t in an] == [(16, 0)], an)
    check('animation intensity keys', [k[1] for k in an[0]['keys']] == [0, 8192], an)
    r, _ = export(lambda s: lightScene(s, 'Nope'))
    check('unknown light target refused', r.returncode != 0 and "no runtime point light named 'Nope'" in r.stderr, r.stderr)
    r, _ = export(lambda s: lightScene(s, 'Sun'))
    check('baked light target refused', r.returncode != 0 and "'Sun'" in r.stderr, r.stderr)
    r, _ = export(lambda s: (lightScene(s), comp(s, 'Spare').update(runtime=False)))
    check('light switched to baked refused', r.returncode != 0 and "'Spare'" in r.stderr, r.stderr)
    r, d = export(lambda s: lightScene(s, intensity=9))
    check('intensity over 8 clamps with a warning',
          r.returncode == 0 and tracks(d, 84, 88, False)[2]['keys'][0][1] == 32767 and 'clamped to 8' in r.stderr + r.stdout,
          r.stderr)
