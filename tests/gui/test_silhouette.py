# A Silhouette shadow in the scene view: the courtyard's Crate with Shadow =
# Silhouette, Darkness 20, against the same frame with Shadow = Off. The crate
# is a closed box, so its flattened faces overlap everywhere; on the console
# the mask bit keeps each pixel from darkening twice, in the view a stencil.
#   (a) `shadow preview` names the slopes of the sun, turned to a known angle;
#   (b) the floor beside the crate is darkened, by 20 % of full once;
#   (c) nowhere twice.
import json, math, os, re, shutil, tempfile
from support import TESTS as here
from support.editor import launch
from support.png import read_png_rgb as read_png
from support.script import W


def test_silhouette(editor, keep, check):
    root = tempfile.mkdtemp()
    proj = os.path.join(root, 'p')
    shutil.copytree(os.path.join(here, '..', 'examples', 'courtyard'), proj)
    scene = os.path.join(proj, 'courtyard.scene')
    d = json.load(open(scene))
    # The strongest directional light, turned to throw the shadow towards the
    # view: yaw 145 degrees, then 50 down.
    lights = [(o, c) for o in d['objects'] for c in o.get('components', []) if c['type'] == 'light' and c['kind'] == 'directional']
    sun = max(lights, key=lambda l: l[1]['intensity'] * max(l[1]['color']))[0]
    yaw, pitch = math.radians(145), math.radians(50)
    sy, cy, sx, cx = math.sin(yaw / 2), math.cos(yaw / 2), math.sin(pitch / 2), math.cos(pitch / 2)
    sun['transform']['rotation'] = [cy * sx, sy * cx, -sy * sx, cy * cx]
    json.dump(d, open(scene, 'w'), indent=2)
    slope = (math.sin(yaw) / math.tan(pitch), math.cos(yaw) / math.tan(pitch))

    off, shot = os.path.join(root, 'off.png'), keep or os.path.join(root, 'silhouette.png')
    settle = ['--wait-export'] + W(10) + ['--move', '1000,250'] + W(5)
    cmd = [editor, '--size', '1600x960', '--project', proj, '--scene', scene, '--select', 'Crate'] + W(30) + \
          ['--wait-export', '--move', '1000,250'] + W(3) + ['--key', 'f'] + W(10) + ['--wheel', '1000,250,-5'] + W(10) + settle + ['--shot', off] + \
          ['--scroll-to', '@obj.shadow'] + W(5) + ['--click', '@obj.shadow'] + W(5) + ['--click', '@obj.shadow/Silhouette'] + W(10) + \
          ['--scroll-to', '@obj.shadowdark'] + W(5) + ['--dblclick', '@obj.shadowdark'] + W(3) + ['--key', 'ctrl+a', '--text', '20', '--key', 'enter'] + W(10) + \
          settle + ['--screenshot', shot]
    r = launch(cmd, timeout=600)
    lines = (r.stdout + r.stderr).splitlines()
    rects = {}
    for l in lines:
        m = re.match(r'control (\S+(?: \S+)*) at (-?\d+),(-?\d+) (-?\d+),(-?\d+)$', l)
        if m: rects[m.group(1)] = tuple(int(v) for v in m.groups()[1:])
    check('the editor ran to its screenshot', r.returncode == 0 and os.path.exists(off) and os.path.exists(shot), (r.returncode, lines[-10:]))
    check('no Size for a silhouette', 'obj.shadowdark' in rects and 'obj.shadowsize' not in rects, sorted(k for k in rects if k.startswith('obj.shadow')))
    preview = [l for l in lines if l.startswith('shadow preview: Crate silhouette ')]
    m = re.search(r' floor (\S+) height \S+ light (\S+) (\S+) darkness (\d+)$', preview[-1]) if preview else None
    check('(a) the shadow falls along the strongest directional light', bool(m) and m.group(4) == '51' and
          abs(float(m.group(2)) - slope[0]) < 0.011 and abs(float(m.group(3)) - slope[1]) < 0.011, (preview[-1:], slope))
    if check.failed:
        check.stop()

    x0, y0, x1, y1 = rects['vp.view']
    a, b = read_png(off)[2], read_png(shot)[2]
    once = twice = 0
    for y in range(y0, y1):
        for x in range(x0, x1):
            # The channel darkened most: a dark floor stops at black.
            k = max(a[y][3 * x + c] - b[y][3 * x + c] for c in range(3))
            once += 35 <= k <= 67
            twice += k > 80
    print('pixels: once %d, twice %d' % (once, twice))
    check('(b) the floor by the crate is darkened once', once > 3000, once)
    check('(c) and nowhere twice', twice < once // 100, (twice, once))
