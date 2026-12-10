# The Scene view culls back faces as psxsplash does (#386), and draws
# wireframe on request. A fresh project with two 4 x 4 quads made of the same
# corners in the same order, side by side at z = 0: Front (red) with its
# normals toward the camera (-Z), Back (blue) with them away (+Z). The
# exporter turns each triangle to agree with its normals and the console's
# NCLIP draws the ones clockwise on screen, so in game Front shows and Back
# does not. By default (`scene view: cull back faces on, wireframe off`) the
# viewport shows red and no blue; with the toolbar's vp.cull clicked, or
# --no-cull, both; clicked twice, red only again. vp.wire draws the edges: far
# fewer red pixels than the filled quad, still no blue.
import json, os, re, struct, subprocess, tempfile, zlib
from support.editor import ENV, launch
from support.png import read_png_rgb as read_png


GREEN = (0x20, 0xc0, 0x40)


def write_png(path, w, h, px):
    """8-bit RGBA PNG; px(x, y) -> (r, g, b, a), y = 0 the top row."""
    raw = b''.join(b'\0' + bytes(c for x in range(w) for c in px(x, y)) for y in range(h))
    chunk = lambda k, d: struct.pack('>I', len(d)) + k + d + struct.pack('>I', zlib.crc32(k + d) & 0xffffffff)
    open(path, 'wb').write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 6, 0, 0, 0)) +
                           chunk(b'IDAT', zlib.compress(raw)) + chunk(b'IEND', b''))



def project():
    """A temp project: cull.scene with Front (red, normals -Z) at x = -3 and
    Back (blue, normals +Z) at x = 3, on a green background."""
    root = tempfile.mkdtemp()
    os.makedirs(os.path.join(root, 'meshes'))
    os.makedirs(os.path.join(root, 'textures'))
    objects = []
    for name, nz, colour, x in (('Front', -1, (255, 0, 0, 255), -3), ('Back', 1, (0, 0, 255, 255), 3)):
        write_png(os.path.join(root, 'textures', name + '.png'), 16, 16, lambda px, py, c=colour: c)
        mesh = {'format': 'splashedit-ng/mesh', 'version': 1,
                'positions': [-2, -2, 0, 2, -2, 0, 2, 2, 0, -2, 2, 0],
                'normals': [0, 0, nz] * 4,
                'uv': [0, 0, 1, 0, 1, 1, 0, 1],
                'submeshes': [[0, 1, 2, 0, 2, 3]]}
        json.dump(mesh, open(os.path.join(root, 'meshes', name + '.mesh'), 'w'), indent=1)
        objects.append({'name': name, 'active': True,
                        'transform': {'position': [x, 0, 0], 'rotation': [0, 0, 0, 1], 'scale': [1, 1, 1]},
                        'components': [{'type': 'mesh', 'mesh': 'meshes/' + name + '.mesh', 'bitDepth': 16, 'vertexColors': 'flat',
                                        'materials': [{'texture': 'textures/' + name + '.png', 'color': [1, 1, 1, 1]}]}],
                        'children': []})
    scene = {'format': 'splashedit-ng/scene', 'version': 1,
             'settings': {'gteScaling': 100.0, 'sceneType': 'exterior', 'networkId': '',
                          'fog': {'enabled': False, 'color': [c / 255 for c in GREEN], 'density': 5}},
             'objects': objects}
    json.dump(scene, open(os.path.join(root, 'cull.scene'), 'w'), indent=1)
    return root


def test_cull(editor, keep, check):
    keep_shot = keep
    def run(root, shot, args):
        """The editor on `root` with `args`, the pointer parked on the status
    bar: (last `scene view:` line, share of red and of blue viewport pixels)."""
        cmd = [editor, '--size', '1600x960', '--project', root, '--no-overlays', '--clean', '--wait', '10'] + args + \
              ['--move', '760,940', '--wait', '10', '--screenshot', shot]
        r = launch(cmd, timeout=300)
        lines = (r.stdout + r.stderr).strip().splitlines()
        rects = {}
        for l in lines:
            m = re.match(r'control (\S+(?: \S+)*) at (-?\d+),(-?\d+) (-?\d+),(-?\d+)$', l)
            if m: rects[m.group(1)] = tuple(int(v) for v in m.groups()[1:])
        state = [l for l in lines if l.startswith('scene view: ')]
        for l in lines:
            if l.startswith('@'): print('editor: ' + l)  # a scripted control it could not find
        v = rects.get('vp.view')
        if not v or not os.path.exists(shot): return (state[-1] if state else None), None, None
        _, _, rows = read_png(shot)
        n = red = blue = 0
        # Below the floating toolbars, above the bottom chips.
        for y in range(v[1] + 60, v[3] - 50, 2):
            for x in range(v[0] + 4, v[2] - 4, 2):
                p = rows[y][3 * x:3 * x + 3]
                n += 1
                red += p[0] > 160 and p[1] < 80 and p[2] < 80
                blue += p[2] > 160 and p[0] < 80 and p[1] < 80
        return (state[-1] if state else None), red / max(n, 1), blue / max(n, 1)

    root = project()
    CLICK = lambda c: ['--click', '@' + c, '--wait', '10']
    shot = keep_shot or os.path.join(root, 'default.png')
    state, red, blue = run(root, shot, [])
    check('cull back faces is on by default, wireframe off', state == 'scene view: cull back faces on, wireframe off', state)
    check('the quad facing the camera shows', red is not None and red > 0.02, red)
    check('the quad facing away is culled', blue is not None and blue < 0.0005, blue)
    filled = red or 0

    state, red, blue = run(root, os.path.join(root, 'off.png'), CLICK('vp.cull'))
    check('vp.cull turns culling off', state == 'scene view: cull back faces off, wireframe off', state)
    check('with culling off both quads show', red is not None and red > 0.02 and blue > 0.02, (red, blue))

    state, red, blue = run(root, os.path.join(root, 'again.png'), CLICK('vp.cull') + CLICK('vp.cull'))
    check('vp.cull twice turns it back on', state == 'scene view: cull back faces on, wireframe off', state)
    check('back on, the quad facing away is culled again', red is not None and red > 0.02 and blue < 0.0005, (red, blue))

    state, red, blue = run(root, os.path.join(root, 'nocull.png'), ['--no-cull'])
    check('--no-cull starts with culling off', state == 'scene view: cull back faces off, wireframe off', state)
    check('--no-cull shows both quads', red is not None and red > 0.02 and blue > 0.02, (red, blue))

    state, red, blue = run(root, os.path.join(root, 'wire.png'), CLICK('vp.wire'))
    check('vp.wire turns wireframe on', state == 'scene view: cull back faces on, wireframe on', state)
    check('wireframe draws the edges, not the filled quad', red is not None and 0 < red < filled * 0.5, (red, filled))
    check('wireframe keeps the culled quad hidden', blue is not None and blue < 0.0005, blue)

