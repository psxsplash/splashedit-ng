# Help > Third-Party Licences, driven through the GUI: one collapsing header per
# dependency (editor/licences.hh, generated from cmake/licences_list.cmake), named
# licences/<name>; opening one shows its licence text in licences/<name>/text,
# which must have drawn text. The About page's Licences button reaches the same
# window; Escape and Close dismiss it.
import os, re, shutil, tempfile
from support import TESTS as here
from support.editor import launch
from support.png import read_png_rows as readpng

OPEN = ['--click', '@menu.help', '--wait', '3', '--click', '@menu.help/Third-Party Licences', '--wait', '5']
VIA_ABOUT = ['--click', '@menu.help', '--wait', '3', '--click', '@menu.help/About SplashEdit', '--wait', '5',
             '--click', '@about/licences', '--wait', '5']
HEADERS = ['splashedit-ng', 'Dear ImGui', 'SDL3', 'FreeType', 'zlib', 'pcsx-redux/support', 'Inter (font)']


def textPixels(rows, rect):
    x0, y0, x1, y1 = rect
    n = 0
    for y in range(max(0, y0), min(len(rows), y1)):
        for x in range(max(0, x0), min(len(rows[0]), x1)):
            if sum(rows[y][x]) > 3 * 110:
                n += 1
    return n


def test_licences(editor, check):
    example = os.path.join(here, '..', 'examples', 'courtyard')
    work = tempfile.mkdtemp()
    settings = os.path.join(work, 'prefs', 'play.cfg')
    ENV = dict(os.environ, SPLASHEDIT_REDUX='/nonexistent/pcsx-redux')

    def run(args, size='1600x960'):
        project = os.path.join(tempfile.mkdtemp(), 'courtyard')
        shutil.copytree(example, project)
        shot = os.path.join(project, 'shot.png')
        cmd = [editor, '--size', size, '--project', project, '--play-settings', settings, '--wait', '5'] + args + \
            ['--wait', '5', '--screenshot', shot]
        r = launch(cmd, env=ENV, timeout=180)
        lines = (r.stdout + r.stderr).strip().splitlines()
        named = {}
        for l in lines:
            m = re.match(r'control (licences/.+|about/.+) at (-?\d+),(-?\d+) (-?\d+),(-?\d+)$', l)
            if m:
                named[m.group(1)] = tuple(int(v) for v in m.groups()[1:])
        if shot and os.path.exists(shot):
            keep = os.environ.get('LICENCES_SHOT')
            if keep:
                shutil.copy(shot, keep)
        return named, readpng(shot) if os.path.exists(shot) else [], lines

    named, rows, lines = run(OPEN)
    check('the window lists the headers', all('licences/' + h in named for h in HEADERS), sorted(named)[:30])
    check('the window has a list and a Close button', 'licences/list' in named and 'licences/close' in named, sorted(named)[:30])
    check('no text shown while every header is collapsed', not any(k.endswith('/text') for k in named), sorted(named)[:30])

    for h in ('zlib', 'FreeType'):
        named, rows, lines = run(OPEN + ['--click', '@licences/' + h, '--wait', '3'])
        t = 'licences/%s/text' % h
        check(h + ': opening its header shows the text', t in named, sorted(named)[:30])
        check(h + ': the text drew', t in named and rows and textPixels(rows, named[t]) >= 200,
              textPixels(rows, named[t]) if t in named and rows else None)

    named, rows, lines = run(VIA_ABOUT)
    check('About > Licences opens the window', 'licences/close' in named and 'about/close' not in named, sorted(named)[:30])
    named, rows, lines = run(OPEN + ['--key', 'escape', '--wait', '3'])
    check('Escape closes it', not named, sorted(named)[:30])
    named, rows, lines = run(OPEN + ['--click', '@licences/close', '--wait', '3'])
    check('Close closes it', not named, sorted(named)[:30])
