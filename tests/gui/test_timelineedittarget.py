# The Timeline's bottom row: a field being typed in belongs to the key or event
# it was opened on (#521). With a key's field open, clicking another key, an
# event or empty lane space keeps what was typed on the first one, and what is
# clicked keeps its own values. Each run saves with Ctrl+S and the check reads
# the saved scene.
import json, os, shutil, tempfile
from support import TESTS as here
from support.editor import launch
from support.script import W, click, typed
from support.timeline import key


def test_timelineedittarget(editor, check):
    example = os.path.join(here, '..', 'examples', 'courtyard')
    A, B = [1, 3, 2], [5, 7, 6]
    TRACKS = [{'type': 'objectPosition', 'target': 'Crate', 'keyframes': [key(0, [0, 0, 0]), key(75, A)]},
              {'type': 'objectRotation', 'target': 'Crate', 'keyframes': [key(0, [0, 0, 0]), key(100, B)]}]
    AUDIO = [{'frame': 20, 'clip': 'bell', 'volume': 100, 'pan': 64}, {'frame': 120, 'clip': 'bell', 'volume': 40, 'pan': 30}]

    def run(args):
        project = os.path.join(tempfile.mkdtemp(), 'courtyard')
        shutil.copytree(example, project)
        scene = os.path.join(project, 'courtyard.scene')
        s = json.load(open(scene, encoding='utf-8'))
        s['cutscenes'] = [{'name': 'intro', 'durationFrames': 150, 'tracks': TRACKS, 'audioEvents': AUDIO, 'skinEvents': []}]
        json.dump(s, open(scene, 'w', encoding='utf-8'), indent=2)
        r = launch([editor, '--size', '1600x960', '--project', project, '--timeline', 'intro', '--wait', '5'] + args + [
            '--key', 'ctrl+s', '--wait', '10', '--screenshot', os.path.join(project, 'shot.png')])
        lines = (r.stdout + r.stderr).strip().splitlines()
        missing = [l for l in lines if 'no such control drawn' in l]
        check('every control the script names was drawn', not missing, missing)
        cs = json.load(open(scene, encoding='utf-8'))['cutscenes'][0]
        ka, kb = (t['keyframes'][1] for t in cs['tracks'])
        return (ka['frame'], ka['value']), (kb['frame'], kb['value']), [(a['frame'], a['volume'], a['pan']) for a in cs['audioEvents']]

    KA, KB = click('timeline.key.0.1'), click('timeline.key.1.1')
    EVENTS = [(20, 100, 64), (120, 40, 30)]

    def opened(name, text=None):
        """Opens a field for typing (its value is highlighted), and types `text` without Enter."""
        return ['--dblclick', '@' + name] + W(3) + (['--key', 'ctrl+a', '--text', text] + W(3) if text else [])

    a, b, ev = run(KA + opened('timeline.kv1') + KB)
    check('a field only opened, then another key clicked: that key keeps its value', b == (100, B), (a, b))
    check('and so does the first', a == (75, A), (a, b))

    a, b, ev = run(KA + opened('timeline.kv1', '2.25') + KB)
    check('a value typed, then another key clicked: it lands on the first key', a == (75, [1, 2.25, 2]), (a, b))
    check('and not on the one clicked', b == (100, B), (a, b))

    a, b, ev = run(KA + opened('timeline.kv1', '2.25') + KB + typed('timeline.kv0', '9'))
    check('the key clicked is the one edited next', a == (75, [1, 2.25, 2]) and b == (100, [9, 7, 6]), (a, b))

    a, b, ev = run(KA + opened('timeline.kv1', '2.25') + ['--keydown', 'ctrl', '--wait', '2'] + KB + ['--keyup', 'ctrl', '--wait', '2'])
    check('Ctrl+click adding a key leaves the typed value to the first alone', a == (75, [1, 2.25, 2]) and b == (100, B), (a, b))

    a, b, ev = run(KA + opened('timeline.kframe', '60') + KB)
    check('FRAME typed, then another key clicked: only the first moves', a == (60, A) and b == (100, B), (a, b))

    a, b, ev = run(KA + opened('timeline.kv1', '2.25') + click('timeline.lane.audio'))
    check('a value typed, then empty lane space clicked: it is kept', a == (75, [1, 2.25, 2]) and b == (100, B) and ev == EVENTS, (a, b, ev))

    a, b, ev = run(click('timeline.audio.0') + opened('timeline.evvol', '55') + click('timeline.audio.1'))
    check('an event\'s VOLUME typed, then another event clicked: it lands on the first', ev == [(20, 55, 64), (120, 40, 30)], ev)

    a, b, ev = run(click('timeline.audio.0') + opened('timeline.evframe', '55') + KA)
    check('an event\'s FRAME typed, then a key clicked: the event moves, the key does not',
          ev == [(55, 100, 64), (120, 40, 30)] and a == (75, A), (a, ev))
