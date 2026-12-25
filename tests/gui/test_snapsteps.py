# The steps the Scene view's gizmos snap to (the arrow beside the magnet,
# vp.snapsteps): typed into its three fields they are what a drag of the Move,
# Rotate and Scale handles lands on, and the next session has them again. Without
# them a move lands on 0.25 m as before.
# keep-dir, when given, receives steps.png (the open popup).
import json, math, os, shutil, tempfile
from support import TESTS as here
from support.editor import launch
from support.script import W


def test_snapsteps(editor, keep, check):
    cfg = os.path.join(tempfile.mkdtemp(), 'play.cfg')

    def run(tool, args):
        """A courtyard copy with a Box selected and `tool` (its key) on, then `args`; Box's saved transform."""
        project = os.path.join(tempfile.mkdtemp(), 'courtyard')
        shutil.copytree(os.path.join(here, '..', 'examples', 'courtyard'), project)
        scene = os.path.join(project, 'courtyard.scene')
        s = json.load(open(scene, encoding='utf-8'))
        s['objects'].append({'name': 'Box', 'active': True, 'transform': {'position': [0, 1, 0], 'rotation': [0, 0, 0, 1],
                             'scale': [1, 1, 1]}, 'components': [], 'children': []})
        json.dump(s, open(scene, 'w', encoding='utf-8'))
        shot = os.path.join(project, 'end.png')
        r = launch([editor, '--size', '1600x960', '--project', project, '--play-settings', cfg, '--select', 'Box'] + W(20) +
                   ['--key', tool] + W(5) + args + ['--key', 'ctrl+s'] + W(10) + ['--screenshot', shot], timeout=180)
        lines = (r.stdout + r.stderr).splitlines()
        missing = [l for l in lines if 'no such control drawn' in l]
        check('every control the script names was drawn', not missing, missing)
        t = next(o for o in json.load(open(scene, encoding='utf-8'))['objects'] if o['name'] == 'Box')['transform']
        return t, project

    def on(v, step):
        """Moved, and onto a multiple of `step`."""
        return abs(v) > 1e-3 and abs(v / step - round(v / step)) < 1e-3

    def field(name, value):
        return ['--dblclick', '@' + name] + W(3) + ['--key', 'ctrl+a', '--text', value, '--key', 'enter'] + W(3)

    MOVE = ['--drag', '@vp.move.x,0,0,53,0'] + W(5)
    t, _ = run('w', MOVE)
    print('moved with the usual step:', t['position'])
    check('a move lands on 0.25 m', on(t['position'][0], 0.25), t['position'])

    shots = os.path.join(tempfile.mkdtemp(), 'steps.png')
    t, _ = run('w', ['--click', '@vp.snapsteps'] + W(5) + field('snap.move', '0.7') + field('snap.turn', '11') + field('snap.scale', '0.3') +
               ['--shot', shots, '--key', 'escape'] + W(5) + MOVE)
    print('moved by 0.7:', t['position'])
    check('a move lands on the step typed', on(t['position'][0], 0.7), t['position'])
    if keep and os.path.exists(shots): shutil.copyfile(shots, os.path.join(keep, 'steps.png') if os.path.isdir(keep) else keep)
    saved = open(cfg, encoding='utf-8').read().splitlines() if os.path.exists(cfg) else []
    check('the steps are saved', 'snap_steps=0.7,11,0.3' in saved, [l for l in saved if l.startswith('snap')])

    # Later sessions.
    t, _ = run('r', ['--drag', '@vp.scale.x,0,0,60,0'] + W(5))
    print('scaled by 0.3:', t['scale'])
    check('a scale lands on the step typed', t['scale'][0] != 1 and on(t['scale'][0], 0.3), t['scale'])
    t, _ = run('e', ['--drag', '@vp.rotate.y,0,0,60,10'] + W(5))
    turned = math.degrees(2 * math.acos(min(1, abs(t['rotation'][3]))))
    print('turned by 11 degrees:', turned)
    check('a turn lands on the step typed', turned > 1 and abs(turned / 11 - round(turned / 11)) < 0.01, turned)
