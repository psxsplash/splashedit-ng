# A Trigger's shape: byte 27 of its record (0 box, 1 sphere, 2 cylinder), over the
# bounds of the shape itself, and what the scene file keeps.
import json, os, struct, subprocess
from support.splashpack import field


def trigger(name, x, **extra):
    return {'name': name, 'active': True,
            'transform': {'position': [x, 1.0, 0.0], 'rotation': [0.0, 0.0, 0.0, 1.0], 'scale': [1.0, 1.0, 1.0]},
            'components': [dict({'type': 'trigger', 'size': [2.0, 3.0, 4.0], 'lua': None}, **extra)], 'children': []}


def records(d):
    version, nlua, ngo = struct.unpack_from('<HHH', d, 2)
    assert 25 <= version <= 27, version
    ncol, = struct.unpack_from('<H', d, 12)
    p = 156 + nlua * 8 + ngo * 92 + ncol * 32
    return [struct.unpack_from('<6ihBBHH', d, p + i * 32) for i in range(field(d, 'triggerBoxCount'))]


def test_triggershape(cli, tmp_path, check, courtyard_copy):
    tmp = str(tmp_path)
    court = courtyard_copy(os.path.join(tmp, 'courtyard'))
    base = json.load(open(os.path.join(court, 'courtyard.scene')))

    def write(*triggers):
        s = json.loads(json.dumps(base))
        s['objects'] += triggers
        path = os.path.join(court, 't.scene')
        json.dump(s, open(path, 'w'))
        return path

    src = write(trigger('A', 0.0), trigger('B', 0.0, shape='sphere'), trigger('C', 0.0, shape='cylinder'), trigger('D', 0.0, shape='box'))
    out = os.path.join(tmp, 't.splashpack')
    r = subprocess.run([cli, 'export', src, '-o', out], capture_output=True, text=True)
    check('export', r.returncode == 0, r.stderr)
    if r.returncode:
        check.stop()
    recs = records(open(out, 'rb').read())
    check('shape byte', [t[8] for t in recs] == [0, 1, 2, 0], recs)
    size = [tuple(t[3 + a] - t[a] for a in range(3)) for t in recs]
    m = size[1][0]  # 2 m
    near = lambda got, want: all(abs(g - w) <= 2 for g, w in zip(got, want))
    check('box bounds: the size', near(size[0], (m, m * 1.5, m * 2)), size)
    check('sphere bounds: a cube of diameter x', near(size[1], (m, m, m)), size)
    check('cylinder bounds: diameter x, height y', near(size[2], (m, m * 1.5, m)), size)

    dst = os.path.join(tmp, 't2.scene')
    r = subprocess.run([cli, 'resave', src, dst], capture_output=True, text=True)
    saved = [c.get('shape') for o in json.load(open(dst))['objects'] for c in o['components'] if c['type'] == 'trigger'] if r.returncode == 0 else r.stderr
    check('resave keeps the shapes', saved == [None, 'sphere', 'cylinder', 'box'], saved)

    r = subprocess.run([cli, 'export', write(trigger('A', 0.0, shape='cone')), '-o', out], capture_output=True, text=True)
    check('an unknown shape is refused by name', r.returncode != 0 and "'cone'" in r.stderr, r.stderr)
