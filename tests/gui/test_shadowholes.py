# A silhouette shadow in the Scene view has the holes of its caster's texture, as
# on the console: with a palette, and not at 16 bpp, where the console casts the
# whole triangle. A card 1 m above a white floor, the sun at 45 degrees, its
# texture with holes in two of its quarters; empty objects around the shadow give
# the screen points of the floor as vp.marker.<name>.
import json, os, re
from support.editor import launch
from support.png import read_png_rgb, write_png
from support.script import W


def solve(rows):
    """Gauss-Jordan on [a | b] rows."""
    n = len(rows)
    for i in range(n):
        p = max(range(i, n), key=lambda r: abs(rows[r][i]))
        rows[i], rows[p] = rows[p], rows[i]
        rows[i] = [v / rows[i][i] for v in rows[i]]
        for r in range(n):
            if r != i: rows[r] = [a - rows[r][i] * b for a, b in zip(rows[r], rows[i])]
    return [r[-1] for r in rows]


def plane_to_screen(pairs):
    """The perspective map through four (floor, screen) pairs."""
    rows = []
    for (x, z), (u, v) in pairs:
        rows += [[x, z, 1, 0, 0, 0, -x * u, -z * u, u], [0, 0, 0, x, z, 1, -x * v, -z * v, v]]
    h = solve(rows) + [1]
    return lambda x, z: tuple((h[3 * i] * x + h[3 * i + 1] * z + h[3 * i + 2]) / (h[6] * x + h[7] * z + 1) for i in (0, 1))


def obj(name, pos, comps=(), rot=(0, 0, 0, 1)):
    return {'name': name, 'active': True, 'transform': {'position': list(pos), 'rotation': list(rot), 'scale': [1, 1, 1]},
            'components': list(comps), 'children': []}


def mesh(path, texture, flat, **more):
    return dict({'type': 'mesh', 'mesh': path, 'materials': [{'texture': texture, 'color': [1, 1, 1, 1]}], 'vertexColors': 'flat',
                 'flatColor': [flat] * 3}, **more)


def quad(half, y=0):
    """A square seen from above and below, and a speck 1 m under it that puts its bounds on the floor."""
    c = [-half, y, -half, half, y, -half, half, y, half, -half, y, half]
    return {'format': 'splashedit-ng/mesh', 'version': 1, 'positions': c * 2 + [-.01, y - 1, 0, .01, y - 1, 0, 0, y - 1, .01],
            'normals': [0, 1, 0] * 4 + [0, -1, 0] * 4 + [0, 1, 0] * 3, 'uv': [0, 0, 1, 0, 1, 1, 0, 1] * 2 + [.9, .9] * 3,
            'submeshes': [[0, 2, 1, 0, 3, 2, 4, 5, 6, 4, 6, 7, 8, 10, 9]]}


def test_shadowholes(editor, tmp_path, keep, check):
    proj = str(tmp_path / 'p')
    for d in ('meshes', 'textures'): os.makedirs(os.path.join(proj, d))
    write_png(os.path.join(proj, 'textures', 'quarters.png'),
              [[(230, 230, 40, 255) if (x < 16) != (y < 16) else (0, 0, 0, 0) for x in range(32)] for y in range(32)])
    json.dump(quad(.4), open(os.path.join(proj, 'meshes', 'card.mesh'), 'w'))
    json.dump(quad(6), open(os.path.join(proj, 'meshes', 'floor.mesh'), 'w'))
    sun = (0.2705981, 0.6532815, -0.2705981, 0.6532815)  # along +X, 45 degrees down
    around = [(0, -1), (2, -1), (2, 1), (0, 1)]
    for bpp in (8, 16):
        objects = [obj('Floor', (0, 0, 0), [mesh('meshes/floor.mesh', None, 128)]),
                   obj('Sun', (-3, 5, 0), [{'type': 'light', 'kind': 'directional', 'color': [1, 1, 1], 'intensity': 1}], sun),
                   obj('Card', (0, 1, 0), [mesh('meshes/card.mesh', 'textures/quarters.png', 128, bitDepth=bpp,
                                                shadow='silhouette', shadowDarkness=60)])]
        objects += [obj('Mark %d' % i, (x, 0, z)) for i, (x, z) in enumerate(around)]
        scene = os.path.join(proj, 'card%d.scene' % bpp)
        json.dump({'format': 'splashedit-ng/scene', 'version': 1,
                   'settings': {'gteScaling': 100.0, 'sceneType': 'exterior', 'networkId': '', 'script': None}, 'objects': objects},
                  open(scene, 'w'))
        shot = os.path.join(keep or str(tmp_path), 'shadowholes%d.png' % bpp)
        r = launch([editor, '--size', '1600x960', '--project', proj, '--scene', scene, '--select', 'Card'] + W(30) +
                   ['--wait-export', '--move', '1000,250'] + W(3) + ['--key', 'f'] + W(10) + ['--wheel', '1000,250,-6'] + W(10) +
                   ['--screenshot', shot], timeout=600)
        lines = (r.stdout + r.stderr).splitlines()
        rects = {m.group(1): tuple(int(v) for v in m.groups()[1:]) for l in lines
                 if (m := re.match(r'control (\S+(?: \S+)*) at (-?\d+),(-?\d+) (-?\d+),(-?\d+)$', l))}
        marks = [rects.get('vp.marker.Mark %d' % i) for i in range(4)]
        if not check('%d bpp: a screenshot with the four marks' % bpp, r.returncode == 0 and os.path.exists(shot) and all(marks),
                     (r.returncode, marks, lines[-5:])):
            continue
        at = plane_to_screen([(p, ((m[0] + m[2]) / 2, (m[1] + m[3]) / 2)) for p, m in zip(around, marks)])
        rows = read_png_rgb(shot)[2]

        def light(x, z):
            u, v = (int(round(c)) for c in at(x, z))
            return sum(sum(rows[v + dv][3 * (u + du):3 * (u + du) + 3]) for dv in range(-2, 3) for du in range(-2, 3)) / 75
        floor = light(1, .7)
        # The texture's upper left and lower right quarters are holes; v goes up with z.
        quarters = {'upper left': (-.2, .2), 'upper right': (.2, .2), 'lower left': (-.2, -.2), 'lower right': (.2, -.2)}
        for name, (x, z) in quarters.items():
            hole = bpp == 8 and name in ('upper left', 'lower right')
            seen = light(1 + x, z)
            check('%d bpp: %s is %s' % (bpp, name, 'lit' if hole else 'dark'),
                  abs(seen - floor) < 12 if hole else seen < floor - 60, (seen, floor))
