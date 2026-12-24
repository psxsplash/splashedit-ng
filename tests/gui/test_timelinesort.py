# The Timeline's tracks ordered by hand (#522): a lane's name dragged up or
# down moves its track, keys and all; one Ctrl+Z puts it back; a selected key
# stays selected on its own track through both. The lane menu's Move up and
# Move down do the same by one. With more tracks than fit, a drag held at the
# bottom scrolls on to the last ones. Read back from the saved scene. keep-dir,
# when given, receives drag.png (a track held over the third one).
import json, os, shutil, tempfile
from support import TESTS as here
from support.editor import launch
from support.script import W, click
from support.timeline import key


def test_timelinesort(editor, keep, check):
    example = os.path.join(here, '..', 'examples', 'courtyard')
    NAMES = ['Crate', 'Crate (2)', 'Crate (3)', 'Platform']

    def tracks(names):
        """One position track each, its last key's X telling them apart."""
        return [{'type': 'objectPosition', 'target': n, 'keyframes': [key(0, [0, 0, 0]), key(40 + 10 * i, [i + 1, 0, 0])]}
                for i, n in enumerate(names)]

    def run(args, names=NAMES, shot=None):
        project = os.path.join(tempfile.mkdtemp(), 'courtyard')
        shutil.copytree(example, project)
        scene = os.path.join(project, 'courtyard.scene')
        s = json.load(open(scene, encoding='utf-8'))
        s['cutscenes'] = [{'name': 'intro', 'durationFrames': 150, 'tracks': tracks(names), 'audioEvents': [], 'skinEvents': []}]
        json.dump(s, open(scene, 'w', encoding='utf-8'), indent=2)
        end = [] if shot else ['--key', 'ctrl+s', '--wait', '10']
        r = launch([editor, '--size', '1600x960', '--project', project, '--timeline', 'intro', '--wait', '5'] + args + end +
                   ['--screenshot', shot or os.path.join(project, 'shot.png')])
        lines = (r.stdout + r.stderr).strip().splitlines()
        missing = [l for l in lines if 'no such control drawn' in l]
        check('every control the script names was drawn', not missing, missing)
        return json.load(open(scene, encoding='utf-8'))['cutscenes'][0]['tracks']

    def order(ts):
        return [t['target'] for t in ts]

    def intact(ts, names=NAMES):
        """Every track still has its own keys."""
        return sorted(ts, key=lambda t: names.index(t['target'])) == sorted(run([], names), key=lambda t: names.index(t['target']))

    UNDO = ['--key', 'ctrl+z', '--wait', '3']
    A, B, C, D = NAMES
    down2 = ['--drag', '@timeline.track.0,0,0,0,90'] + W(5)  # the first onto the third's lower half

    ts = run(down2)
    check('the first lane dragged below the third lands there', order(ts) == [B, C, A, D], order(ts))
    check('every track keeps its keys', intact(ts), ts)
    ts = run(['--drag', '@timeline.track.3,0,0,0,-130'] + W(5))
    check('the last lane dragged above the first lands first', order(ts) == [D, A, B, C], order(ts))
    ts = run(['--drag', '@timeline.track.0,0,0,0,165'] + W(5))
    check('dropped on the audio lane under them, it lands last', order(ts) == [B, C, D, A], order(ts))
    ts = run(down2 + UNDO)
    check('one Ctrl+Z puts the order back', order(ts) == NAMES, order(ts))
    ts = run(['--drag', '@timeline.track.0,0,0,0,12'] + W(5))
    check('dropped where it was, nothing moves', order(ts) == NAMES, order(ts))

    # A key picked before the move is still the one Delete removes after it, and after the undo.
    PICK, DELETE = click('timeline.key.0.1'), ['--key', 'delete', '--wait', '3']

    def left(ts):
        return {t['target']: len(t['keyframes']) for t in ts}

    ts = run(PICK + down2 + DELETE)
    check('a selected key stays selected on the track that moved', order(ts) == [B, C, A, D] and left(ts) == {A: 1, B: 2, C: 2, D: 2}, left(ts))
    ts = run(PICK + down2 + UNDO + DELETE)
    check('and through the undo', order(ts) == NAMES and left(ts) == {A: 1, B: 2, C: 2, D: 2}, left(ts))

    # The lane's menu.
    MENU = ['--click', '@timeline.track.1,0,0,1'] + W(5)
    ts = run(MENU + click('timeline.trackmenu/Move up'))
    check('Move up in the lane\'s menu', order(ts) == [B, A, C, D], order(ts))
    ts = run(MENU + click('timeline.trackmenu/Move down'))
    check('Move down in the lane\'s menu', order(ts) == [A, C, B, D], order(ts))

    # More lanes than fit: held at the bottom, they scroll to the last.
    MANY = NAMES + ['Floor', 'Back Wall', 'Side Wall', 'Pillar', 'Pillar (2)', 'Sun', 'Fill', 'Torch Light']
    ts = run(['--drag-hold', '@timeline.track.0,0,0,0,178'] + W(400) + ['--mouseup', '0'] + W(5), MANY)
    check('held at the bottom of a long list, the lanes scroll to the end', order(ts) == MANY[1:] + MANY[:1], order(ts))

    if keep:
        run(['--drag-hold', '@timeline.track.0,0,0,0,90'] + W(5), shot=os.path.join(keep, 'drag.png'))
