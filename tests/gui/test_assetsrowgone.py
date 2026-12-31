# The Assets row at the foot of the Scene panel is gone: the Project tab does
# what it did, and the object rows have its height.
import re, os, tempfile
from support.editor import launch
from support.projects import copy_courtyard
from support.script import W, click


def test_assetsrowgone(editor, check):
    project = copy_courtyard()
    shot = os.path.join(tempfile.mkdtemp(), 'shot.png')
    r = launch([editor, '--size', '1600x960', '--project', project] + W(10) + ['--screenshot', shot], timeout=200)
    ctl = {m[0]: tuple(map(int, m[1:])) for m in re.findall(r'^control (\S+) at (\d+),(\d+) (\d+),(\d+)$', r.stdout + r.stderr, re.M)}
    check('there is no Assets row', 'scene.assets' not in ctl, ctl.get('scene.assets'))
    check('the Project tab is there', 'tab_project' in ctl, sorted(ctl)[:20])
    # The panel ends a gutter above the status bar; the rows run down to it.
    check('the rows reach the foot of the panel', 960 - ctl['treelist.panel'][3] < 40, ctl['treelist.panel'])
