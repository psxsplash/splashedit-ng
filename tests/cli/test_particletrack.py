# Export particles/particles.scene (Fountain is emitter 0, Sparks 1) with a
# particle track in a cutscene and in an animation, both on Sparks, and read
# the pack back the way psxsplash's splashpack.cpp does: track type 24, no
# target name, the fourth byte is the emitter's index in the particle table,
# and each key holds the action and a burst's count, written as Step.
import json, os, struct, subprocess
from support import TESTS as here
from support.splashpack import cstr, field

PROJECT = os.path.join(here, 'particles')


def absolutise(s):
    for o in s['objects']:
        for c in o['components']:
            if c['type'] == 'mesh':
                c['mesh'] = os.path.join(PROJECT, c['mesh'])
                for m in c['materials']:
                    m['texture'] = os.path.join(PROJECT, m['texture'])
            if c['type'] == 'script':
                c['lua'] = os.path.join(PROJECT, c['lua'])
    for sh in s['spriteSheets']:
        sh['texture'] = os.path.join(PROJECT, sh['texture'])
    s['settings']['script'] = os.path.join(PROJECT, s['settings']['script'])


def emitters(d):
    """The particle table's names in table order (v32, offset at byte 168)."""
    table, = struct.unpack_from('<I', d, 168)
    count, = struct.unpack_from('<H', d, table)
    return [cstr(d, struct.unpack_from('<I', d, table + 4 + i * 76)[0]) for i in range(count)]


def tracks(d, animation):
    n = field(d, 'animationCount' if animation else 'cutsceneCount')
    table = field(d, 'animationTableOffset' if animation else 'cutsceneTableOffset')
    out = []
    for i in range(n):
        doff, = struct.unpack_from('<I', d, table + i * 12)
        ntr, = struct.unpack_from('<B', d, doff + 2)
        troff, = struct.unpack_from('<I', d, doff + 4)
        for t in range(ntr):
            typ, nk, tnl, idx, tnoff, kfoff = struct.unpack_from('<BBBBII', d, troff + t * 12)
            keys = [struct.unpack_from('<Hhhh', d, kfoff + k * 8) for k in range(nk)]
            out.append(dict(type=typ, index=idx, namelen=tnl, nameoff=tnoff,
                            keys=[(k[0] & 0x1FFF, k[0] >> 13, k[1:]) for k in keys]))
    return out


def key(f, v, interp='linear'):
    return {'frame': f, 'value': v, 'interp': interp}


def particleScene(s, target='Sparks'):
    # Keys out of order on purpose: the pack sorts them. The play key says
    # linear and a count; the pack writes Step and no count.
    s['cutscenes'] = [{'name': 'Pop', 'durationFrames': 60, 'audioEvents': [], 'tracks': [
        {'type': 'particle', 'target': target, 'keyframes': [
            key(30, [2, 12, 0]), key(5, [1, 9, 0]), key(50, [0, 0, 0]), key(55, [3, 0, 0])]}]}]
    s['animations'] = [{'name': 'Puff', 'durationFrames': 20, 'tracks': [
        {'type': 'particle', 'target': target, 'keyframes': [key(4, [2, 5, 0], 'step')]}]}]


def test_particletrack(cli, tmp_path, check):
    tmp = str(tmp_path)
    base = json.load(open(os.path.join(PROJECT, 'particles.scene')))

    def export(edit=lambda s: None):
        s = json.loads(json.dumps(base))
        absolutise(s)
        edit(s)
        path = os.path.join(tmp, 'p.scene')
        json.dump(s, open(path, 'w'))
        out = os.path.join(tmp, 'p.splashpack')
        if os.path.exists(out):
            os.remove(out)
        r = subprocess.run([cli, 'export', path, '-o', out], capture_output=True, text=True)
        return r, (open(out, 'rb').read() if r.returncode == 0 else b'')

    r, d = export(particleScene)
    check('export', r.returncode == 0, r.stderr)
    names = emitters(d)
    check('particle table: Fountain 0, Sparks 1', names == ['Fountain', 'Sparks'], names)
    cs = tracks(d, False)
    check('one cutscene track, type 24', [t['type'] for t in cs] == [24], cs)
    check('index byte = table index of Sparks', all(t['index'] == names.index('Sparks') == 1 for t in cs), cs)
    check('particle track carries no name', all(t['namelen'] == 0 and t['nameoff'] == 0 for t in cs), cs)
    check('keys sorted, Step, action and burst count',
          cs[0]['keys'] == [(5, 1, (1, 0, 0)), (30, 1, (2, 12, 0)), (50, 1, (0, 0, 0)), (55, 1, (3, 0, 0))], cs[0]['keys'])
    an = tracks(d, True)
    check('animation particle track indexes Sparks', [(t['type'], t['index']) for t in an] == [(24, 1)], an)
    check('animation burst key', an[0]['keys'] == [(4, 1, (2, 5, 0))], an)

    # Targeting the first emitter writes 0: the byte follows the target.
    r, d = export(lambda s: particleScene(s, 'Fountain'))
    check('Fountain -> index 0', r.returncode == 0 and [t['index'] for t in tracks(d, False)] == [0], r.stderr)

    # Errors replace tracks the engine would ignore.
    r, _ = export(lambda s: particleScene(s, 'Nope'))
    check('unknown emitter refused', r.returncode != 0 and "no particle emitter named 'Nope'" in r.stderr, r.stderr)
    r, _ = export(lambda s: particleScene(s, 'Crate'))
    check('object without an emitter refused', r.returncode != 0 and "no particle emitter named 'Crate'" in r.stderr, r.stderr)

    def off(s):
        particleScene(s)
        next(o for o in s['objects'] if o['name'] == 'Sparks')['active'] = False
    r, _ = export(off)
    check('switched off emitter refused', r.returncode != 0 and "'Sparks' is switched off" in r.stderr, r.stderr)

    def badAction(s):
        particleScene(s)
        s['cutscenes'][0]['tracks'][0]['keyframes'][0]['value'][0] = 4
    r, _ = export(badAction)
    check('action outside 0..3 refused', r.returncode != 0 and 'action 4' in r.stderr, r.stderr)
