# Levels of detail in the editor: an object whose mesh is a 20 x 20 wall. "Make
# a simpler one" in its inspector adds a level of half the triangles or fewer, a
# file in lods/, and a second press a second one twice as far. With the level's
# "No texture" on, the Scene view shows it as one colour from far away, the
# wall's own half red, half black mesh from close by, and the scene saves and
# exports with them (splashpack v36, one record of three versions).
import json, os, re, struct, subprocess, tempfile
from support.editor import launch
from support.pixels import region
from support.png import read_png_rgb, write_png_rgb_px
from support.script import W, click_inview, typed_inview


def wall(n, size):
    at = [(x * size / n - size / 2, y * size / n) for y in range(n + 1) for x in range(n + 1)]
    tris = []
    for y in range(n):
        for x in range(n):
            a = y * (n + 1) + x
            tris += [a, a + n + 1, a + 1, a + 1, a + n + 1, a + n + 2]
    return {'format': 'splashedit-ng/mesh', 'version': 1, 'positions': [c for x, y in at for c in (x, y, 0)],
            'normals': [0, 0, -1] * len(at), 'uv': [c for x, y in at for c in ((x + size / 2) / size, y / size)], 'submeshes': [tris]}


def test_lod(editor, keep, check):
    cli = os.path.join(os.path.dirname(editor), 'cli', 'splashpack-cli')
    root = tempfile.mkdtemp()
    proj = os.path.join(root, 'p')
    for d in ('meshes', 'textures'): os.makedirs(os.path.join(proj, d))
    json.dump(wall(20, 4), open(os.path.join(proj, 'meshes', 'wall.mesh'), 'w'))
    write_png_rgb_px(os.path.join(proj, 'textures', 'halves.png'), 32, 32, lambda x, y: (255, 0, 0) if x < 16 else (0, 0, 0))
    scene = os.path.join(proj, 'a.scene')
    json.dump({'format': 'splashedit-ng/scene', 'version': 1, 'settings': {'fog': {'enabled': False, 'color': [0.5, 0.5, 0.6], 'density': 5}, 'edgeFade': False}, 'objects': [
        {'name': 'Wall', 'active': True, 'transform': {'position': [0, 0, 0], 'rotation': [0, 0, 0, 1], 'scale': [1, 1, 1]},
         'components': [{'type': 'mesh', 'mesh': 'meshes/wall.mesh', 'materials': [{'texture': 'textures/halves.png', 'color': [1, 1, 1, 1]}],
                         'bitDepth': 8, 'vertexColors': 'flat', 'flatColor': [128, 128, 128]}], 'children': []}]}, open(scene, 'w'))

    def run(args, png):
        cmd = [editor, '--size', '1600x960', '--project', proj, '--scene', scene, '--select', 'Wall'] + W(30) + \
              ['--wait-export', '--move', '800,400'] + W(3) + args + ['--screenshot', png]
        r = launch(cmd, timeout=600)
        lines = (r.stdout + r.stderr).splitlines()
        rects = {}
        for l in lines:
            m = re.match(r'control (\S+(?: \S+)*) at (-?\d+),(-?\d+) (-?\d+),(-?\d+)$', l)
            if m: rects[m.group(1)] = tuple(int(v) for v in m.groups()[1:])
        return r.returncode, rects, [l for l in lines if not l.startswith('control ')]

    far = keep or os.path.join(root, 'far.png')
    near = os.path.join(root, 'near.png')
    rc, rects, out = run(['--key', 'f'] + W(10) + click_inview('obj.lodmake') + W(10) + click_inview('obj.lodmake') + W(10) +
                         typed_inview('obj.lod.1.from', '12') + click_inview('obj.lod.1.flat') + typed_inview('obj.lod.2.from', '4000') +
                         ['--key', 'ctrl+s'] + W(10) + ['--wait-export', '--shot', near, '--wheel', '800,400,-8'] + W(20), far)
    check('the editor ran to its screenshot', rc == 0 and os.path.exists(far) and os.path.exists(near), out[-10:])
    missing = [l for l in out if 'no such control drawn' in l]
    check('every control the script names was drawn', not missing, missing)
    files = sorted(os.listdir(os.path.join(proj, 'lods'))) if os.path.isdir(os.path.join(proj, 'lods')) else []
    mesh = json.load(open(scene))['objects'][0]['components'][0]
    lods = mesh.get('lods', [])
    check('two levels saved, their distances as typed (at most the farthest the engine looks)', [l.get('from') for l in lods] == [12, 799], lods)
    check('only the first without its texture', [l.get('untextured') for l in lods] == [True, None], lods)
    check('each is a file of its own in lods/', len(files) == 2 and sorted('lods/' + f for f in files) == sorted(l['mesh'] for l in lods),
          (files, lods))
    tris = [sum(map(len, json.load(open(os.path.join(proj, l['mesh'])))['submeshes'])) // 3 for l in lods]
    check('each has half the triangles of the one before or fewer', len(tris) == 2 and tris[0] <= 400 and tris[1] * 2 <= tris[0], tris)
    shown = [l for l in out if l.startswith('scene view: levels of detail')]
    check('the Scene view goes from the mesh to level 1', shown[-1:] == ['scene view: levels of detail Wall 1'] and
          'scene view: levels of detail Wall 0' in shown, shown)

    def halves(png):
        """Red and dark pixels in the middle of the scene view, away from its toolbars."""
        x0, y0, x1, y1 = rects['vp.view']
        w, h = (x1 - x0) // 4, (y1 - y0) // 4
        iw, ih, rows = read_png_rgb(png)
        px = region((iw, ih, 3, rows), x0 + w, y0 + h, x1 - w, y1 - h)
        return sum(p[0] - max(p[1:]) > 30 for p in px), sum(max(p) < 100 for p in px)
    if 'vp.view' in rects and os.path.exists(far) and os.path.exists(near):
        a, b = halves(near), halves(far)
        print('red and dark pixels near', a, 'far', b)
        check('close by it is half red, half black', min(a) > 5000, a)
        check('far away red all over', b[0] > 1000 and b[1] < 20, b)

    pack = os.path.join(root, 'out.splashpack')
    e = subprocess.run([cli, 'export', scene, '-o', pack], capture_output=True, text=True)
    d = open(pack, 'rb').read() if e.returncode == 0 else b''
    if len(d) > 180:
        table = struct.unpack_from('<I', d, 176)[0]
        check('the export has one record of three versions', struct.unpack_from('<H', d, 2)[0] == 36 and
              struct.unpack_from('<H', d, table)[0] == 1 and struct.unpack_from('<4H2B', d, table + 4) == (0, 1, 2, 0, 3, 0), table)
    else:
        check('the export has one record of three versions', False, e.stdout + e.stderr)
