# The Mesh section's Hidden row (obj.hidden) on a courtyard copy. A click on the
# Crate saves "hidden": true on its mesh and one Ctrl+Z takes it off. The Scene
# view with a hidden Crate is the view without it, but for the lines of its box.
import json, os, shutil, tempfile
from support import TESTS as here
from support.editor import launch
from support.png import read_png_rgb as read_png
from support.scenejson import crate_mesh

EXAMPLE = os.path.join(here, '..', 'examples', 'courtyard')
VIEW = (300, 330, 1220, 395)  # in the Scene view, above the navigation regions' tint


def crate(objects):
    for o in objects:
        found = o if o['name'] == 'Crate' else crate(o.get('children', []))
        if found:
            return found
    return None


def test_hidden(editor, keep, check):
    def run(args, edit=lambda o: None, shot='shot.png', big=False):
        project = os.path.join(tempfile.mkdtemp(), 'courtyard')
        shutil.copytree(EXAMPLE, project)
        scene = os.path.join(project, 'courtyard.scene')
        d = json.load(open(scene, encoding='utf-8'))
        c = crate(d['objects'])
        edit(c)
        if big:
            # A big Crate close by, and the scene's thinnest fog in place of the view's own haze.
            c['transform'].update(scale=[4.0, 3.0, 1.0], position=[0.0, 1.5, 1.0])
            c['components'] = [k for k in c['components'] if k['type'] in ('mesh', 'collider')]
            d['settings']['fog'].update(enabled=True, density=1)
        json.dump(d, open(scene, 'w', encoding='utf-8'))
        shot = os.path.join(keep or project, shot)
        r = launch([editor, '--size', '1600x960', '--project', project, '--wait', '5'] + (['--wait-export'] if big else []) +
                   [a.replace('{scene}', scene) for a in args] + ['--move', '760,940', '--wait', '5', '--screenshot', shot], timeout=180)
        missing = [l for l in (r.stdout + r.stderr).splitlines() if 'no such control drawn' in l]
        check('every control the script names was drawn', not missing, missing)
        return scene, read_png(shot)[2] if os.path.exists(shot) else None

    snap = os.path.join(tempfile.mkdtemp(), 'mid.scene')
    scene, _ = run(['--select', 'Crate', '--wait', '5', '--scroll-to', '@obj.hidden', '--click', '@obj.hidden', '--wait', '5',
                    '--key', 'ctrl+s', '--wait', '10', '--copy-file', '{scene}@' + snap, '--wait', '2',
                    '--key', 'ctrl+z', '--wait', '3', '--key', 'ctrl+s', '--wait', '10'], shot='hidden-row.png')
    mid = crate_mesh(json.load(open(snap, encoding='utf-8'))) if os.path.exists(snap) else None
    end = crate_mesh(json.load(open(scene, encoding='utf-8')))
    check('Hidden is saved on the mesh', bool(mid) and mid.get('hidden') is True, mid)
    check('one Ctrl+Z takes it off', 'hidden' not in end, end)

    def shown(o):
        pass

    def without(o):
        o['active'] = False

    def hidden(o):
        next(c for c in o['components'] if c['type'] == 'mesh')['hidden'] = True

    front, back, got = (run([], e, 'hidden-%s.png' % e.__name__, big=True)[1] for e in (shown, without, hidden))
    # Pixels of the view a picture has in another colour than the one without the Crate.
    def other(p):
        return sum(any(abs(p[y][3 * x + c] - back[y][3 * x + c]) > 24 for c in range(3))
                   for y in range(VIEW[1], VIEW[3], 2) for x in range(VIEW[0], VIEW[2], 2))
    drawn, lines = other(front), other(got)
    check('the Crate covers part of the view', drawn > 400, drawn)
    check('hidden, only the lines of its box are left', 0 < lines < drawn // 8, (lines, drawn))
