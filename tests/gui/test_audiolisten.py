# The Play buttons of audio files: the Project panel's plays the file as it is, the Audio clip component's plays it at
# its sample rate. The editor prints what sounds at its end, as "sound: playing <key> <samples> at <Hz>". SDL's dummy
# driver takes the place of a sound card.
import json, os, re, wave
from support.editor import ENV, launch
from support.projects import courtyard_with_sound
from support.scenejson import obj
from support.script import W, click, click_inview, typed_inview


def test_audiolisten(editor, keep, check):
    def run(args, select='Sound', driver='dummy', seconds=20, reverb=None, **fields):
        project, scene, s = courtyard_with_sound()
        with wave.open(os.path.join(project, 'audio', 'noise.wav'), 'wb') as w:
            w.setnchannels(1)
            w.setsampwidth(2)
            w.setframerate(22050)
            w.writeframes(bytes(range(200)) * 221 * seconds)
        s['objects'].append(obj('Sound', (0, 0.5, 1), [{'type': 'audio', 'clip': 'audio/noise.wav', 'clipName': 'noise',
                                                        'sampleRate': 11025, 'loop': False, 'defaultVolume': 100,
                                                        'trimLeadingSilence': False, **fields}]))
        s['objects'].append(obj('Other', (1, 0.5, 1), []))
        if reverb: s['settings']['reverb'] = reverb
        json.dump(s, open(scene, 'w', encoding='utf-8'), indent=2)
        shot = os.path.join(project, 'shot.png')
        r = launch([editor, '--size', '1600x960', '--project', project, '--select', select] + W(10) + args + ['--screenshot', shot],
                   env=dict(ENV, SDL_AUDIO_DRIVER=driver), timeout=180)
        lines = (r.stdout + r.stderr).splitlines()
        check('the editor ran to its end', r.returncode == 0, (r.returncode, lines[-5:]))
        missing = [l for l in lines if 'no such control drawn' in l or 'scrolls no further' in l]
        check('every control the script names was drawn', not missing, missing)
        sound = [l[7:] for l in lines if l.startswith('sound: ')]
        status = [l[8:] for l in lines if l.startswith('status: ')]
        return (sound or [''])[0], (status or [''])[0], shot, r.stdout

    frames = 200 * 221 * 20 // 2
    padded = lambda n: (n + 27) // 28 * 28
    PLAY, TILE = click_inview('obj.aplay'), ['--click', '@assets.tree/audio'] + W(5) + click('assets.play/audio/noise.wav')

    sound, _, _, _ = run([])
    check('nothing plays by itself', sound == 'silent', sound)
    sound, _, shot, _ = run(PLAY + W(90))
    check('the component plays at its sample rate', re.fullmatch(r'playing object/\d+ %d at 11025' % padded(frames // 2), sound), sound)
    if keep: os.replace(shot, keep)
    sound, _, _, _ = run(PLAY + W(60) + PLAY + W(5))
    check('a second click stops it', sound == 'silent', sound)
    sound, _, _, _ = run(PLAY + W(60) + typed_inview('obj.arate', '8000') + W(150))
    check('a new sample rate starts it again with it', sound.endswith(' at 8000') and sound.startswith('playing object/'), sound)
    sound, _, _, _ = run(PLAY + W(60) + click('tree.Other') + W(5))
    check('selecting another object stops it', sound == 'silent', sound)

    sound, _, shot, out = run(TILE + W(90))
    check('the Project panel plays the file as it is', sound == 'playing file/audio/noise.wav %d at 22050' % frames, sound)
    check('the button leaves the file unselected', 'project panel selected: (none)' in out, out[-400:])
    if keep: os.replace(shot, keep.replace('.png', '-panel.png'))
    sound, _, _, _ = run(TILE + W(30) + PLAY + W(90))
    check('one sound at a time', sound.startswith('playing object/'), sound)
    sound, _, _, _ = run(TILE + W(30) + ['--click', '@assets.tree/textures'] + W(5))
    check('leaving the folder stops it', sound == 'silent', sound)

    # The scene's reverb, for a clip that is sent to it.
    sound, _, _, _ = run(PLAY + W(90), reverb='hall')
    check('it plays with the scene\'s reverb', sound.endswith(' at 11025 reverb 5'), sound)
    sound, _, _, _ = run(PLAY + W(90), reverb='hall', reverbSend=False)
    check('not when Reverb send is off', sound.endswith(' at 11025'), sound)

    # Two seconds of sound end by themselves, a loop doesn't.
    sound, _, _, _ = run(PLAY + W(400), seconds=2)
    check('it ends with the file', sound == 'silent', sound)
    sound, _, _, _ = run(PLAY + W(400), seconds=2, loop=True)
    check('a loop goes on', sound.startswith('playing object/'), sound)

    sound, status, _, _ = run(TILE + W(30), driver='none-such')
    check('no sound device: it says so', sound.startswith('failed file/audio/noise.wav: No sound device') and 'No sound device' in status,
          (sound, status))
