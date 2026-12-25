# The Triangle element in the UI tab: made from the add menu (ui.addel/Triangle),
# its point B dragged by its round handle (ui.point/B), a texture point typed
# (ui.uv0a), saved. Checks that the add menu offers it, that a drag moves that
# point only, stays inside the rect and is one undo step, that the preview fills
# the triangle and not its rect's corner, that a texture brings the texel rows,
# and that the saved keys are those of docs/scene-format.md. Every control by
# its name. Needs a display (xvfb-run -a).
import json, os, re, tempfile
from support.editor import launch
from support.png import read_png_planes as readpng, write_png_rgb_px

FILL = [[0.5, 0], [1, 1], [0, 1]]


def project(elements=()):
    d = os.path.join(tempfile.mkdtemp(), 'hud')
    os.makedirs(d)
    write_png_rgb_px(os.path.join(d, 'red.png'), 32, 16, lambda x, y: (255, 0, 0))
    s = {'format': 'splashedit-ng/scene', 'version': 1, 'settings': {}, 'objects': [],
         'canvases': [{'name': 'hud', 'visible': True, 'sortOrder': 0, 'defaultFont': None, 'elements': list(elements)}]}
    json.dump(s, open(os.path.join(d, 'hud.scene'), 'w'), indent=1)
    return d


def elements(scene):
    return scene['canvases'][0]['elements']


def near(a, b, eps):
    return all(abs(x - y) <= eps for p, q in zip(a, b) for x, y in zip(p, q))


def test_uitriangle(editor, keep, check):
    def run(args, d=None, shot=None):
        d = d or project()
        shot = shot or os.path.join(d, 'shot.png')
        r = launch([editor, '--size', '1600x960', '--project', d, '--ui', '--wait', '5'] + args +
                   ['--key', 'ctrl+s', '--wait', '5', '--screenshot', shot], timeout=180)
        out = (r.stdout + r.stderr).strip()
        scene = json.load(open(os.path.join(d, 'hud.scene'), encoding='utf-8'))
        ctl = {m.group(1): tuple(map(int, m.groups()[1:]))
               for m in re.finditer(r'^control (.+?) at (-?\d+),(-?\d+) (-?\d+),(-?\d+)$', out, re.M)}
        return scene, out, ctl, shot

    ADD = ['--click', '@ui.addel', '--wait', '5', '--click', '@ui.addel/Triangle', '--wait', '5']

    # Made from the menu: selected, its handles and rows shown.
    shot = os.path.join(keep, 'se-uitriangle-new.png') if keep else None
    scene, out, ctl, shot = run(ADD, shot=shot)
    els = elements(scene)
    check('the add menu makes a triangle', [e['type'] for e in els] == ['triangle'], els)
    if not els:
        check.stop()
    e = els[0]
    check('a new one fills its rect, untextured', e['points'] == FILL and e['texture'] is None and 'uv' not in e and 'vertexColors' not in e, e)
    check('its three round handles are on the canvas', all('ui.point/' + p in ctl for p in 'ABC'), sorted(ctl)[:60])
    check('the inspector has its points and colours', all(k in ctl for k in ('ui.pt0a', 'ui.pt2b', 'ui.vc0', 'ui.vc2', 'ui.tex')),
          sorted(k for k in ctl if k.startswith('ui.')))
    check('no texel rows without a texture', 'ui.uv0a' not in ctl, 'ui.uv0a' in ctl)
    m = re.search(r'uicanvas: screen ([\d.]+),([\d.]+) scale ([\d.]+)', out)
    check('the canvas reports its layout', m is not None, out[-300:])
    if not m:
        check.stop()
    X, Y, S = map(float, m.groups())
    x, y, w, h = e['rect']
    _, _, bpp, rows = readpng(shot)

    def px(cx, cy):
        return tuple(rows[round(Y + (cy + 0.5) * S)][round(X + (cx + 0.5) * S) * bpp:][:3])

    fill, corner = px(x + w * 0.5, y + h * 0.75), px(x + 4, y + 4)
    check('the preview fills it with its colour', abs(fill[0] - 0.95 * 255) <= 8 and abs(fill[1] - 0.6 * 255) <= 8, fill)
    check('and leaves the corner of its rect empty', max(corner) < 60, corner)

    # Point B, dragged up and left by whole canvas pixels, to where no screen
    # edge or centre is near enough to snap to.
    dx, dy = -13, -21
    DRAG = ['--drag', '@ui.point/B,0,0,%d,%d' % (round(dx * S), round(dy * S)), '--wait', '5']
    scene, out, ctl, _ = run(ADD + DRAG)
    e = elements(scene)[0]
    want = [FILL[0], [1 + dx / w, 1 + dy / h], FILL[2]]
    check('dragging B moves B by the drag and nothing else', e['rect'] == [x, y, w, h] and near(e['points'], want, 1.01 / min(w, h)),
          (e['points'], want))
    check('A and C keep their fractions', e['points'][0] == FILL[0] and e['points'][2] == FILL[2], e['points'])
    scene, out, ctl, _ = run(ADD + DRAG + ['--key', 'ctrl+z', '--wait', '5'])
    check('one Ctrl+Z takes back the whole drag', len(elements(scene)) == 1 and elements(scene)[0]['points'] == FILL, elements(scene))
    scene, out, ctl, _ = run(ADD + ['--drag', '@ui.point/B,0,0,%d,%d' % (round(60 * S), 0), '--wait', '5'])
    check('a point stops at the edge of the rect', elements(scene)[0]['points'][1][0] == 1, elements(scene)[0]['points'])

    # A small one has no round handles: a drag from its middle moves it.
    small = {'type': 'triangle', 'name': 'small', 'visible': True, 'rect': [100, 80, 8, 8], 'anchorMin': [0, 0], 'anchorMax': [0, 0], 'points': FILL}
    at = '%d,%d' % (round(X + 104 * S), round(Y + 84.5 * S))
    scene, out, ctl, _ = run(['--click', at, '--wait', '5', '--drag', '%s,%d,%d' % (at, round(104 * S + X + 37 * S), round(Y + 84.5 * S + 23 * S)), '--wait', '5'],
                             project([small]))
    e = elements(scene)[0]
    check('a small one has no round handles', 'ui.point/A' not in ctl and 'ui.pt0a' in ctl, sorted(k for k in ctl if k.startswith('ui.p')))
    check('and a drag moves it', e['rect'] == [137, 103, 8, 8] and e['points'] == FILL, e)

    # A textured one (the wheel over the inspector reaches what does not fit): texel rows, and a typed texel is saved as a fraction.
    tri = {'type': 'triangle', 'name': 'tri', 'visible': True, 'rect': [100, 80, 96, 96], 'anchorMin': [0, 0], 'anchorMax': [0, 0],
           'color': [0.5, 0.5, 0.5], 'points': FILL, 'texture': 'red.png', 'bitDepth': 4, 'cutout': True}
    PICK = ['--click', '%d,%d' % (round(X + 148.5 * S), round(Y + 150.5 * S)), '--wait', '5']
    shot = os.path.join(keep, 'se-uitriangle-textured.png') if keep else None
    scene, out, ctl, shot = run(PICK, project([tri]), shot)
    check('a texture brings the texel rows', all('ui.uv%d%s' % (i, a) in ctl for i in range(3) for a in 'ab'),
          sorted(k for k in ctl if k.startswith('ui.')))
    check('the Blend row is below the panel', ctl['ui.blend'][1] > 928, ctl['ui.blend'])
    scene, out, ctl, _ = run(PICK + ['--wheel', '1400,500,-20', '--wait', '5'], project([tri]))
    check('and the wheel brings it up', ctl['ui.blend'][3] <= 928, ctl['ui.blend'])
    check('looking changes nothing', elements(scene)[0].get('uv') is None and elements(scene)[0]['points'] == FILL, elements(scene)[0])
    _, _, bpp, rows = readpng(shot)
    fill = px(148, 165)
    check('the preview shows the texture', fill[0] >= 240 and fill[1] < 16 and fill[2] < 16, fill)
    TYPE = PICK + ['--dblclick', '@ui.uv0a', '--wait', '5', '--text', '8', '--key', 'enter', '--wait', '5']
    scene, out, ctl, _ = run(TYPE, project([tri]))
    check('texel 8 of 32 is saved as 0.25', elements(scene)[0].get('uv') == [[0.25, 0], [1, 1], [0, 1]], elements(scene)[0].get('uv'))
