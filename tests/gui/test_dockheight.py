# The bottom dock keeps one height whichever tab is in front (splashedit-ng#524),
# driven through the GUI on the courtyard example. A dock tab's rect starts at the
# top of the panel in front, so that is where the dock's height is read.
#  - Project, Timeline, Console and Frame show at the same height.
#  - Dragged from one tab, the dock is at the new height on the others.
#  - The height is saved in the play settings (dock_height=) and read back.
import json, os, shutil, tempfile
from support import TESTS as here
from support.editor import launch
from support.script import W, click


TIMELINE = ('--timeline', 'intro')


def test_dockheight(editor, check):
    example = os.path.join(here, '..', 'examples', 'courtyard')
    dump = os.path.join(here, 'fixtures', 'frame', 'frame.gpd')
    work = tempfile.mkdtemp()

    def run(name, args, extra=(), cfg='console_docked=1\n'):
        """The dock tabs' rects once `args` have run, and the settings saved."""
        project = os.path.join(tempfile.mkdtemp(), 'p')
        shutil.copytree(example, project)
        scene = os.path.join(project, 'courtyard.scene')
        s = json.load(open(scene, encoding='utf-8'))
        s['cutscenes'] = [{'name': 'intro', 'durationFrames': 150, 'audioEvents': [], 'tracks': []}]
        json.dump(s, open(scene, 'w', encoding='utf-8'), indent=1)
        settings = os.path.join(work, name + '.cfg')
        open(settings, 'w').write(cfg)
        r = launch([editor, '--size', '1600x960', '--project', project, '--scene', scene,
                    '--play-settings', settings, *extra] + W(10) + args + W(10) +
                   ['--screenshot', os.path.join(work, name + '.png')], timeout=200)
        lines = (r.stdout + r.stderr).splitlines()
        missing = [l for l in lines if 'no such control drawn' in l]
        check(name + ': every control the script names was drawn', not missing, missing)
        rects = {}
        for l in lines:
            if l.startswith('control ') and ' at ' in l:
                cname, at = l[len('control '):].rsplit(' at ', 1)
                rects[cname] = tuple(int(v) for v in at.replace(' ', ',').split(','))
        return rects, open(settings).read()

    def top(rects):
        return rects['tab_project'][1]

    # 1. The same height behind every tab.
    tops = {}
    for tab in ('project', 'timeline', 'console'):
        rects, _ = run(tab, click('tab_' + tab), TIMELINE)
        tops[tab] = top(rects)
    rects, _ = run('frame', click('tab_frame'), ['--frame', dump])
    tops['frame'] = top(rects)
    print('dock tops', tops, work)
    check('the dock is as high behind every tab', len(set(tops.values())) == 1, tops)

    # 2. Dragged up on the Project tab, it stays there on the Timeline and the Console; saved.
    drag = click('tab_project') + ['--drag', '@tab_project,0,-25,0,-125'] + W(3)
    before = tops['project']
    for tab in ('project', 'timeline', 'console'):
        rects, cfg = run('dragged-' + tab, drag + (click('tab_' + tab) if tab != 'project' else []), TIMELINE)
        check('dragged 100 px on Project, then ' + tab, top(rects) == before - 100, (before, top(rects)))
        check('the height is saved', any(l.startswith('dock_height=') for l in cfg.splitlines()), cfg)

    # 3. The next start has it.
    rects, _ = run('restart', [], cfg=cfg)
    check('the next start has the saved height', top(rects) == before - 100, (before, top(rects)))
