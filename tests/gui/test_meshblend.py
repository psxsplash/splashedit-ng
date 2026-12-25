# A material's Blend row (obj.blend.<i>) and what the Scene view draws with it,
# on a courtyard copy. Picking 50% (half) on the Crate saves "blend": "half"
# on its material and one Ctrl+Z takes it off. The picture is checked against
# the PS1's four formulas: with B the view without the Crate and F the view
# with it opaque, the blended view is (B + F) / 2, B + F, B - F and B + F / 4
# where the Crate is, and B or F alone everywhere else.
import json, os, re, shutil, tempfile
from support import TESTS as here
from support.editor import launch
from support.png import read_png_rgb as read_png
from support.scenejson import crate_mesh

EXAMPLE = os.path.join(here, '..', 'examples', 'courtyard')
VIEW = (300, 330, 1220, 395)  # in the Scene view, above the navigation regions' tint
LABELS = {'half': '50% (half)', 'add': 'Add', 'subtract': 'Subtract', 'addQuarter': 'Add 25%'}
FORMULA = {'half': lambda b, f: (b + f) // 2, 'add': lambda b, f: min(255, b + f), 'subtract': lambda b, f: max(0, b - f),
           'addQuarter': lambda b, f: min(255, b + f // 4)}


def crate(objects):
    for o in objects:
        if o['name'] == 'Crate':
            return o
        found = crate(o.get('children', []))
        if found:
            return found
    return None


def test_meshblend(editor, keep, check):
    def run(args, edit=lambda o: None, shot=None, big=False):
        project = os.path.join(tempfile.mkdtemp(), 'courtyard')
        shutil.copytree(EXAMPLE, project)
        scene = os.path.join(project, 'courtyard.scene')
        d = json.load(open(scene, encoding='utf-8'))
        edit(crate(d['objects']))
        if big:
            # A big Crate close by, and the scene's thinnest fog in place of the view's own haze.
            c = crate(d['objects'])
            c['transform'].update(scale=[4.0, 3.0, 1.0], position=[0.0, 1.5, 1.0])
            c['components'] = [k for k in c['components'] if k['type'] == 'mesh']
            d['settings']['fog'].update(enabled=True, density=1)
        json.dump(d, open(scene, 'w', encoding='utf-8'))
        shot = os.path.join(keep, shot) if keep and shot else os.path.join(project, 'shot.png')
        # The baked light and the navigation regions appear with the export: every picture has them.
        settle = ['--wait-export'] if big else []
        r = launch([editor, '--size', '1600x960', '--project', project, '--wait', '5'] + settle + [a.replace('{scene}', scene) for a in args] +
                   ['--move', '760,940', '--wait', '5', '--screenshot', shot], timeout=180)
        lines = (r.stdout + r.stderr).splitlines()
        missing = [l for l in lines if 'no such control drawn' in l]
        check('every control the script names was drawn', not missing, missing)
        return project, scene, read_png(shot)[2] if os.path.exists(shot) else None

    # --- The row ---
    snap = os.path.join(tempfile.mkdtemp(), 'mid.scene')
    pick = ['--select', 'Crate', '--wait', '5', '--click', '@obj.blend.0', '--wait', '5', '--click', '@obj.blend.0/50% (half)', '--wait', '5']
    project, scene, _ = run(pick + ['--key', 'ctrl+s', '--wait', '10', '--copy-file', '{scene}@' + snap, '--wait', '2',
                                    '--key', 'ctrl+z', '--wait', '3', '--key', 'ctrl+s', '--wait', '10'], shot='meshblend-row.png')
    mid = crate_mesh(json.load(open(snap, encoding='utf-8'))) if os.path.exists(snap) else None
    end = crate_mesh(json.load(open(scene, encoding='utf-8')))
    check('50% (half) is saved on the material', bool(mid) and mid['materials'][0].get('blend') == 'half', mid)
    check('one Ctrl+Z takes it off', 'blend' not in end['materials'][0], end)

    # --- The picture ---
    def opaque(o):
        pass

    def without(o):
        o['active'] = False

    front, back = (run([], e, 'meshblend-%s.png' % e.__name__, big=True)[2] for e in (opaque, without))

    def differs(y, x):
        return any(abs(front[y][3 * x + c] - back[y][3 * x + c]) > 24 for c in range(3))
    # Where the Crate is drawn, away from its edges.
    spots = [(x, y) for y in range(VIEW[1], VIEW[3], 2) for x in range(VIEW[0], VIEW[2], 2)
             if all(differs(y + dy, x + dx) for dy in (-9, 0, 9) for dx in (-9, 0, 9))]
    check('the Crate covers part of the view', len(spots) > 100, len(spots))
    for blend, formula in FORMULA.items():
        def blended(o):
            next(c for c in o['components'] if c['type'] == 'mesh')['materials'][0]['blend'] = blend
        got = run([], blended, 'meshblend-%s.png' % blend, big=True)[2]
        # The dither and the 15-bit picture move a channel by up to two steps.
        off = [max(abs(got[y][3 * x + c] - formula(back[y][3 * x + c], front[y][3 * x + c])) for c in range(3)) for x, y in spots]
        good = sum(o <= 18 for o in off)
        check('%s is drawn by the console\'s formula' % LABELS[blend], good > 0.8 * len(spots), (good, len(spots), sorted(off)[len(off) // 2]))
