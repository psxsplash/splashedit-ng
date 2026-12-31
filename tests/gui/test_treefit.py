# A Scene panel row's name ends before its triangle count, at the narrowest
# column (220) and the first width (272): long names are cut with "...", and a
# row nested too deep for both drops the count.
import json, os, re, tempfile
from support.editor import launch
from support.projects import copy_courtyard
from support.script import W

LONG = 'A very long wall name that no column holds'


def project():
    d = copy_courtyard()
    path = os.path.join(d, 'courtyard.scene')
    s = json.load(open(path, encoding='utf-8'))
    env = s['objects'][0]
    wall = next(o for o in env['children'] if o['name'] == 'Back Wall')
    # A chain of groups with the wall's mesh (count and warning) at each level.
    at = env['children']
    for depth in range(1, 9):
        o = json.loads(json.dumps(wall))
        o['name'] = '%d %s' % (depth, LONG)
        o['children'] = []
        o['active'] = depth != 2  # one row with the crossed eye
        at.append(o)
        at = o['children']
    json.dump(s, open(path, 'w'), indent=1)
    return d


def test_treefit(editor, check, keep):
    d = project()
    work = tempfile.mkdtemp()
    for width in (220, 272):
        settings = os.path.join(work, '%d.cfg' % width)
        open(settings, 'w').write('tree_width=%d\n' % width)
        shot = os.path.abspath(keep) + '-%d.png' % width if keep else os.path.join(work, '%d.png' % width)
        r = launch([editor, '--size', '1600x960', '--project', d, '--play-settings', settings] + W(10) +
                   ['--screenshot', shot], timeout=200)
        out = r.stdout + r.stderr
        ctl = {m[0]: tuple(map(int, m[1:])) for m in re.findall(r'^control (.+?) at (-?\d+),(-?\d+) (-?\d+),(-?\d+)$', out, re.M)}
        labels = {n[len('row.label/'):]: v for n, v in ctl.items() if n.startswith('row.label/')}
        metas = {n[len('row.meta/'):]: v for n, v in ctl.items() if n.startswith('row.meta/')}
        check('%d: the rows were drawn' % width, 'Back Wall' in labels and len(labels) > 15, sorted(labels)[:8])
        over = {n: (labels[n][2], metas[n][0]) for n in metas if labels[n][2] > metas[n][0]}
        check('%d: no name runs into its count' % width, not over, over)
        check('%d: a short name keeps its count' % width, 'Back Wall' in metas, sorted(metas))
        panel = ctl['treelist.panel']
        past = {n: v[2] for n, v in labels.items() if n != 'c' and v[0] < panel[2] and v[2] > panel[2]}
        check('%d: no name runs past the panel' % width, not past, (panel, past))
        deep = '8 ' + LONG
        check('%d: the deepest row drops its count for its name' % width, deep not in metas, metas.get(deep))
