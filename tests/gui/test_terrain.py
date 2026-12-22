# Terrain sculpting and painting in the editor, driven through the GUI. The
# fixture is a 32 x 32 cell, 40 m terrain ("Ground", flat, layer 1 stone,
# layer 2 brick) with a player on it. With Ground selected the Scene view
# shows the terrain tool row (vp.terrain.raise ... vp.terrain.paint); a drag
# over the terrain (vp.view) applies the tool every frame, and the whole
# stroke is one undo step. Under scripted runs the editor prints
#   terrain: tool <raise|lower|smooth|flatten|paint|off>
#   terrain: stroke <tool> steps N         (applications that changed the grid)
#   terrain: <name> res N size X Z tris T hmin .. hmax .. hsum S layers a,b brush L
# and the status bar's statusbar: tris used/2000 band line. Ctrl+S writes the
# grid back to terrain/ground.terrain (SPTR v1), which the test reads.
#   1. A raise drag and a paint drag (brick picked with obj.tpaint.1): the
#      saved file is higher in the middle and has brick cells; the brush ring
#      shows in the screenshot (overlays off, so only the ring is that green).
#   2. A raise drag then Ctrl+Z: the saved file is the fixture again.
#   3. Resolution typed to 20: the grid takes the nearest multiple of 16, so
#      the triangle meter reads 512 and the file is 16.
#   4. Texture repeat 6 becomes 8, the detail distance 24 draws more triangles,
#      and Export as a mesh counts every triangle of the 32 x 32 cells.
import json, os, re, shutil, struct, subprocess, tempfile
from support import TESTS as here
from support.editor import ENV, launch
from support.png import read_png_rgb as png_rgb
from support.script import W


RING = (0x8f, 0xbf, 0x5a)


def read_terrain(path):
    b = open(path, 'rb').read()
    assert b[:4] == b'SPTR', b[:4]
    version, n = struct.unpack('<II', b[4:12])
    nv = (n + 1) * (n + 1)
    return n, list(struct.unpack('<%df' % nv, b[12:12 + nv * 4])), list(b[12 + nv * 4:])


def strokes(lines, tool):
    return [int(m.group(1)) for m in (re.match(r'terrain: stroke %s steps (\d+)$' % tool, l) for l in lines) if m]


def last_grid_line(lines):
    g = [l for l in lines if l.startswith('terrain: Ground ')]
    return g[-1] if g else ''


def test_terrain(editor, keep, check):
    example = os.path.join(here, '..', 'examples', 'courtyard')
    N, SIZE = 32, 40.0

    def fixture():
        project = os.path.join(tempfile.mkdtemp(), 'ground')
        os.makedirs(os.path.join(project, 'terrain'))
        os.makedirs(os.path.join(project, 'textures'))
        for t in ('stone.png', 'brick.png'):
            shutil.copy(os.path.join(example, 'textures', t), os.path.join(project, 'textures', t))
        with open(os.path.join(project, 'terrain', 'ground.terrain'), 'wb') as f:
            f.write(b'SPTR' + struct.pack('<II', 1, N) + bytes(4 * (N + 1) * (N + 1)) + bytes(N * N))
        court = json.load(open(os.path.join(example, 'courtyard.scene'), encoding='utf-8'))
        lights = [o for o in court['objects'] if o['name'] in ('Sun', 'Fill')]
        ground = {'name': 'Ground', 'active': True, 'transform': {'position': [0, 0, 0], 'rotation': [0, 0, 0, 1], 'scale': [1, 1, 1]},
                  'components': [{'type': 'mesh', 'mesh': '', 'materials': [{'texture': 'textures/stone.png', 'color': [1, 1, 1, 1]},
                                                                            {'texture': 'textures/brick.png', 'color': [1, 1, 1, 1]}]},
                                 {'type': 'collider', 'kind': 'static', 'platform': False},
                                 {'type': 'terrain', 'data': 'terrain/ground.terrain', 'sizeX': SIZE, 'sizeZ': SIZE, 'tileCells': 4}],
                  'children': []}
        player = {'name': 'Player Start', 'active': True, 'transform': {'position': [12, 0, 12], 'rotation': [0, 0, 0, 1], 'scale': [1, 1, 1]},
                  'components': [{'type': 'player'}], 'children': []}
        json.dump({'format': 'splashedit-ng/scene', 'version': 1, 'settings': court['settings'], 'objects': [ground, player] + lights},
                  open(os.path.join(project, 'ground.scene'), 'w', encoding='utf-8'), indent=2)
        return project

    def run(name, args):
        """Runs the editor on a fresh fixture with Ground selected and its first
    export done, the scene overlays off, then `args`, then saves; returns the
    saved grid, the printed lines and the screenshot."""
        project = fixture()
        shot = os.path.join(project, name + '.png')
        cmd = [editor, '--size', '1600x960', '--project', project, '--select', 'Ground'] + W(20) + ['--wait-export'] + \
            ['--click', '@vp.gizmos'] + W(3) + args + ['--key', 'ctrl+s'] + W(10) + ['--screenshot', shot]
        r = launch(cmd, timeout=400)
        lines = (r.stdout + r.stderr).strip().splitlines()
        missing = [l for l in lines if 'no such control' in l]
        check(name + ': every control the script names was drawn', not missing, missing)
        return read_terrain(os.path.join(project, 'terrain', 'ground.terrain')), lines, shot

    RAISE = ['--click', '@vp.terrain.raise'] + W(3) + ['--drag', '@vp.view,-60,10,60,0'] + W(10)
    PAINT = ['--click', '@vp.terrain.paint'] + W(3) + ['--scroll-to', '@obj.tpaint.1'] + W(3) + ['--click', '@obj.tpaint.1'] + W(3) + \
        ['--drag', '@vp.view,-40,60,40,60'] + W(10)

    # 1. Sculpt, then paint.
    (n, h, layers), lines, shot = run('sculpt', RAISE + PAINT + ['--move', '@vp.view,0,-20'] + W(10))
    check('the raise tool turns on', 'terrain: tool raise' in lines, [l for l in lines if l.startswith('terrain: tool')])
    check('the raise drag changed the grid', any(s > 0 for s in strokes(lines, 'raise')), strokes(lines, 'raise'))
    check('the paint drag changed the grid', any(s > 0 for s in strokes(lines, 'paint')), strokes(lines, 'paint'))
    check('the saved grid is higher', n == N and max(h) > 0.5 and min(h) >= 0, (n, max(h), min(h)))
    mid = h[(N // 2) * (N + 1) + N // 2]
    check('the raise is around the middle, not at the edges', mid > 0.2 and h[0] == 0 and h[-1] == 0, (mid, h[0], h[-1]))
    check('the saved grid has brick cells', 0 < sum(1 for l in layers if l == 1) < N * N, sum(layers))
    gl = last_grid_line(lines)
    check('the inspector line counts the painted cells', re.search(r'layers \d+,[1-9]\d* brush 1$', gl) is not None, gl)
    w, hh, rows = png_rgb(shot)
    ring = sum(1 for y in range(80, 700) for x in range(280, 1240)
               if all(abs(rows[y][x * 3 + k] - RING[k]) <= 6 for k in range(3)))
    check('the brush ring shows on the terrain', ring > 150, ring)
    if keep: shutil.copy(shot, keep)

    # 2. One stroke, one undo step.
    (n, h, layers), lines, _ = run('undo', RAISE + ['--key', 'ctrl+z'] + W(10))
    check('the stroke took several applications', any(s > 1 for s in strokes(lines, 'raise')), strokes(lines, 'raise'))
    check('one Ctrl+Z takes the whole stroke back', max(h) == 0 and min(h) == 0, (max(h), min(h)))

    # 3. Resolution: resampled, and the triangle meter follows.
    typed = ['--scroll-to', '@obj.tres'] + W(3) + ['--dblclick', '@obj.tres'] + W(3) + ['--key', 'ctrl+a', '--text', '20', '--key', 'enter'] + \
        W(5) + ['--wait-export'] + W(5)
    (n, h, layers), lines, _ = run('resolution', typed)
    tris = [l for l in lines if l.startswith('statusbar: tris ')]
    check('the triangle meter starts at 32 x 32 cells', tris and tris[0].startswith('statusbar: tris 1600/2000'), tris)
    check('the triangle meter follows the resolution', tris and tris[-1] == 'statusbar: tris 512/2000 good', tris)
    check('the saved grid is 16 x 16 cells', n == 16 and len(h) == 17 * 17 and len(layers) == 256, (n, len(h)))

    # 4. The grid's own rows, then the same terrain as a mesh.
    def typed_in(control, text):
        return ['--scroll-to', control] + W(3) + ['--dblclick', control] + W(3) + ['--key', 'ctrl+a', '--text', text, '--key', 'enter'] + \
            W(5) + ['--wait-export'] + W(5)

    _, lines, shot = run('grid', typed_in('@obj.ttile', '6') + typed_in('@obj.tdetail', '24'))
    how = [l for l in lines if l.startswith('terrain: as a ')]
    check('the terrain is drawn from its grid', how and how[0].startswith('terrain: as a grid, detail 12'), how)
    check('a longer detail distance draws more', how and how[-1] == 'terrain: as a grid, detail 24, 1024 quads a frame', how)
    if keep: shutil.copy(shot, os.path.splitext(keep)[0] + '-grid.png')
    scene = json.load(open(os.path.join(os.path.dirname(shot), 'ground.scene'), encoding='utf-8'))
    t = next(c for c in scene['objects'][0]['components'] if c['type'] == 'terrain')
    check('the scene has the texture repeat and the detail distance', t['tileCells'] == 8 and t['detailCells'] == 24, t)
    _, lines, shot = run('mesh', ['--scroll-to', '@obj.ttasmesh'] + W(3) + ['--click', '@obj.ttasmesh'] + W(5) + ['--wait-export'] + W(5))
    how = [l for l in lines if l.startswith('terrain: as a ')]
    tris = [l for l in lines if l.startswith('statusbar: tris ')]
    check('Export as a mesh turns it into one', how and how[-1] == 'terrain: as a mesh', how)
    check('as a mesh every triangle counts', tris and tris[-1].startswith('statusbar: tris 2048/2000'), tris)
    if keep: shutil.copy(shot, os.path.splitext(keep)[0] + '-mesh.png')
