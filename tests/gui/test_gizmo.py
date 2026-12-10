# The scene viewport draws what the game reads but never renders: Trigger
# boxes, Interactable reach rings and the last export's nav regions, and the
# viewport's box toggle (vp.gizmos) hides them. A copy of the courtyard gets
# a Trigger and an Interactable; the same view is shot with the toggle on
# and off, and each overlay is counted by the pixels the "on" shot moved
# towards its colour.
import json, os, re, shutil, subprocess, tempfile
from support import TESTS as here
from support.editor import ENV, launch
from support.pixels import towards
from support.png import read_png_rgb as png_rgb


def test_gizmo(editor, keep, check):
    example = os.path.join(here, '..', 'examples', 'courtyard')
    COLOURS = {'trigger': (0xe0, 0x8c, 0xff), 'interact': (0xff, 0xb8, 0x6b), 'nav': (0x9f, 0xd3, 0x6b)}

    project = os.path.join(tempfile.mkdtemp(), 'courtyard')
    shutil.copytree(example, project)
    scene = os.path.join(project, 'courtyard.scene')
    s = json.load(open(scene, encoding='utf-8'))
    s['objects'].append({'name': 'Gate', 'active': True, 'transform': {'position': [-2.5, 1, -2], 'rotation': [0, 0, 0, 1],
                         'scale': [1, 1, 1]}, 'components': [{'type': 'trigger', 'size': [2, 2, 2], 'lua': None}], 'children': []})
    s['objects'].append({'name': 'Lever', 'active': True, 'transform': {'position': [3, 0.2, -1], 'rotation': [0, 0, 0, 1],
                         'scale': [1, 1, 1]}, 'components': [
                             {'type': 'interactable', 'radius': 1.5, 'button': 14, 'repeatable': True, 'cooldownFrames': 30,
                              'showPrompt': False, 'promptCanvas': '', 'lineOfSight': False, 'facingAngle': 90}], 'children': []})
    json.dump(s, open(scene, 'w', encoding='utf-8'), indent=2)

    def shot(name, args):
        path = os.path.join(project, name + '.png')
        cmd = [editor, '--size', '1600x960', '--project', project, '--wait', '30'] + args + ['--wait', '10', '--screenshot', path]
        r = launch(cmd)
        lines = (r.stdout + r.stderr).strip().splitlines()
        missing = [l for l in lines if 'no such control drawn' in l]
        check(name + ': every control the script names was drawn', not missing, missing)
        rects = {}
        for l in lines:
            m = re.match(r'control (vp\.\w+) at (-?\d+),(-?\d+) (-?\d+),(-?\d+)$', l)
            if m: rects[m.group(1)] = tuple(int(v) for v in m.groups()[1:])
        check(name + ': the viewport and its overlay toggle are drawn', 'vp.view' in rects and 'vp.gizmos' in rects, lines[-5:])
        return path, rects

    # The mouse leaves the toolbar in both runs, so the toggle's tooltip is in neither shot.
    AWAY = ['--move', '760,940', '--wait', '20']
    on, rects = shot('on', AWAY)
    off, _ = shot('off', ['--click', '@vp.gizmos'] + AWAY)
    if keep: shutil.copyfile(on, keep)
    w, h, a = png_rgb(on)
    _, _, b = png_rgb(off)
    # Inside the viewport, below its toolbars; the rest of the window is not counted.
    view = rects.get('vp.view', (0, 0, 0, 0))
    top = rects.get('vp.gizmos', (0, 0, 0, view[1]))[3] + 6

    counts = dict.fromkeys(COLOURS, 0)
    for y in range(top, min(h, view[3])):
        ra, rb = a[y], b[y]
        if ra == rb: continue
        for x in range(max(0, view[0]), min(w, view[2])):
            pa, pb = ra[3 * x:3 * x + 3], rb[3 * x:3 * x + 3]
            if pa == pb: continue
            cos = {k: towards(pa, pb, c) for k, c in COLOURS.items()}
            k = max(cos, key=cos.get)
            if cos[k] > 0.97: counts[k] += 1
    print('overlay pixels:', counts)
    check('the Trigger box is drawn', counts['trigger'] > 200, counts)
    check('the Interactable reach ring is drawn', counts['interact'] > 200, counts)
    check('the nav regions from the export are drawn', counts['nav'] > 2000, counts)

