# The UI tab's borders toggle in the header (splashedit-ng#540), on tests/ui with a box
# in the middle of the screen.
# The screen is drawn at a whole scale, so without borders every canvas pixel
# is one block of one colour; a border breaks the blocks it runs through.
#  - Borders are on at first and the toggle hides every one of them.
#  - Hidden, the element under the pointer and the selected one still have theirs.
#  - The toggle is kept in Play's settings for the next start.
import os, re, tempfile
from support.editor import launch
from support.png import read_png_rgb
from support.projects import ui_project_dir


def broken_blocks(img, screen, scale):
    """The canvas pixels on the screenshot that are not one colour."""
    x0, y0, x1, y1 = screen
    rows = img[2]
    n = 0
    for y in range(y0, y1, scale):
        spans = [rows[y + k][x0 * 3:x1 * 3] for k in range(scale)]
        for x in range(0, (x1 - x0) * 3, scale * 3):
            first = spans[0][x:x + 3]
            n += any(s[x:x + scale * 3] != first * scale for s in spans)
    return n


def middle_box(s):
    s['canvases'][0]['elements'].append({'type': 'box', 'name': 'middle', 'rect': [140, 90, 40, 60], 'color': [0.2, 0.2, 0.2]})


def test_uiborders(editor, check, keep):
    settings = os.path.join(tempfile.mkdtemp(), 'play.cfg')

    def run(name, args):
        out = os.path.abspath(keep) + '-' + name + '.png' if keep else os.path.join(tempfile.mkdtemp(), 'shot.png')
        r = launch([editor, '--size', '1600x960', '--project', ui_project_dir(middle_box), '--ui', '--play-settings', settings,
                    '--wait', '10'] + args + ['--wait', '20', '--screenshot', out], timeout=300)
        text = r.stdout + r.stderr
        rect = re.findall(r'^control ui\.screen at (\d+),(\d+) (\d+),(\d+)$', text, re.M)
        scale = re.findall(r'uicanvas: screen \S+ scale (\d+) ', text)
        missing = [l for l in text.splitlines() if 'no such control drawn' in l]
        check(name + ': the editor drew the screen at a whole scale of 2 or more',
              rect and scale and int(scale[-1]) >= 2 and not missing and os.path.exists(out), (rect, scale, missing, text[-300:]))
        if not (rect and scale):
            check.stop()
        saved = dict(l.split('=', 1) for l in open(settings, encoding='utf-8').read().splitlines()) if os.path.exists(settings) else {}
        blocks = broken_blocks(read_png_rgb(out), tuple(map(int, rect[-1])), int(scale[-1]))
        print('     %s: %d blocks' % (name, blocks))
        return blocks, saved.get('ui_borders')

    away = ['--move', '1100,940']
    n, _ = run('on', away)
    check('every element has a border at first', n > 1000, n)
    n, saved = run('off', ['--click', '@ui.borders'] + away)
    check('the toggle hides them all', n == 0, n)
    check('and is saved', saved == '0', saved)
    n, _ = run('again', away)
    check('they stay hidden at the next start', n == 0, n)
    n, _ = run('hover', ['--move', '@ui.screen'])
    check('the element under the pointer has one, and no other', 0 < n < 500, n)
    n, _ = run('select', ['--click', '@ui.screen'] + away)
    check('the selected element has one with its handles, and no other', 0 < n < 1000, n)
    n, saved = run('back', ['--click', '@ui.borders'] + away)
    check('the toggle shows them again', n > 1000 and saved == '1', (n, saved))
