#!/usr/bin/env python3
"""Window chrome check (#162): the maximize button shows the restore icon
while the window is maximized.

Usage: python3 -m pytest tests/gui/test_chromebutton.py --editor <splashedit> [--keep out.png]
Reads the button name, the window state (--hittest) and the drawn glyph in
a normal window and in one drawn as maximized."""
import os, shutil, struct, subprocess, tempfile, zlib
from support import TESTS as here
from support.editor import launch
from support.png import read_png_rgb as png_rgb




def glyph(shot, r):
    """Vertical strokes inside the button: runs of adjacent columns holding at
    least four bright pixels. A square has two (its sides); the restore icon
    has three (the front square's sides and the back square's right edge)."""
    w, h, rows = png_rgb(shot)
    x0, y0, x1, y1 = (int(v) for v in r)
    bright = [sum(1 for y in range(y0, y1) if sum(rows[y][3 * x:3 * x + 3]) > 300) for x in range(x0, x1)]
    strokes, inside = 0, False
    for n in bright:
        if n >= 4 and not inside:
            strokes += 1
        inside = n >= 4
    return strokes


def test_chromebutton(editor, keep, check):
    out_png = keep
    example = os.path.join(here, '..', 'examples', 'courtyard')

    def run(args):
        project = os.path.join(tempfile.mkdtemp(), 'courtyard')
        shutil.copytree(example, project)
        shot = os.path.join(project, 'shot.png')
        cmd = [editor, '--size', '1600x960', '--project', project] + args + ['--wait', '10', '--hittest', '800,500',
                                                                              '--screenshot', shot]
        r = launch(cmd, env=os.environ, timeout=180)
        lines = (r.stdout + r.stderr).strip().splitlines()
        controls = {}
        for l in lines:
            if l.startswith('control ') and ' at ' in l:
                name, at = l[len('control '):].split(' at ')
                a, b = at.split(' ')
                controls[name] = tuple(float(v) for v in a.split(',') + b.split(','))
        maxed = next((l.split('maximized=')[1].split()[0] for l in lines if l.startswith('hittest: ')), None)
        return lines, controls, shot, maxed

    lines, c0, shot0, m0 = run([])
    check('a fresh window is not maximized', m0 == '0', m0)
    check('the button is named chrome.maximize', 'chrome.maximize' in c0 and 'chrome.restore' not in c0, sorted(k for k in c0 if k.startswith('chrome')))
    g0 = glyph(shot0, c0.get('chrome.maximize', (0, 0, 0, 0)))
    print('glyph normal', g0)
    check('it draws a single square', g0 == 2, g0)

    # Under xvfb there is no window manager, so SDL_MaximizeWindow never sets
    # the maximized flag; --assume-maximized draws the chrome as if it had.
    lines, c1, shot1, m1 = run(['--assume-maximized'])
    check('the button is then named chrome.restore', 'chrome.restore' in c1 and 'chrome.maximize' not in c1, sorted(k for k in c1 if k.startswith('chrome')))
    g1 = glyph(shot1, c1.get('chrome.restore', (0, 0, 0, 0)))
    print('glyph maximized', g1)
    check('it draws the restore icon', g1 == 3, g1)
    if out_png:
        shutil.copy(shot1, out_png)
