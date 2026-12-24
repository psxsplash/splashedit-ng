# An audio clip's Near and Far, driven through the GUI on the courtyard with an object Sound: each saves its key only
# when it is not the default, the one typed takes the other along so that Far stays more than Near, one Ctrl+Z takes
# both back, and the Scene view draws a circle for each around the object while it is selected and the overlay toggle
# (vp.gizmos) is on.
import json, os, re, shutil, tempfile
from support import TESTS as here
from support.editor import launch
from support.logs import near_colour
from support.png import read_png_rgb
from support.scenejson import find, obj
from support.script import W, typed_scrolled

AUDIO = (0x46, 0xc9, 0x8a)


def test_audiodistance(editor, keep, check):
    example = os.path.join(here, '..', 'examples', 'courtyard')

    def run(args, select='Sound', **fields):
        """Runs the editor on a fresh copy, then `args` and Ctrl+S; returns the saved clip's distances, None for a
        key that is not there, the screenshot and the controls' rects."""
        project = os.path.join(tempfile.mkdtemp(), 'courtyard')
        shutil.copytree(example, project)
        os.makedirs(os.path.join(project, 'audio'))
        shutil.copy(os.path.join(here, 'audio', 'noise22.wav'), os.path.join(project, 'audio', 'noise.wav'))
        scene = os.path.join(project, 'courtyard.scene')
        s = json.load(open(scene, encoding='utf-8'))
        s['objects'].append(obj('Sound', (0, 0.5, 1), [{'type': 'audio', 'clip': 'audio/noise.wav', 'clipName': 'noise',
                                                        'sampleRate': 22050, 'loop': True, 'defaultVolume': 100,
                                                        'trimLeadingSilence': False, **fields}]))
        json.dump(s, open(scene, 'w', encoding='utf-8'), indent=2)
        shot = os.path.join(project, 'shot.png')
        r = launch([editor, '--size', '1600x960', '--project', project, '--select', select] + W(20) + ['--wait-export'] + args +
                   ['--key', 'ctrl+s'] + W(10) + ['--wait-export'] + W(5) + ['--screenshot', shot], timeout=180)
        lines = (r.stdout + r.stderr).splitlines()
        check('the editor ran to its end', r.returncode == 0, (r.returncode, lines[-5:]))
        missing = [l for l in lines if 'no such control drawn' in l or 'scrolls no further' in l]
        check('every control the script names was drawn', not missing, missing)
        rects = {}
        for l in lines:
            m = re.match(r'control (\S+) at (-?\d+),(-?\d+) (-?\d+),(-?\d+)$', l)
            if m: rects[m.group(1)] = tuple(int(v) for v in m.groups()[1:])
        clip = find(json.load(open(scene, encoding='utf-8'))['objects'], 'Sound')['components'][0]
        return (clip.get('nearDistance'), clip.get('farDistance')), shot, rects

    def green(shot, rects):
        """Pixels of the circles' colour in the Scene view, below its toolbar."""
        w, h, rows = read_png_rgb(shot)
        x0, y0, x1, y1 = rects.get('vp.view', (0, 0, 0, 0))
        y0 = max(y0, rects.get('vp.gizmos', (0, 0, 0, y0))[3] + 6)
        return sum(near_colour(rows[y][3 * x:3 * x + 3], AUDIO) for y in range(y0, min(h, y1)) for x in range(max(0, x0), min(w, x1)))

    UNDO = ['--key', 'ctrl+z'] + W(3)
    NEAR, FAR = 'obj.anear', 'obj.afar'

    d, shown, rects = run([])
    check('a save alone writes no keys', d == (None, None), d)
    d, _, _ = run(typed_scrolled(NEAR, '4') + typed_scrolled(FAR, '20'))
    check('4 and 20 are saved', d == (4, 20), d)
    d, _, _ = run(typed_scrolled(FAR, '12'), nearDistance=4, farDistance=20)
    check('the default drops its key', d == (4, None), d)
    d, _, _ = run(typed_scrolled(NEAR, '15'))
    check('a Near past Far takes it along', d[0] == 15 and d[1] is not None and 15 < d[1] < 15.2, d)
    d, _, _ = run(typed_scrolled(NEAR, '15') + UNDO)
    check('one Ctrl+Z takes both back', d == (None, None), d)
    d, _, _ = run(typed_scrolled(FAR, '1'))
    check('a Far short of Near takes it along', d[1] == 1 and d[0] is not None and 0.8 < d[0] < 1, d)
    d, _, _ = run(typed_scrolled(NEAR, '-3') + typed_scrolled(FAR, '5000'))
    check('both stay in the range the splashpack holds', d[0] == 0 and d[1] is not None and 1598 < d[1] <= 1599.01, d)

    _, off, _ = run(['--click', '@vp.gizmos'] + W(5))
    _, other, _ = run([], select='Main Camera')
    _, small, _ = run([], nearDistance=0.5, farDistance=1)
    n = {k: green(v, rects) for k, v in (('shown', shown), ('off', off), ('other', other), ('small', small))}
    print('circle pixels', n)
    check('the circles are drawn', n['shown'] - n['off'] > 300, n)
    check('and only while the object is selected', n['shown'] - n['other'] > 300, n)
    check('at the size of the distances', n['shown'] - n['small'] > 200 and n['small'] - n['other'] > 50, n)
    if keep: shutil.copy(shown, keep)
