# A Hit box: its record in the splashpack's collider table (collisionType 0, the
# groups, the shape), the game object it makes of an object without a mesh, and
# what the scene file keeps.
import json, os, struct, subprocess


def thing(name, position, scale=1.0, **box):
    return {'name': name, 'active': True,
            'transform': {'position': position, 'rotation': [0.0, 0.0, 0.0, 1.0], 'scale': [scale] * 3},
            'components': [dict({'type': 'hitbox'}, **box)], 'children': []}


def colliders(d):
    version, nlua, ngo = struct.unpack_from('<HHH', d, 2)
    assert 25 <= version <= 27, version
    count, = struct.unpack_from('<H', d, 12)
    p = 156 + nlua * 8 + ngo * 92
    return [struct.unpack_from('<6iBBHBBH', d, p + i * 32) for i in range(count)], ngo


def test_hitbox(cli, tmp_path, check, courtyard_copy):
    tmp = str(tmp_path)
    court = courtyard_copy(os.path.join(tmp, 'courtyard'))
    base = json.load(open(os.path.join(court, 'courtyard.scene')))

    def export(*things):
        s = json.loads(json.dumps(base))
        s['objects'] += things
        src = os.path.join(court, 't.scene')
        json.dump(s, open(src, 'w'))
        out = os.path.join(tmp, 't.splashpack')
        r = subprocess.run([cli, 'export', src, '-o', out], capture_output=True, text=True)
        return src, r, open(out, 'rb').read() if r.returncode == 0 else None

    src, r, plain = export()
    check('export without', r.returncode == 0, r.stderr)
    before, objects = colliders(plain)
    src, r, d = export(
        thing('Shot', [2.0, 3.0, 4.0], groups=['B'], hits=['A', 'G', 'player'], shape='sphere', size=[2.0, 9.0, 9.0]),
        thing('Enemy', [0.0, 0.0, 0.0], scale=2.0, groups=['A', 'C'], hits=[], shape='cylinder', center=[0.0, 1.0, 0.0], size=[1.0, 2.0, 1.0]),
        thing('Bare', [0.0, 0.0, 0.0]))
    check('export', r.returncode == 0, r.stderr)
    if r.returncode:
        check.stop()
    after, count = colliders(d)
    recs = after[len(before):]
    check('the colliders come first, as they were', after[:len(before)] == before, after)
    check('each is a game object of its own', count == objects + 3 and [t[8] for t in recs] == [objects, objects + 1, objects + 2], recs)
    check('type 0, groups, hits, shape', [(t[6], t[7], t[9], t[10], t[11]) for t in recs] ==
          [(0, 2, 0xC1, 1, 0), (0, 5, 0, 2, 0), (0, 0, 0, 0, 0)], recs)
    m = (recs[0][3] - recs[0][0]) / 2.0  # 1 m
    metres = [[v / m for v in t[:6]] for t in recs]
    near = lambda got, want: all(abs(g - w) < 0.03 for g, w in zip(got, want))  # an fp12 step at 100 a metre is 0.025
    check('sphere of diameter x around its object', near(metres[0], [1, -4, 3, 3, -2, 5]), metres[0])
    check('centre and scale', near(metres[1], [-1, -4, -1, 1, 0, 1]), metres[1])
    check('a 1 m box without a size', near(metres[2], [-0.5, -0.5, -0.5, 0.5, 0.5, 0.5]), metres[2])

    dst = os.path.join(tmp, 't2.scene')
    r = subprocess.run([cli, 'resave', src, dst], capture_output=True, text=True)
    saved = [c for o in json.load(open(dst))['objects'] for c in o['components'] if c['type'] == 'hitbox'] if r.returncode == 0 else r.stderr
    check('resave keeps it', saved[:2] == [
        {'type': 'hitbox', 'center': [0.0, 0.0, 0.0], 'size': [2.0, 9.0, 9.0], 'groups': ['B'], 'hits': ['A', 'G', 'player'], 'shape': 'sphere'},
        {'type': 'hitbox', 'center': [0.0, 1.0, 0.0], 'size': [1.0, 2.0, 1.0], 'groups': ['A', 'C'], 'hits': [], 'shape': 'cylinder'}], saved)

    for key, name in (('groups', 'player'), ('hits', 'H')):
        r = export(thing('Shot', [0.0, 0.0, 0.0], **{key: [name]}))[1]
        check('no group %s in %s' % (name, key), r.returncode != 0 and "'%s'" % name in r.stderr, r.stderr)

    r = export(*[thing('T%d' % i, [0.0, 0.0, 0.0], groups=['A']) for i in range(129)])[1]
    text = r.stdout + r.stderr
    check('more than the engine holds is a warning', r.returncode == 0 and '129 hit boxes' in text and '128' in text, text)
