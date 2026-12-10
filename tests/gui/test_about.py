# Help > About SplashEdit, driven through the GUI: the page opens from the
# Help menu and shows every supporter (ui/about_supporters.hh), in order, in
# 4 columns on a wide window and 2 on a narrow one, then the line on joining
# "The PlayStation" tier and its button. The editor names each supporter's
# cell about/supporter/<name> and the line about/join-line; the screenshot is
# read inside each for text, so a named cell that drew nothing fails too.
# Escape closes the page.
import os, re, shutil, subprocess, tempfile, zlib, struct
from support import TESTS as here
from support.editor import launch


def readpng(path):
    """RGB rows of an 8-bit RGB or RGBA PNG, without third-party modules."""
    data = open(path, 'rb').read()
    pos, idat, w = 8, b'', 0
    while pos < len(data):
        n, kind = struct.unpack('>I4s', data[pos:pos + 8])
        body = data[pos + 8:pos + 8 + n]
        if kind == b'IHDR':
            w, h, depth, ctype = struct.unpack('>IIBB', body[:10])
            bpp = 4 if ctype == 6 else 3
        elif kind == b'IDAT':
            idat += body
        pos += 12 + n
    raw = zlib.decompress(idat)
    rows, prev, stride = [], bytearray(w * bpp), w * bpp
    for y in range(h):
        f = raw[y * (stride + 1)]
        line = bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
        for i in range(stride):
            a = line[i - bpp] if i >= bpp else 0
            b = prev[i]
            c = prev[i - bpp] if i >= bpp else 0
            if f == 1:
                line[i] = (line[i] + a) & 255
            elif f == 2:
                line[i] = (line[i] + b) & 255
            elif f == 3:
                line[i] = (line[i] + (a + b) // 2) & 255
            elif f == 4:
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                line[i] = (line[i] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        rows.append([tuple(line[x * bpp:x * bpp + 3]) for x in range(w)])
        prev = line
    return rows


def textPixels(rows, rect):
    """Pixels in `rect` light enough to be the page's text (the card is dark)."""
    x0, y0, x1, y1 = rect
    n = 0
    for y in range(max(0, y0), min(len(rows), y1)):
        for x in range(max(0, x0), min(len(rows[0]), x1)):
            if sum(rows[y][x]) > 3 * 110:
                n += 1
    return n


def test_about(editor, check):
    example = os.path.join(here, '..', 'examples', 'courtyard')
    work = tempfile.mkdtemp()
    settings = os.path.join(work, 'prefs', 'play.cfg')
    ENV = dict(os.environ, SPLASHEDIT_REDUX='/nonexistent/pcsx-redux')
    SUPPORTERS = ['Cheeba Digga', 'Jakob Davinroy', 'MiniStumpy']
    OPEN = ['--click', '@menu.help', '--wait', '3', '--click', '@menu.help/About SplashEdit', '--wait', '5']

    def run(size, args):
        """Runs the editor `size` big on a fresh courtyard copy, then `args`, and
    takes a screenshot. Returns the named controls {name: rect} and the
    screenshot's rows."""
        project = os.path.join(tempfile.mkdtemp(), 'courtyard')
        shutil.copytree(example, project)
        shot = os.path.join(project, 'shot.png')
        cmd = [editor, '--size', size, '--project', project, '--play-settings', settings, '--wait', '5'] + args + \
            ['--wait', '5', '--screenshot', shot]
        r = launch(cmd, env=ENV, timeout=180)
        lines = (r.stdout + r.stderr).strip().splitlines()
        missing = [l for l in lines if 'no such control drawn' in l]
        check(size + ': every control the script names was drawn', not missing, missing)
        named = {}
        for l in lines:
            m = re.match(r'control (about/.+) at (-?\d+),(-?\d+) (-?\d+),(-?\d+)$', l)
            if m:
                named[m.group(1)] = tuple(int(v) for v in m.groups()[1:])
        rows = readpng(shot) if os.path.exists(shot) else []
        return named, rows

    def columns(named):
        """How many supporters share the first row."""
        ys = [named['about/supporter/' + s][1] for s in SUPPORTERS if 'about/supporter/' + s in named]
        return sum(1 for y in ys if ys and y == ys[0])

    for size, cols in (('1600x960', 4), ('900x700', 2)):
        named, rows = run(size, OPEN)
        cells = ['about/supporter/' + s for s in SUPPORTERS]
        check(size + ': every supporter has a cell', all(c in named for c in cells), sorted(named))
        check(size + ': no other supporter is shown', sorted(k for k in named if k.startswith('about/supporter/')) == sorted(cells),
              sorted(named))
        check(size + ': each supporter cell drew text', rows and all(c in named and textPixels(rows, named[c]) >= 20 for c in cells),
              [(c, textPixels(rows, named[c]) if rows and c in named else None) for c in cells])
        order = [(named[c][1], named[c][0]) for c in cells if c in named]
        check(size + ': supporters in order, row by row', order == sorted(order), order)
        want = min(cols, len(SUPPORTERS))
        check(size + ': %d on the first row (%d columns)' % (want, cols), columns(named) == want, columns(named))
        check(size + ': the join line is drawn under the names',
              'about/join-line' in named and rows and textPixels(rows, named['about/join-line']) >= 100 and
              all(named['about/join-line'][1] >= named[c][3] for c in cells if c in named), named.get('about/join-line'))
        for b in ('about/join', 'about/discord', 'about/docs', 'about/website', 'about/close'):
            check(size + ': ' + b + ' is drawn', b in named, sorted(named))

    # Escape closes it; so does Close.
    named, rows = run('1600x960', OPEN + ['--key', 'escape', '--wait', '3'])
    check('Escape closes the page', not named, sorted(named))
    named, rows = run('1600x960', OPEN + ['--click', '@about/close', '--wait', '3'])
    check('Close closes the page', not named, sorted(named))

