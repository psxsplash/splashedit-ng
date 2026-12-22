# Export warnings for what the ordering table draws in the wrong order
# (core/splashpack/baked/sorting.cpp), on a floor and a cylinder: sunk through
# the floor it warns however finely the floor is cut, standing on it never.
import json, math, os, re, subprocess


def mesh(tris):
    m = {'format': 'splashedit-ng/mesh', 'version': 1, 'positions': [], 'normals': [], 'uv': [], 'submeshes': [[]]}
    for p in tris:
        u, v = [[p[i][k] - p[0][k] for k in range(3)] for i in (1, 2)]
        n = [u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]]
        l = math.sqrt(sum(c * c for c in n))
        for c in p:
            m['submeshes'][0].append(len(m['positions']) // 3)
            m['positions'] += c
            m['normals'] += [x / l for x in n]
            m['uv'] += [0, 0]
    return m


def floor(n, s=8.0):
    g = [-s + 2 * s * i / n for i in range(n + 1)]
    return [t for i in range(n) for j in range(n) for a, b, c, d in
            [([g[i], 0, g[j]], [g[i + 1], 0, g[j]], [g[i + 1], 0, g[j + 1]], [g[i], 0, g[j + 1]])]
            for t in ([a, d, c], [a, c, b])]


def cylinder(r, y0, y1, k=12):
    out = []
    for i in range(k):
        (x0, z0), (x1, z1) = [(r * math.cos(2 * math.pi * j / k), r * math.sin(2 * math.pi * j / k)) for j in (i, i + 1)]
        a, b, c, d = [x0, y0, z0], [x1, y0, z1], [x1, y1, z1], [x0, y1, z0]
        out += [[a, c, b], [a, d, c], [[0, y1, 0], c, d]]
    return out


def test_sortwarn(cli, tmp_path, check):
    def obj(name, comps, pos=(0, 0, 0)):
        return {'name': name, 'transform': {'position': list(pos), 'rotation': [0, 0, 0, 1], 'scale': [1, 1, 1]},
                'components': comps}

    def export(name, cells, base):
        json.dump(mesh(floor(cells)), open(tmp_path / 'floor.mesh', 'w'))
        json.dump(mesh(cylinder(0.6, base, 1.2)), open(tmp_path / 'cyl.mesh', 'w'))
        part = lambda n: {'type': 'mesh', 'mesh': n, 'materials': [{}]}
        scene = {'format': 'splashedit-ng/scene', 'version': 1, 'settings': {'gteScaling': 100.0}, 'objects': [
            obj('Floor', [part('floor.mesh'), {'type': 'collider', 'kind': 'static'}]),
            obj('Cylinder', [part('cyl.mesh')], (1, 0, 1)),
            obj('Player', [{'type': 'player'}], (0, 0, -5))]}
        path = tmp_path / (name + '.scene')
        json.dump(scene, open(path, 'w'))
        r = subprocess.run([cli, 'export', str(path), '-o', str(tmp_path / 'o.splashpack'), '--stats'], capture_output=True, text=True)
        check(name + ' exports', r.returncode == 0, r.stderr)
        views = re.search(r'^sort views=(\d+) pairs=(\d+)', r.stdout, re.M)
        check(name + ' was looked at', views and int(views[1]) > 100, r.stdout)
        return [l for l in r.stderr.splitlines() if 'cut through' in l or 'draws over' in l], r.stdout

    for cells in (1, 16):
        warns, out = export('sunk%d' % cells, cells, -1.0)
        check('a cylinder sunk through a floor of %d cells warns once, naming both' % (cells * cells),
              len(warns) == 1 and 'Cylinder and Floor cut through each other' in warns[0], (warns, out))
        warns, out = export('on%d' % cells, cells, 0.0)
        check('standing on it does not', warns == [], (warns, out))
