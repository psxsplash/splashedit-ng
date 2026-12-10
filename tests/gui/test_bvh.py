# The BVH preview in the editor, driven through the GUI: the Scene
# inspector's BVH section (s_bvh, closed until clicked) shows the live
# export's tree, its "Show in viewport" toggle (bvh.show) draws the boxes in
# the scene view, and its Depth field (bvh.depth) limits them to the levels
# down to that depth: 0 leaves only the root box. Under scripted runs the
# editor prints "bvh: nodes N leaves L depth D" once the scene has exported
# and "bvh: showing depth K boxes B" or "bvh: hidden" as the viewport draws
# it; the scene view is shot hidden and shown and must differ inside it.
import os, re, shutil, struct, subprocess, tempfile, zlib
from support import TESTS as here
from support.editor import ENV, launch
from support.png import read_png_rgb as png_rgb



def click(name):
    return ['--click', '@' + name, '--wait', '3']


def typed(name, text):
    return ['--dblclick', '@' + name, '--wait', '3', '--key', 'ctrl+a', '--text', text, '--key', 'enter', '--wait', '3']


def tree(lines):
    m = next((re.match(r'bvh: nodes (\d+) leaves (\d+) depth (\d+)$', l) for l in lines if l.startswith('bvh: nodes')), None)
    return m and tuple(int(v) for v in m.groups())


def showing(lines):
    return [tuple(int(v) for v in m.groups()) for m in (re.match(r'bvh: showing depth (\d+) boxes (\d+)$', l) for l in lines) if m]


def test_bvh(editor, keep, check):
    example = os.path.join(here, '..', 'examples', 'courtyard')
    # The Scene inspector's sections above BVH start open; folding them brings BVH into the panel.
    FOLDS = []
    for s in ('s_scenescript', 's_sequences', 's_rendering', 's_loading', 's_render'):
        FOLDS += ['--click', '@' + s, '--wait', '3']
    AWAY = ['--move', '760,940', '--wait', '10']

    def run(name, args):
        """Runs the editor on a fresh copy of the courtyard with the BVH section
    open, then `args`; returns the screenshot, the printed bvh lines and the
    named controls' rects."""
        project = os.path.join(tempfile.mkdtemp(), 'courtyard')
        shutil.copytree(example, project)
        path = os.path.join(project, name + '.png')
        cmd = [editor, '--size', '1600x960', '--project', project, '--wait', '20', '--wait-export'] + FOLDS + click('s_bvh') + args + \
            AWAY + ['--screenshot', path]
        r = launch(cmd, timeout=240)
        lines = (r.stdout + r.stderr).strip().splitlines()
        missing = [l for l in lines if 'no such control drawn' in l]
        check(name + ': every control the script names was drawn', not missing, missing)
        rects = {}
        for l in lines:
            m = re.match(r'control (\S+) at (-?\d+),(-?\d+) (-?\d+),(-?\d+)$', l)
            if m: rects[m.group(1)] = tuple(int(v) for v in m.groups()[1:])
        check(name + ': the BVH section shows its controls', all(n in rects for n in ('s_bvh', 'bvh.show', 'bvh.depth', 'vp.view')),
              sorted(k for k in rects if 'bvh' in k or k.startswith('vp.')))
        return path, [l for l in lines if l.startswith('bvh: ')], rects

    hidden, lines, rects = run('hidden', [])
    t = tree(lines)
    check('the tree is reported once the scene exports', t is not None and t[0] > 1 and t[1] == (t[0] + 1) // 2 and t[2] > 0, lines)
    check('the boxes start hidden', 'bvh: hidden' in lines and not showing(lines), lines)

    shown, lines, _ = run('shown', click('bvh.show'))
    t2 = tree(lines)
    s = showing(lines)
    check('Show in viewport draws every level', t2 is not None and s[-1:] == [(t2[2], t2[0])], (t2, lines))

    _, lines, _ = run('depth0', click('bvh.show') + typed('bvh.depth', '0'))
    s = showing(lines)
    check('Depth 0 leaves only the root box', s[-1:] == [(0, 1)] and len(s) >= 2 and s[0][1] > 1, lines)

    _, lines, _ = run('depth0off', click('bvh.show') + typed('bvh.depth', '0') + click('bvh.show'))
    check('turning it off hides the boxes again', lines[-1:] == ['bvh: hidden'], lines)

    if keep: shutil.copyfile(shown, keep)
    w, h, a = png_rgb(hidden)
    _, _, b = png_rgb(shown)
    view = rects.get('vp.view', (0, 0, 0, 0))
    changed = 0
    for y in range(max(0, view[1]), min(h, view[3])):
        ra, rb = a[y], b[y]
        if ra == rb: continue
        for x in range(max(0, view[0]), min(w, view[2])):
            if ra[3 * x:3 * x + 3] != rb[3 * x:3 * x + 3]: changed += 1
    print('viewport pixels changed:', changed)
    check('the boxes change the scene view', changed > 2000, changed)

