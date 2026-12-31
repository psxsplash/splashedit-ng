# The Scene panel and the Inspector are resized at their inner edge, kept in
# the play settings (tree_width=, inspector_width=), and the middle keeps room.
import os, re, tempfile
from support.editor import launch
from support.projects import copy_courtyard
from support.script import W


def test_sidecolumns(editor, check):
    project = copy_courtyard()
    settings = os.path.join(tempfile.mkdtemp(), 'play.cfg')

    def run(args=[], size='1600x960'):
        r = launch([editor, '--size', size, '--project', project, '--play-settings', settings] + W(5) + args + W(5) +
                   ['--screenshot', os.path.join(os.path.dirname(settings), 'shot.png')], timeout=200)
        out = r.stdout + r.stderr
        m = re.findall(r'^control vp\.view at (\d+),(\d+) (\d+),(\d+)$', out, re.M)
        check('the Scene view was drawn', m, out[-300:])
        if not m:
            check.stop()
        x0, _, x1, _ = map(int, m[-1])
        saved = dict(l.split('=', 1) for l in open(settings).read().splitlines()) if os.path.exists(settings) else {}
        return x0, x1, saved

    def drag(x, dx):
        return ['--drag', '%d,500,%d,500,0' % (x, x + dx)] + W(3)

    left, right, _ = run()
    check('the columns start at 272 and 352', (left, right) == (280, 1240), (left, right))
    x0, x1, saved = run(drag(left - 2, 60))
    check('the Scene panel is dragged wider', (x0, x1) == (left + 60, right), (x0, x1))
    check('and saved', saved.get('tree_width') == '332', saved.get('tree_width'))
    x0, x1, saved = run(drag(right + 2, -48))
    check('the Inspector is dragged wider', (x0, x1) == (left + 60, right - 48), (x0, x1))
    check('and saved', saved.get('inspector_width') == '400', saved.get('inspector_width'))
    check('the next start has both', run()[:2] == (x0, x1), run()[:2])
    x0, x1, _ = run(drag(x0 - 2, 900))
    check('the middle keeps room', x1 - x0 >= 680, x1 - x0)
    x0, x1, _ = run(drag(x0 - 2, -900))
    check('the Scene panel keeps a width', 210 <= x0 - 8 <= 230, x0 - 8)
    x0, x1, _ = run(drag(x1 + 2, 900))
    check('and so does the Inspector', 290 <= 1600 - 8 - x1 <= 310, 1600 - 8 - x1)
