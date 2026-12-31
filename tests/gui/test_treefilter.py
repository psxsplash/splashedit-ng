# The Scene panel's filter button (#553): types and states ticked in its menu
# narrow the rows, with the parents of what passes kept above it. The menu
# stays open while ticking. The courtyard gets a runtime light under a group
# that is switched off, a baked point light, and a crate that starts inactive.
import json, os, re, shutil, tempfile

from support import TESTS as here
from support.editor import launch


def obj(name, components=(), children=(), **flags):
    return dict({'name': name, 'active': True,
                 'transform': {'position': [0, 1, 0], 'rotation': [0, 0, 0, 1], 'scale': [1, 1, 1]},
                 'components': list(components), 'children': list(children)}, **flags)


def light(runtime):
    return {'type': 'light', 'kind': 'point', 'color': [1, 1, 1], 'intensity': 1, 'range': 5, 'runtime': runtime}


def test_treefilter(editor, check, keep):
    project = os.path.join(tempfile.mkdtemp(), 'courtyard')
    shutil.copytree(os.path.join(here, '..', 'examples', 'courtyard'), project)
    scene = os.path.join(project, 'courtyard.scene')
    s = json.load(open(scene, encoding='utf-8'))
    s['objects'] += [obj('Off Group', active=False, children=[obj('Torch', [light(True)])]),
                     obj('Lantern', [light(False)]),
                     obj('Hidden Door', startActive=False)]
    json.dump(s, open(scene, 'w', encoding='utf-8'), indent=2)

    def run(*args, shot=None):
        cmd = [editor, '--size', '1600x960', '--project', project, '--scene', scene, '--wait', '5'] + list(args)
        cmd += ['--wait', '5', '--screenshot', shot or os.path.join(project, 'shot.png')]
        r = launch(cmd)
        missing = [l for l in r.out.splitlines() if 'no such control drawn' in l]
        check('every control the script names was drawn', r.returncode == 0 and not missing, (r.returncode, missing))
        return {m.group(1): tuple(int(v) for v in m.groups()[1:])
                for m in re.finditer(r'^control (.+) at (-?\d+),(-?\d+) (-?\d+),(-?\d+)$', r.out, re.M)}

    def rows(rects):
        return {n[5:] for n in rects if n.startswith('tree.')}

    def tick(*labels):
        args = ['--click', '@treefilter', '--wait', '3']
        for l in labels:
            args += ['--click', '@treefilter/' + l, '--wait', '3']
        return args

    everything = rows(run())
    check('unfiltered, every row is there', {'Torch', 'Lantern', 'Hidden Door', 'Sun', 'Crate'} <= everything, everything)

    rects = run(*tick(), shot=keep)
    check('the menu opens beside the panel, off the rows',
          'treefilter#popup' in rects and rects['treefilter#popup'][0] >= rects['treelist.panel'][2],
          (rects.get('treefilter#popup'), rects.get('treelist.panel')))
    check('types the scene has are listed, others are not',
          'treefilter/Mesh' in rects and 'treefilter/Player' in rects and 'treefilter/Terrain' not in rects,
          sorted(n for n in rects if n.startswith('treefilter/')))

    rects = run(*tick('Runtime light'))
    check('Runtime light: the runtime one with its parent', rows(rects) == {'Off Group', 'Torch'}, rows(rects))
    rects = run(*tick('Baked light'))
    check('Baked light: the other lights', rows(rects) == {'Sun', 'Torch Light', 'Fill', 'Lantern'}, rows(rects))
    rects = run(*tick('Runtime light', 'Player'))
    check('two types in one opening of the menu: either', rows(rects) == {'Off Group', 'Torch', 'Player Start'}, rows(rects))
    check('and the menu is still open', 'treefilter#popup' in rects)
    check('ticked rows are marked', 'treefilter/Player/check' in rects and 'treefilter/Mesh/check' not in rects)
    rects = run(*tick('Player', 'Player'))
    check('unticked again, every row is back', rows(rects) == everything, rows(rects) ^ everything)

    rects = run(*tick('Left out of the game'))
    check('Left out of the game: what is off, and what is under it', rows(rects) == {'Ambience', 'Off Group', 'Torch'}, rows(rects))
    rects = run(*tick('Starts inactive'))
    check('Starts inactive: the door', rows(rects) == {'Hidden Door'}, rows(rects))
    rects = run(*tick('Starts active', 'Runtime light'))
    check('type and state both have to pass', rows(rects) == set(), rows(rects))

    # With text on top, then the menu's Clear Filter.
    TEXT = ['--key', 'Escape', '--wait', '3', '--click', '@treesearch', '--wait', '2', '--text', 'lan', '--wait', '3']
    rects = run(*tick('Baked light'), *TEXT)
    check('text narrows the ticked type', rows(rects) == {'Lantern'}, rows(rects))
    rects = run(*tick('Baked light'), *TEXT, *tick('Clear Filter'))
    check('Clear Filter brings every row back', rows(rects) == everything, rows(rects) ^ everything)
