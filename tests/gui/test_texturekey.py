# The transparent colour of an image without alpha (psxsplash#63), set in the inspector on a
# courtyard copy whose crate.png is opaque: a magenta frame round a green middle. "Use #ff00ff"
# writes crate.png.texture.json, the Scene view stops drawing the frame, Ctrl+Z and Ctrl+Y take
# that back and forth, and splashpack-cli exports the crate as a cutout. Then None removes the
# file, the eyedropper takes the green off the source preview, and one click in the colour wheel
# is one undo step. A broken file shows why and None removes it.
import json, os, shutil, subprocess, tempfile
from support import TESTS as here
from support.editor import run_editor
from support.png import read_png_rows, write_png_rgb_px

W = ['--wait', '5']


def magentas(shot):
    """Magenta pixels, at any brightness, in the Scene view (left of the inspector)."""
    rows = read_png_rows(shot)
    h, w = len(rows), len(rows[0])
    return sum(1 for y in range(80, h - 260) for x in range(300, w - 420)
               for r, g, b in [rows[y][x]] if g < 12 and r > 60 and abs(r - b) < 12)


def test_texturekey(editor, cli, keep, check):
    project = os.path.join(tempfile.mkdtemp(), 'courtyard')
    shutil.copytree(os.path.join(here, '..', 'examples', 'courtyard'), project)
    image = os.path.join(project, 'textures', 'crate.png')
    settings = image + '.texture.json'
    frame = lambda x, y: x < 8 or y < 8 or x >= 24 or y >= 24
    write_png_rgb_px(image, 32, 32, lambda x, y: (255, 0, 255) if frame(x, y) else (0, 200, 0))
    shot = lambda n: os.path.join(project, n + '.png')

    def run(name, *args):
        r = run_editor(editor, project, '--select', 'Crate', '--key', 'f', *W, '--wait-export', '--scroll-to', '@obj.texkey', *W,
                       *args, '--move', '760,940', *W, screenshot=shot(name), timeout=300)
        missing = [l for l in r.out.splitlines() if 'no such control drawn' in l]
        check(name + ': the editor exits 0 and drew every control', r.returncode == 0 and not missing, missing or r.out[-400:])
        return r.out

    def saved():
        return json.load(open(settings, encoding='utf-8')) if os.path.exists(settings) else None

    magenta = ['--click', '@obj.texkey', *W, '--click', '@obj.texkey.magenta', '--wait', '15']
    run('set', '--shot', shot('before'), *magenta, '--shot', shot('keyed'), '--key', 'ctrl+z', '--wait', '15', '--shot', shot('undone'),
        '--key', 'ctrl+y', '--wait', '15')
    check('the file names the colour', saved() == {'version': 1, 'transparent': '#ff00ff'}, saved())
    seen = [magentas(shot(n)) for n in ('before', 'keyed', 'undone', 'set')]
    check('the Scene view draws the frame only without the key', seen[0] > 500 and seen[1] == 0 and seen[2] > 500 and seen[3] == 0, seen)

    pack = os.path.join(project, 'out.splashpack')
    export = lambda: subprocess.run([cli, 'export', os.path.join(project, 'courtyard.scene'), '-o', pack], capture_output=True, text=True)
    r = export()
    check('splashpack-cli exports it', r.returncode == 0, (r.stdout + r.stderr)[-300:])

    run('none', '--click', '@obj.texkey.none', '--wait', '10')
    check('None removes the file', saved() is None, saved())

    run('picked', '--click', '@obj.texkey.pick', *W, '--click', '@tex.pick', '--wait', '10')
    check('the eyedropper takes the green under it', saved() == {'version': 1, 'transparent': '#00c800'}, saved())

    run('wheel', '--click', '@obj.texkey', *W, '--click', '@obj.texkey.wheel,-60,-20', *W, '--key', 'escape', '--wait', '10')
    wheel = saved()
    check('the wheel sets another colour', wheel and wheel['transparent'] not in ('#00c800', '#ff00ff'), wheel)
    run('wheelundo', '--click', '@obj.texkey', *W, '--click', '@obj.texkey.wheel,-40,20', *W, '--key', 'escape', '--wait', '10',
        '--key', 'ctrl+z', '--wait', '10')
    check('one Ctrl+Z undoes the click in the wheel', saved() == wheel, (saved(), wheel))

    open(settings, 'w').write('{"version": 1, "transparent": "pink"}')
    r = export()
    check('a broken file fails the export, which names it', r.returncode != 0 and 'crate.png.texture.json' in r.stdout + r.stderr,
          (r.stdout + r.stderr)[-300:])
    run('broken', '--scroll-to', '@obj.texkey.error', *W, '--shot', shot('error'), '--click', '@obj.texkey.none', '--wait', '10')
    check('None removes a broken file', not os.path.exists(settings))

    if keep:
        os.makedirs(keep, exist_ok=True)
        for n in ('before', 'keyed', 'undone', 'set', 'none', 'picked', 'wheel', 'error', 'broken'):
            if os.path.exists(shot(n)): shutil.copy(shot(n), os.path.join(keep, 'texturekey-' + n + '.png'))
