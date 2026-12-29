# The Align row of a Text element: picking Right saves it, is one undo step, and
# for two elements that differ the row says so and one pick sets both.
import json, os, re, tempfile
from support.editor import launch


def test_textalign(editor, check):
    def run(args):
        d = os.path.join(tempfile.mkdtemp(), 'hud')
        os.makedirs(d)
        els = [{'type': 'text', 'name': 't%d' % i, 'visible': True, 'rect': [20, 20 + 40 * i, 200, 16], 'anchorMin': [0, 0],
                'anchorMax': [0, 0], 'color': [1, 1, 1], 'text': 'Score', 'font': None} for i in range(2)]
        els[1]['align'] = 'center'
        scene = os.path.join(d, 'hud.scene')
        json.dump({'format': 'splashedit-ng/scene', 'version': 1, 'settings': {}, 'objects': [],
                   'canvases': [{'name': 'hud', 'visible': True, 'sortOrder': 0, 'defaultFont': None, 'elements': els}]}, open(scene, 'w'))
        r = launch([editor, '--size', '1600x960', '--project', d, '--ui', '--wait', '5'] + args +
                   ['--key', 'ctrl+s', '--wait', '5', '--screenshot', os.path.join(d, 'shot.png')], timeout=180)
        saved = json.load(open(scene, encoding='utf-8'))['canvases'][0]['elements']
        return [e.get('align') for e in saved], (r.stdout + r.stderr)

    aligns, out = run([])
    m = re.search(r'uicanvas: screen ([\d.]+),([\d.]+) scale ([\d.]+)', out)
    check('the UI tab reports its layout', m is not None, out[-300:])
    if not m: check.stop()
    X, Y, S = map(float, m.groups())
    at = lambda x, y: '%d,%d' % (round(X + (x + 0.5) * S), round(Y + (y + 0.5) * S))
    first = ['--click', at(200, 28), '--wait', '5']
    pick = lambda label: ['--click', '@ui.align', '--wait', '5', '--click', '@ui.align/' + label, '--wait', '5']

    aligns, out = run(first + pick('Right'))
    check('Right is saved', aligns == ['right', 'center'], (aligns, out[-600:]))
    aligns, out = run(first + pick('Right') + pick('Centre') + ['--key', 'ctrl+z', '--wait', '5'])
    check('one pick is one undo step', aligns == ['right', 'center'], aligns)
    aligns, out = run(first + ['--keydown', 'ctrl', '--wait', '5', '--click', at(200, 68), '--wait', '5', '--keyup', 'ctrl', '--wait', '5'] +
                      pick('Right'))
    check('with both selected the row says mixed', re.search(r'align mixed', out) is not None, out[-600:])
    check('and one pick sets both', aligns == ['right', 'right'], aligns)
    aligns, out = run(['--click', at(200, 68), '--wait', '5'] + pick('Left'))
    check('Left has no key', aligns == [None, None], aligns)
