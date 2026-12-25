# Export warnings for what the ordering table draws in the wrong order
# (core/splashpack/baked/sorting.cpp), on a floor and what is in or under it:
# a sunk cylinder crosses it, a big block under a single floor quad draws over
# it (but not under a cut up one), a hole texture in front is left out, objects
# of one name warn once, and a cutscene camera is looked through.
import json, math, re, struct, subprocess, zlib


def mesh(tris):
    m = {'format': 'splashedit-ng/mesh', 'version': 1, 'positions': [], 'normals': [], 'uv': [], 'submeshes': [[]]}
    for p in tris:
        u, v = [[p[i][k] - p[0][k] for k in range(3)] for i in (1, 2)]
        n = [u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]]
        l = math.sqrt(sum(c * c for c in n)) or 1.0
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


def box(w, y0, y1, d):
    x, z = w / 2, d / 2
    c = [(-x, -z), (x, -z), (x, z), (-x, z)]
    out = [[[-x, y1, -z], [-x, y1, z], [x, y1, z]], [[-x, y1, -z], [x, y1, z], [x, y1, -z]]]
    for i in range(4):
        (ax, az), (bx, bz) = c[i], c[(i + 1) % 4]
        a, b, t, u = [ax, y0, az], [bx, y0, bz], [bx, y1, bz], [ax, y1, az]
        out += [[a, t, b], [a, u, t]]
    return out


def png(path, rgba):
    raw = b''.join(b'\0' + bytes(rgba) * 16 for _ in range(16))
    chunk = lambda t, d: struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d))
    open(path, 'wb').write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', 16, 16, 8, 6, 0, 0, 0)) +
                           chunk(b'IDAT', zlib.compress(raw)) + chunk(b'IEND', b''))


def test_sortwarn(cli, tmp_path, check):
    def obj(name, comps, pos=(0, 0, 0)):
        return {'name': name, 'transform': {'position': list(pos), 'rotation': [0, 0, 0, 1], 'scale': [1, 1, 1]},
                'components': comps}

    PLAYER = obj('Player', [{'type': 'player'}], (0, 0, -5))
    png(tmp_path / 'hole.png', (0, 0, 0, 0))

    def part(name, tris, pos=(0, 0, 0), texture=None, collider=False):
        file = '%s%d.mesh' % (name, len(tris))
        json.dump(mesh(tris), open(tmp_path / file, 'w'))
        comps = [{'type': 'mesh', 'mesh': file, 'materials': [{'texture': texture} if texture else {}]}]
        return obj(name, comps + ([{'type': 'collider', 'kind': 'static'}] if collider else []), pos)

    def export(name, objects, cutscenes=()):
        scene = {'format': 'splashedit-ng/scene', 'version': 1, 'settings': {'gteScaling': 100.0}, 'objects': objects,
                 'cutscenes': list(cutscenes)}
        json.dump(scene, open(tmp_path / 'scene.scene', 'w'))
        r = subprocess.run([cli, 'export', str(tmp_path / 'scene.scene'), '-o', str(tmp_path / 'o.splashpack'), '--stats'],
                           capture_output=True, text=True)
        check(name + ' exports', r.returncode == 0, r.stderr)
        m = re.search(r'^sort views=(\d+) pairs=(\d+)', r.stdout, re.M)
        check(name + ' was looked at', m and int(m[1]) > 0, r.stdout)
        warns = [l for l in r.stderr.splitlines() if 'cut through' in l or 'draws over' in l]
        return warns, int(m[2]), r.stdout

    for cells in (1, 16):
        ground = part('Floor', floor(cells), collider=True)
        warns, _, out = export('sunk', [ground, part('Cylinder', cylinder(0.6, -1.0, 1.2), (1, 0, 1)), PLAYER])
        check('a cylinder sunk through a floor of %d cells warns once, naming both' % (cells * cells),
              len(warns) == 1 and 'Cylinder and Floor cut through each other' in warns[0], (warns, out))
        warns, _, out = export('on', [ground, part('Cylinder', cylinder(0.6, 0.0, 1.2), (1, 0, 1)), PLAYER])
        check('standing on it does not', warns == [], (warns, out))
        ghost = part('Cylinder', cylinder(0.6, -1.0, 1.2), (1, 0, 1))
        ghost['components'][0]['hidden'] = True
        warns, _, out = export('hidden', [ground, ghost, PLAYER])
        check('a hidden one sunk through it does not', warns == [], (warns, out))
        # A block under the floor, not touching it: the floor's near edge sorts
        # behind it only while the floor is one big quad.
        warns, _, out = export('under', [ground, part('Block', box(4, -3.0, -0.5, 4)), PLAYER])
        want = (len(warns) == 1 and 'Block draws over Floor' in warns[0] and 'Cut Floor' in warns[0]) if cells == 1 else warns == []
        check('a block under a %d-cell floor: %s' % (cells * cells, 'warned' if cells == 1 else 'silent'), want, (warns, out))

    warns, _, out = export('holes', [part('Floor', floor(1), collider=True, texture='hole.png'),
                                     part('Block', box(4, -3.0, -0.5, 4)), PLAYER])
    check('a texture with holes in front is left out', warns == [], (warns, out))

    pillars = [part('Pillar', cylinder(0.6, -1.0, 1.2), (x, 0, z)) for x in (-2, 2) for z in (0, 3)]
    warns, _, out = export('four', [part('Floor', floor(16), collider=True), PLAYER] + pillars)
    check('four objects named Pillar warn once', len(warns) == 1, (warns, out))

    # No player; a cutscene camera turning from yaw 350 to 10 degrees looks
    # along +Z the whole way (never back), so only a cylinder in front shows.
    key = lambda f, *v: {'frame': f, 'value': list(v)}
    for z, seen in ((-3, False), (3, True)):
        cut = {'name': 'c', 'durationFrames': 100, 'tracks': [
            {'type': 'cameraPosition', 'keyframes': [key(0, 0, 1.8, 0), key(50, 0, 1.8, 0)]},
            {'type': 'cameraRotation', 'keyframes': [key(0, 22, 350, 0), key(100, 22, 10, 0)]}]}
        _, pairs, out = export('cutscene', [part('Floor', floor(16)), part('Cylinder', cylinder(0.6, -1.0, 1.2), (0, 0, z))], [cut])
        check('a cylinder %s the camera: %s' % ('before' if seen else 'behind', 'seen' if seen else 'not'), (pairs > 0) == seen, out)

    # The cylinder and the ground it is sunk in stand in the room next to the
    # camera's. Without a portal the game draws them only when that room is
    # always drawn; with one, unless it is hidden.
    def room(name, z, start):
        return obj(name, [dict({'type': 'room', 'size': [12, 6, 6]}, **({'start': start} if start else {}))], (0, 1, z))

    cut = {'name': 'c', 'durationFrames': 100, 'tracks': [
        {'type': 'cameraPosition', 'keyframes': [key(0, 0, 1.8, 0), key(50, 0, 1.8, 0)]},
        {'type': 'cameraRotation', 'keyframes': [key(0, 22, 0, 0), key(100, 22, 5, 0)]}]}
    portal = obj('Door', [{'type': 'portal', 'roomA': 'Here', 'roomB': 'There', 'width': 10, 'height': 6}], (0, 1, 3))
    for door, start, seen in ((False, None, False), (False, 'always', True), (True, None, True), (True, 'hidden', False)):
        _, pairs, out = export('rooms', [part('Ground', [[[v[0] / 4, v[1], v[2] / 4] for v in t] for t in floor(4)], (0, 0, 6)),
                                         part('Cylinder', cylinder(0.6, -1.0, 1.2), (0, 0, 6)), room('Here', 0, None), room('There', 6, start)] +
                               ([portal] if door else []), [cut])
        check('a room %s a portal, %s at start: %s' % ('behind' if door else 'without', start or 'as usual', 'seen' if seen else 'not'),
              (pairs > 0) == seen, out)
