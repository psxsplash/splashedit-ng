# Title-bar menu marks, driven through the GUI: an on/off item that is on
# shows a check mark, and the picked option of a group (tool, look, console
# count) shows a dot. The editor names each mark <menu>/<label>/check or
# <menu>/<label>/dot while the menu is open, and the screenshot is read
# inside each mark for the accent colour, so a named mark that drew nothing
# fails too.
import os, re, shutil, subprocess, tempfile
from support import TESTS as here
from support.editor import launch
from support.png import read_png_rows as readpng


ACCENT = (0x8b, 0x7b, 0xff)


def accentPixels(rows, rect):
    x0, y0, x1, y1 = rect
    n = 0
    for y in range(max(0, y0), min(len(rows), y1 + 1)):
        for x in range(max(0, x0), min(len(rows[0]), x1 + 1)):
            p = rows[y][x]
            if all(abs(p[i] - ACCENT[i]) < 40 for i in range(3)):
                n += 1
    return n


def drawn(marks, rows, name):
    return name in marks and rows and accentPixels(rows, marks[name]) >= 6


TOOLS = ('Hand', 'Move', 'Rotate', 'Scale')


def test_menumark(editor, check):
    example = os.path.join(here, '..', 'examples', 'courtyard')
    work = tempfile.mkdtemp()
    settings = os.path.join(work, 'prefs', 'play.cfg')
    ENV = dict(os.environ, SPLASHEDIT_REDUX='/nonexistent/pcsx-redux')

    def run(args):
        """Runs the editor on a fresh courtyard copy, then `args`, and takes a
    screenshot with the last menu still open. Returns the named marks
    {name: rect} and the screenshot's rows."""
        project = os.path.join(tempfile.mkdtemp(), 'courtyard')
        shutil.copytree(example, project)
        shot = os.path.join(project, 'shot.png')
        cmd = [editor, '--size', '1600x960', '--project', project, '--play-settings', settings, '--wait', '5'] + args + \
            ['--wait', '5', '--screenshot', shot]
        r = launch(cmd, env=ENV, timeout=180)
        lines = (r.stdout + r.stderr).strip().splitlines()
        missing = [l for l in lines if 'no such control drawn' in l]
        check('every control the script names was drawn', not missing, missing)
        marks = {}
        for l in lines:
            m = re.match(r'control (menu\..+/(?:check|dot)) at (-?\d+),(-?\d+) (-?\d+),(-?\d+)$', l)
            if m:
                marks[m.group(1)] = tuple(int(v) for v in m.groups()[1:])
        rows = readpng(shot) if os.path.exists(shot) else []
        return marks, rows

    # View: one tool and one look carry a dot; Project and Snap (on by
    # default) carry check marks.
    marks, rows = run(['--click', '@menu.view', '--wait', '3'])
    tools = [k for k in marks if k.split('/')[1] in TOOLS]
    check('exactly one tool is marked, with a dot', len(tools) == 1 and tools[0].endswith('/dot') and drawn(marks, rows, tools[0]), marks)
    check('PS1 Look, the picked look, shows a dot', drawn(marks, rows, 'menu.view/PS1 Look/dot'), marks)
    check('no option of a group shows a check mark',
          not any(k.endswith('/check') and k.split('/')[1] in TOOLS + ('PS1 Look', 'Clean Look') for k in marks), marks)
    check('Snap on shows a check mark', drawn(marks, rows, 'menu.view/Snap/check'), marks)
    check('Snap on shows no dot', 'menu.view/Snap/dot' not in marks, marks)

    # Snap off: no mark at all; picking Rotate moves the dot to it.
    marks, rows = run(['--click', '@menu.view', '--wait', '3', '--click', '@menu.view/Snap', '--wait', '3', '--click', '@menu.view',
                       '--wait', '3', '--click', '@menu.view/Rotate', '--wait', '3', '--click', '@menu.view', '--wait', '3'])
    check('Snap off shows no mark', not any(k.startswith('menu.view/Snap/') for k in marks), marks)
    check('Rotate, once picked, shows the only tool dot',
          drawn(marks, rows, 'menu.view/Rotate/dot') and [k for k in marks if k.split('/')[1] in TOOLS] == ['menu.view/Rotate/dot'], marks)

    # Players: the picked console count shows a dot. Build: Boot Logo in Test
    # Runs, an on/off item, is a check mark when marked.
    marks, rows = run(['--click', '@menu.build', '--wait', '3', '--click', '@menu.build/Players: 1 player...', '--wait', '3'])
    check('1 Console, the picked count, shows a dot', drawn(marks, rows, 'menu.players/1 Console/dot'), marks)
    marks, rows = run(['--click', '@menu.build', '--wait', '3'])
    logo = [k for k in marks if k.startswith('menu.build/Boot Logo in Test Runs/')]
    check('Boot Logo in Test Runs is a check mark', logo == ['menu.build/Boot Logo in Test Runs/check'] and drawn(marks, rows, logo[0]), logo)

