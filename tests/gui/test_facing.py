# A mesh that faces the camera, in the editor. A red quad whose front is +Z
# stands with its back to the Scene view's starting camera, so nothing of it
# shows (the console culls it). Picking Upright from the mesh inspector's Face
# camera menu turns it: red shows, and still does with the view turned most of
# the way round, about as wide, where a click on it selects it. Looked at from
# well above, Upright leans away and Full is still square to the view. The scene saves "facing":
# "full", and splashpack-cli exports flag bits 18 and 19 as 2.
import json, os, re, struct, subprocess, tempfile
from support.editor import launch
from support.png import read_png_rgb as read_png, write_png_px as write_png
from support.script import W


def project():
    root = tempfile.mkdtemp()
    os.makedirs(os.path.join(root, 'meshes'))
    os.makedirs(os.path.join(root, 'textures'))
    write_png(os.path.join(root, 'textures', 'red.png'), 16, 16, lambda x, y: (255, 0, 0, 255))
    json.dump({'format': 'splashedit-ng/mesh', 'version': 1,
               'positions': [2, 0, 0, -2, 0, 0, 2, 4, 0, -2, 4, 0], 'normals': [0, 0, 1] * 4,
               'uv': [0, 0, 1, 0, 0, 1, 1, 1], 'submeshes': [[0, 1, 3, 0, 3, 2]]},
              open(os.path.join(root, 'meshes', 'sign.mesh'), 'w'))
    sign = {'name': 'Sign', 'active': True,
            'transform': {'position': [0, 0, 0], 'rotation': [0, 0, 0, 1], 'scale': [1, 1, 1]},
            'components': [{'type': 'mesh', 'mesh': 'meshes/sign.mesh', 'bitDepth': 16, 'vertexColors': 'flat',
                            'materials': [{'texture': 'textures/red.png', 'color': [1, 1, 1, 1]}]}], 'children': []}
    json.dump({'format': 'splashedit-ng/scene', 'version': 1,
               'settings': {'gteScaling': 100.0, 'sceneType': 'exterior', 'networkId': '',
                            'fog': {'enabled': False, 'color': [0.1, 0.7, 0.2], 'density': 5}},
               'objects': [sign]}, open(os.path.join(root, 'a.scene'), 'w'), indent=1)
    return root


def red_box(path, view):
    """Red pixels in the Scene view (below its toolbars, above its chips): how many, how wide, their middle,
    and how much of the box around them they fill."""
    _, _, rows = read_png(path)
    xs, ys, n = [], [], 0
    for y in range(view[1] + 60, view[3] - 50):
        for x in range(view[0] + 4, view[2] - 4):
            p = rows[y][3 * x:3 * x + 3]
            if p[0] > 150 and p[1] < 70 and p[2] < 70:
                n += 1
                xs.append(x)
                ys.append(y)
    if not n: return 0, 0, None, 0
    return n, max(xs) - min(xs), (sum(xs) // n, sum(ys) // n), n / ((max(xs) - min(xs) + 1) * (max(ys) - min(ys) + 1))


def test_facing(editor, keep, check):
    root = project()
    scene = os.path.join(root, 'a.scene')
    cli = os.path.join(os.path.dirname(editor), 'cli', 'splashpack-cli')
    png = lambda n: os.path.join(root, n + '.png')
    base = [editor, '--size', '1600x960', '--project', root, '--no-overlays', '--clean']

    def run(args, last):
        r = launch(base + args + ['--move', '760,940'] + W(5) + ['--screenshot', last], timeout=600)
        lines = (r.stdout + r.stderr).splitlines()
        rects = {}
        for l in lines:
            m = re.match(r'control (\S+(?: \S+)*) at (-?\d+),(-?\d+) (-?\d+),(-?\d+)$', l)
            if m: rects[m.group(1)] = tuple(int(v) for v in m.groups()[1:])
        return r.returncode, rects, [l for l in lines if not l.startswith('control ')]

    def pick(name):
        return ['--scroll-to', '@obj.facing'] + W(5) + ['--click', '@obj.facing'] + W(5) + ['--click', '@obj.facing/' + name] + W(10) + \
               ['--move', '760,940'] + W(5)

    rc, rects, out = run(['--select', 'Sign'] + W(20) + ['--shot', png('off')] + pick('Upright') + ['--shot', png('up')] +
                         ['--key', 'ctrl+s'] + W(10), png('end'))
    view = rects.get('vp.view')
    check('the editor ran', rc == 0 and bool(view) and os.path.exists(png('end')), (rc, out[-10:]))
    missing = [l for l in out if 'no such control drawn' in l]
    check('every control the script names was drawn', not missing, missing)
    if not view: return
    off, up = red_box(png('off'), view), red_box(png('up'), view)
    check('placed with its back to the view it does not show', off[0] == 0, off)
    check('Upright turns it to the view', up[0] > 5000, up)
    saved = json.load(open(scene))['objects'][0]
    check('the saved mesh faces upright, its rotation untouched', saved['components'][0].get('facing') == 'upright' and
          saved['transform']['rotation'] == [0, 0, 0, 1], saved)

    # Turned about 150 degrees (0.008 radians a pixel), then a click where it is.
    cx, cy = (view[0] + view[2]) // 2, (view[1] + view[3]) // 2
    orbit = lambda x0, y0, x1, y1: ['--keydown', 'alt', '--drag', '%d,%d,%d,%d,0' % (x0, y0, x1, y1), '--keyup', 'alt'] + W(5)
    turn = orbit(cx - 160, cy + 150, cx + 167, cy + 150) + ['--move', '760,940'] + W(5)
    rc, _, out = run(W(20) + turn, png('round'))
    r = red_box(png('round'), view)
    check('it follows the view round, as wide as before', r[0] > 5000 and abs(r[1] - up[1]) < 0.15 * up[1], (up, r))
    if r[2]:
        rc, rects2, out = run(W(20) + turn + ['--click', '%d,%d' % r[2]] + W(10), png('picked'))
        check('a click on it there selects it', 'obj.facing' in rects2, sorted(k for k in rects2 if k.startswith('obj.'))[:10])

    # From well above: Full lies back with the camera, a rectangle; Upright runs together downwards.
    above = orbit(cx, cy - 40, cx, cy + 40) + ['--move', '760,940'] + W(5)
    rc, _, out = run(['--select', 'Sign'] + W(20) + above + ['--shot', png('above')] + pick('Full') + ['--key', 'ctrl+s'] + W(10), png('full'))
    a, f = red_box(png('above'), view), red_box(png('full'), view)
    check('from above, Full is square to the view and Upright is not', 0.1 < a[3] < 0.93 and f[3] > 0.98, (a, f))
    saved = json.load(open(scene))['objects'][0]
    check('the saved mesh faces fully', saved['components'][0].get('facing') == 'full', saved)
    pack = os.path.join(root, 'out.splashpack')
    e = subprocess.run([cli, 'export', scene, '-o', pack], capture_output=True, text=True)
    d = open(pack, 'rb').read() if e.returncode == 0 else b''
    check('the scene exports', len(d) > 250, (len(d), e.stdout + e.stderr))
    if len(d) > 250:
        version, nlua = struct.unpack_from('<HH', d, 2)
        header = {23: 144, 24: 148, 28: 160, 29: 164, 30: 168, 31: 168, 32: 172, 33: 176, 34: 176}.get(version, 156)
        flags = struct.unpack_from('<I', d, header + 8 * nlua + 56)[0]
        check('its flags say Full', flags >> 18 & 3 == 2, (version, hex(flags)))
