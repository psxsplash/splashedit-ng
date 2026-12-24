# Title-bar submenus give way to the menu they open from (#464), driven
# through the GUI on View > Panels and View > Timeline:
#  - with one submenu open, moving the mouse onto the other submenu's row
#    swaps them, and onto a plain row of the View menu closes it;
#  - with a submenu open, a plain row of the View menu still clicks
#    (Wireframe turns on and shows its check when View is opened again);
#  - moving from a submenu's row towards one of its own rows keeps it open,
#    though the path crosses the View rows below it.
import os, re, shutil, tempfile
from support import TESTS as here
from support.editor import launch


VIEW = ['--click', '@menu.view', '--wait', '3']


def test_submenuhover(editor, check):
    example = os.path.join(here, '..', 'examples', 'courtyard')
    work = tempfile.mkdtemp()
    settings = os.path.join(work, 'prefs', 'play.cfg')
    ENV = dict(os.environ, SPLASHEDIT_REDUX='/nonexistent/pcsx-redux')

    def run(args, shot):
        """Runs the editor on a fresh courtyard copy, then `args`, and returns
    the controls drawn in the last frame {name: (x0, y0, x1, y1)}."""
        project = os.path.join(tempfile.mkdtemp(), 'courtyard')
        shutil.copytree(example, project)
        cmd = [editor, '--size', '1600x960', '--project', project, '--play-settings', settings, '--wait', '5'] + args + \
            ['--wait', '5', '--screenshot', os.path.join(work, shot)]
        r = launch(cmd, env=ENV, timeout=180)
        lines = (r.stdout + r.stderr).strip().splitlines()
        missing = [l for l in lines if 'no such control drawn' in l]
        check(shot + ': every control the script names was drawn', not missing, missing)
        rects = {}
        for l in lines:
            m = re.match(r'control (.+) at (-?\d+),(-?\d+) (-?\d+),(-?\d+)$', l)
            if m:
                rects[m.group(1)] = tuple(int(v) for v in m.groups()[1:])
        return rects

    subs = lambda c: sorted(k for k in c if k.startswith('menu.view/') and k.endswith('#popup'))
    PANELS, TIMELINE = 'menu.view/Panels#popup', 'menu.view/Timeline#popup'

    # Positive control: clicking Panels opens it.
    c = run(VIEW + ['--click', '@menu.view/Panels', '--wait', '3'], 'panels.png')
    check('Panels opens', PANELS in c, subs(c))

    c = run(VIEW + ['--click', '@menu.view/Panels', '--wait', '3', '--move', '@menu.view/Timeline', '--wait', '5'], 'to-timeline.png')
    check('hovering Timeline closes Panels', PANELS not in c, subs(c))
    check('hovering Timeline opens Timeline', TIMELINE in c and 'menu.view/Timeline/Timeline' in c, subs(c))

    c = run(VIEW + ['--click', '@menu.view/Timeline', '--wait', '3', '--move', '@menu.view/Panels', '--wait', '5'], 'to-panels.png')
    check('hovering Panels closes Timeline', TIMELINE not in c, subs(c))
    check('hovering Panels opens Panels', PANELS in c and 'menu.view/Panels/Console' in c, subs(c))

    for name in ('Panels', 'Timeline'):
        c = run(VIEW + ['--click', '@menu.view/' + name, '--wait', '3', '--move', '@menu.view/Wireframe', '--wait', '5'],
                name.lower() + '-to-plain.png')
        check('hovering Wireframe closes ' + name, not subs(c), subs(c))
        check('the View menu stays open', 'menu.view#popup' in c, sorted(k for k in c if k.startswith('menu.')))

    c = run(VIEW, 'wireframe-off.png')
    check('Wireframe starts off', 'menu.view/Wireframe' in c and 'menu.view/Wireframe/check' not in c,
          sorted(k for k in c if k.startswith('menu.view/Wireframe')))
    for name in ('Panels', 'Timeline'):
        c = run(VIEW + ['--click', '@menu.view/' + name, '--wait', '3', '--click', '@menu.view/Wireframe', '--wait', '5'] + VIEW,
                name.lower() + '-click-plain.png')
        check('with %s open, clicking Wireframe turns it on' % name, 'menu.view/Wireframe/check' in c,
              sorted(k for k in c if k.startswith('menu.view/Wireframe')))

    c = run(VIEW + ['--click', '@menu.view/Panels', '--wait', '3', '--move', '@menu.view/Panels/Frame Debugger', '--wait', '5'],
            'toward-child.png')
    check('moving into Panels past the Timeline row keeps Panels open', PANELS in c and TIMELINE not in c, subs(c))
    print('screenshots in ' + work)
