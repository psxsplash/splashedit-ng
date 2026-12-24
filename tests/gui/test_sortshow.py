# "Show where" under a draw order warning in the Problems popup puts the Scene
# view's camera at the pose the export measured. A courtyard copy with one of
# its crates pushed a metre into the ground.
import json, os, re, shutil, subprocess, tempfile
from support import TESTS as here
from support.editor import launch
from support.logs import tagged


def test_sortshow(editor, cli, keep, check):
    project = os.path.join(tempfile.mkdtemp(), 'courtyard')
    shutil.copytree(os.path.join(here, '..', 'examples', 'courtyard'), project)
    path = os.path.join(project, 'courtyard.scene')
    scene = json.load(open(path))

    def find(objects):
        for o in objects:
            if o['name'] == 'Crate': return o
            hit = find(o.get('children', []))
            if hit: return hit
    find(scene['objects'])['transform']['position'][1] -= 1.0
    json.dump(scene, open(path, 'w'))
    r = launch([editor, '--size', '1600x960', '--project', project, '--wait', '30', '--wait-export', '--click', '@problems',
                '--wait', '5', '--click', '@problems.show0', '--wait', '5', '--screenshot',
                keep or os.path.join(project, 'shot.png')], timeout=240)
    lines = (r.stdout + r.stderr).strip().splitlines()
    check('every control was drawn', not [l for l in lines if 'no such control drawn' in l], lines[-20:])
    check('one problem', tagged(lines, 'problems:')[-1:] == ['problems: 1 warning'], tagged(lines, 'problems:'))
    looks = [l.split()[3:] for l in lines if l.startswith('viewport: look from ')]
    out = subprocess.run([cli, 'export', path, '-o', os.path.join(project, 'out.splashpack'), '--stats'], capture_output=True, text=True).stdout
    # The worst crossing pair is the one warned about.
    want = [m.groups() for m in re.finditer(r"^sort share=\S+ views=\d+ crossing=1 \S+ eye=([^,]+),([^,]+),(\S+)", out, re.M)]
    check('the view went where the export says', len(looks) == 1 and want and looks[0] == list(want[0]), (looks, want, out[-800:]))
