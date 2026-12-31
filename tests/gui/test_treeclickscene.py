# With the UI tab in front, a click on an object's row or the scene's row in the
# Scene panel brings the Scene tab to the front. Dragging a row does not, and
# neither does selecting on the UI tab itself.
import json, os, tempfile
from support.editor import launch
from support.script import W, click


def project():
    d = os.path.join(tempfile.mkdtemp(), 'rows')
    os.makedirs(d)
    obj = lambda n: {'name': n, 'active': True, 'transform': {'position': [0, 0, 0], 'rotation': [0, 0, 0, 1], 'scale': [1, 1, 1]}, 'children': []}
    box = {'type': 'box', 'name': 'panel', 'visible': True, 'rect': [100, 80, 120, 80], 'anchorMin': [0, 0], 'anchorMax': [0, 0], 'color': [1, 0, 0]}
    s = {'format': 'splashedit-ng/scene', 'version': 1, 'settings': {}, 'objects': [obj('alpha'), obj('beta')],
         'canvases': [{'name': 'hud', 'visible': True, 'sortOrder': 0, 'defaultFont': None, 'elements': [box]}]}
    json.dump(s, open(os.path.join(d, 'rows.scene'), 'w'), indent=1)
    return d


def test_treeclickscene(editor, check):
    d = project()

    def run(args):
        """The controls drawn in the last frame, the editor started on the UI tab."""
        r = launch([editor, '--size', '1600x960', '--project', d, '--ui'] + W(5) + args + W(5) +
                   ['--screenshot', os.path.join(d, 'shot.png')], timeout=200)
        out = r.stdout + r.stderr
        check('every control was drawn', 'no such control drawn' not in out, out[-400:])
        ctl = {}
        for l in out.splitlines():
            if l.startswith('control ') and ' at ' in l:
                name, at = l[len('control '):].rsplit(' at ', 1)
                ctl[name] = tuple(int(v) for v in at.replace(' ', ',').split(','))
        return ctl

    def tab(ctl):
        return ('scene' if 'vp.view' in ctl else '') + ('ui' if 'ui.screen' in ctl else '')

    start = run([])
    check('it starts on the UI tab', tab(start) == 'ui', tab(start))
    check('the UI tab keeps itself when an element is picked', tab(run(['--click', '@ui.screen'] + W(3))) == 'ui')
    check('an object row brings the Scene tab', tab(run(click('tree.alpha'))) == 'scene')
    check('with Ctrl too', tab(run(['--click', '@tree.alpha', '--wait', '3'])) == 'scene')
    # The scene's row is the first of the list, above alpha's.
    x0, y0, x1, y1 = start['tree.alpha']
    root = '%d,%d' % ((x0 + x1) // 2, y0 - (y1 - y0) // 2)
    check('the scene row brings it too', tab(run(['--click', root, '--wait', '3'])) == 'scene', root)
    check('a drag of a row does not', tab(run(['--drag', '@tree.alpha,0,0,0,%d' % (y1 - y0 + 4)] + W(3))) == 'ui')
