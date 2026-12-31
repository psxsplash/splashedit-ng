# The Player view's H pill has a reset button: back to the engine's 120, saved
# for the project the way a slider release is.
import os, re, tempfile
from support.editor import launch
from support.projects import copy_courtyard
from support.script import W, click


def test_projhreset(editor, check):
    project = copy_courtyard()
    prefs = tempfile.mkdtemp()

    def run(args):
        r = launch([editor, '--size', '1600x960', '--project', project, '--prefs-dir', prefs] + W(5) + args + W(5) +
                   ['--screenshot', os.path.join(prefs, 'shot.png')], timeout=200)
        out = r.stdout + r.stderr
        labels = [int(v) for v in re.findall(r'^playerview: H (\d+) ', out, re.M)]
        missing = [l for l in out.splitlines() if 'no such control drawn' in l]
        check('every control was drawn', not missing, missing)
        return labels

    player = click('vp.camera') + click('camera/Player')
    labels = run(player + ['--drag', '@vp.projh,0,0,-60,0'] + W(3))
    check('the slider moves H off 120', labels and labels[-1] != 120, labels)
    moved = labels[-1] if labels else 120
    check('and it is kept', run(player)[-1:] == [moved], moved)
    labels = run(player + click('vp.projh.reset'))
    check('reset puts 120 back', labels[-1:] == [120] and moved in labels, labels)
    check('and it is kept too', run(player)[-1:] == [120])
