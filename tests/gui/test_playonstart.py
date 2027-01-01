# An audio clip's Play on start, driven through the GUI on the courtyard with an object Sound: the switch saves its key
# only while it is on, and only then the Volume row is there.
import json, os
from support.editor import launch
from support.projects import courtyard_with_sound
from support.scenejson import find, obj
from support.script import W, typed_scrolled


def test_playonstart(editor, keep, check):
    def run(args, **fields):
        """Runs the editor on a fresh copy, then `args` and Ctrl+S; returns the saved clip and the names of the
        controls drawn at the end."""
        project, scene, s = courtyard_with_sound()
        s['objects'].append(obj('Sound', (0, 0.5, 1), [{'type': 'audio', 'clip': 'audio/noise.wav', 'clipName': 'noise',
                                                        'sampleRate': 22050, 'loop': True, 'defaultVolume': 100,
                                                        'trimLeadingSilence': False, **fields}]))
        json.dump(s, open(scene, 'w', encoding='utf-8'), indent=2)
        r = launch([editor, '--size', '1600x960', '--project', project, '--select', 'Sound'] + W(20) + ['--wait-export'] +
                   args + ['--key', 'ctrl+s'] + W(10) + ['--wait-export'] + W(5) +
                   ['--screenshot', keep or os.path.join(project, 'shot.png')], timeout=180)
        lines = (r.stdout + r.stderr).splitlines()
        check('the editor ran to its end', r.returncode == 0, (r.returncode, lines[-5:]))
        missing = [l for l in lines if 'no such control drawn' in l or 'scrolls no further' in l]
        check('every control the script names was drawn', not missing, missing)
        drawn = {l.split()[1] for l in lines if l.startswith('control ') and ' at ' in l}
        return find(json.load(open(scene, encoding='utf-8'))['objects'], 'Sound')['components'][0], drawn

    SWITCH = ['--scroll-to', '@obj.astart'] + W(5) + ['--click', '@obj.astart'] + W(5)
    clip, drawn = run(['--scroll-to', '@obj.aloop'] + W(5))
    check('off: no key, no Volume row', 'playOnStart' not in clip and 'obj.avolume' not in drawn, clip)
    clip, _ = run(SWITCH + ['--key', 'ctrl+z'] + W(5))
    check('Ctrl+Z turns it off again', 'playOnStart' not in clip, clip)
    clip, _ = run(SWITCH, playOnStart=True)
    check('switched off it drops its key', 'playOnStart' not in clip, clip)
    clip, drawn = run(SWITCH + typed_scrolled('obj.avolume', '60'))
    check('on, with a volume of 60', clip.get('playOnStart') is True and clip['defaultVolume'] == 60 and
          'obj.avolume' in drawn, (clip, sorted(n for n in drawn if n.startswith('obj.a'))))
