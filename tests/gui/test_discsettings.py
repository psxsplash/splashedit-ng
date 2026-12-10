# The Disc section (the inspector's Project settings tab), driven through the GUI on copies of the
# courtyard: type a volume label (typed letters are upper-cased and anything
# but A-Z 0-9 _ dropped as they are typed), switch the Licence dropdown
# between None and the built-in psxsplash licence (the default, also for an
# older disc.json's empty licence), and open projects whose disc.json names
# a licence file of the wrong size or one that is not there, which show a
# warning line under the dropdown. Every change is saved to disc.json at once
# and is not a scene edit. The editor prints the settings ("disc: volume
# MYGAME", "disc: volume default", "disc: licence none|psxsplash|<file
# name>", "disc: licence error <message>") whenever they change. Controls are
# clicked by name (--click @disc.volume, --click @disc.licence/psxsplash).
import json, os, shutil, struct, subprocess, tempfile, zlib
from support import TESTS as here
from support.editor import ENV, launch
from support.png import read_png_rgb as png_rgb


def click(name):
    return ['--click', '@' + name, '--wait', '3']



def warn_pixels(shot, rect):
    """How many pixels in `rect` of the shot are the warning orange's hue."""
    _, h, rows = png_rgb(shot)
    x0, y0, x1, y1 = (int(v) for v in rect)
    n = 0
    for y in range(max(y0, 0), min(y1, h)):
        row = rows[y]
        for x in range(x0, x1):
            r, g, b = row[3 * x:3 * x + 3]
            n += r > 120 and r > g + 25 and g > b + 25
    return n


def test_discsettings(editor, check):
    example = os.path.join(here, '..', 'examples', 'courtyard')
    # The Disc section is in the inspector's Project settings tab (#343); folding
    # VRAM layout above it brings it into view.
    FOLDS = ['--click', '@inspector.tab/Project settings', '--wait', '3', '--click', '@s_vram', '--wait', '5']

    def run(args, files=None):
        """Runs the editor on a fresh courtyard copy (the scene inspector shows),
    with `files` ({name: bytes}) written into it first, folds the sections
    above Disc, then `args`. Returns the printed disc: lines, all output
    lines, disc.json's contents (None when there is none), the named
    controls and the screenshot."""
        project = os.path.join(tempfile.mkdtemp(), 'courtyard')
        shutil.copytree(example, project)
        for name, data in (files or {}).items():
            with open(os.path.join(project, name), 'wb') as fh:
                fh.write(data)
        shot = os.path.join(project, 'shot.png')
        cmd = [editor, '--size', '1600x960', '--project', project, '--wait', '5'] + FOLDS + args + ['--wait', '5', '--screenshot', shot]
        r = launch(cmd, timeout=180)
        lines = (r.stdout + r.stderr).strip().splitlines()
        missing = [l for l in lines if 'no such control drawn' in l]
        check('every control the script names was drawn', not missing, missing)
        path = os.path.join(project, 'disc.json')
        data = json.load(open(path)) if os.path.exists(path) else None
        controls = {}
        for l in lines:
            if l.startswith('control ') and ' at ' in l:
                name, at = l[len('control '):].split(' at ')
                a, b = at.split(' ')
                controls[name] = tuple(float(v) for v in a.split(',') + b.split(','))
        return [l for l in lines if l.startswith('disc:')], lines, data, controls, shot

    # Untouched: the defaults, nothing written, no warning.
    discs, lines, data, controls, _ = run([])
    check('the defaults are printed once', discs == ['disc: volume default', 'disc: licence psxsplash'], discs)
    check('nothing touched writes no disc.json', data is None, data)
    check('the section shows its controls', all(n in controls for n in ('s_disc', 'disc.volume', 'disc.licence')), sorted(controls))
    check('no warning line on the default licence', 'disc.error' not in controls, controls.get('disc.error'))

    # Typing: "my game" lands as MYGAME (upper-cased, the space dropped as typed).
    discs, lines, data, controls, _ = run(click('disc.volume') + ['--text', 'my game', '--key', 'enter', '--wait', '3'])
    check('the typed volume is upper-cased and filtered in disc.json', (data or {}).get('volume') == 'MYGAME', data)
    check('the volume change is printed', discs[:2] == ['disc: volume default', 'disc: licence psxsplash'] and
          'disc: volume MYGAME' in discs, discs)
    check('disc.json is no scene edit', 'unsaved changes: no' in lines, [l for l in lines if l.startswith('unsaved')])

    # None from the dropdown is saved as "none".
    discs, lines, data, controls, _ = run(click('disc.licence') + click('disc.licence/None'))
    check('None is saved in disc.json', data == {'volume': '', 'licence': 'none'}, data)
    check('the licence change is printed', discs == ['disc: volume default', 'disc: licence psxsplash', 'disc: licence none'], discs)
    check('no licence shows no warning line', 'disc.error' not in controls, controls.get('disc.error'))

    # Back to psxsplash from a disc.json that says none.
    nolic = {'disc.json': json.dumps({'volume': '', 'licence': 'none'}).encode()}
    discs, lines, data, controls, _ = run(click('disc.licence') + click('disc.licence/psxsplash'), nolic)
    check('psxsplash is saved in disc.json', data == {'volume': '', 'licence': 'psxsplash'}, data)
    check('the change from none is printed', discs == ['disc: volume default', 'disc: licence none', 'disc: licence psxsplash'], discs)
    check('the built-in licence shows no warning', 'disc.error' not in controls, controls.get('disc.error'))

    # An older disc.json with an empty licence reads as the psxsplash licence.
    legacy = {'disc.json': json.dumps({'volume': '', 'licence': ''}).encode()}
    discs, lines, data, controls, _ = run([], legacy)
    check('an empty licence reads as psxsplash', discs == ['disc: volume default', 'disc: licence psxsplash'], discs)
    check('opening it leaves the empty licence as it was', data == {'volume': '', 'licence': ''}, data)

    # A licence file of 1000 bytes, named in disc.json before the editor starts.
    bad = {'bad.dat': bytes(1000), 'disc.json': json.dumps({'volume': '', 'licence': 'bad.dat'}).encode()}
    discs, lines, data, controls, shot = run([], bad)
    errs = [l for l in discs if l.startswith('disc: licence error ')]
    check('the file licence is printed by name', 'disc: licence bad.dat' in discs, discs)
    check('the bad size is printed as an error naming 1000', len(errs) == 1 and '1000 bytes' in errs[0], discs)
    check('the warning line is drawn', 'disc.error' in controls, sorted(controls))
    if 'disc.error' in controls:
        n = warn_pixels(shot, controls['disc.error'])
        check('the warning line is warning-coloured', n > 40, n)
    check('opening it leaves disc.json as it was', data == {'volume': '', 'licence': 'bad.dat'}, data)

    # A licence file that is not there.
    gone = {'disc.json': json.dumps({'volume': 'X', 'licence': 'gone.dat'}).encode()}
    discs, lines, data, controls, shot = run([], gone)
    errs = [l for l in discs if l.startswith('disc: licence error ')]
    check('a missing licence file is printed as an error', len(errs) == 1 and 'Cannot read' in errs[0] and 'gone.dat' in errs[0], discs)
    check('the warning line is drawn for it', 'disc.error' in controls, sorted(controls))

