# Sound banks, driven through the GUI on copies of the courtyard: the Project
# settings tab's Sound banks section adds a bank, adds a clip from the
# project's audio files, switches its loop and removes both, checking
# disc.json and the scripted "sound banks:" lines after each step; the scene
# inspector's Sound banks section switches a bank's preload on, which Ctrl+S
# saves as the scene's preloadBanks. A screenshot of the bank list is saved
# (optional --keep path).
import json, os, shutil, tempfile
from support import TESTS as here
from support.editor import launch
from support.script import click


def test_soundbanks(editor, keep, check):
    example = os.path.join(here, '..', 'examples', 'courtyard')
    tone = open(os.path.join(here, 'audio', 'formats', 'tone.wav'), 'rb').read()
    # Folding VRAM layout and Disc above it brings the Sound banks section into view.
    PROJECT = ['--click', '@inspector.tab/Project settings', '--wait', '3', '--click', '@s_vram', '--wait', '3']
    TAB = PROJECT + ['--click', '@s_disc', '--wait', '5']
    # The scene inspector's sections above Sound banks, folded.
    SCENE = sum((['--click', '@' + sid, '--wait', '3'] for sid in ('s_scenescript', 's_sequences', 's_rendering')), [])

    def run(args, banks=None, tab=TAB, save=False, keep_shot=False):
        project = os.path.join(tempfile.mkdtemp(), 'courtyard')
        shutil.copytree(example, project)
        open(os.path.join(project, 'tone.wav'), 'wb').write(tone)
        if banks is not None:
            json.dump({'volume': '', 'licence': '', 'banks': banks}, open(os.path.join(project, 'disc.json'), 'w'))
        shot = os.path.join(project, 'shot.png')
        cmd = ([editor, '--size', '1600x960', '--project', project, '--wait', '5'] + tab + args +
               (['--key', 'ctrl+s', '--wait', '10'] if save else ['--wait', '5']) + ['--screenshot', shot])
        r = launch(cmd, timeout=180)
        lines = (r.stdout + r.stderr).strip().splitlines()
        missing = [l for l in lines if 'no such control drawn' in l]
        check('every control the script names was drawn', not missing, missing)
        path = os.path.join(project, 'disc.json')
        data = json.load(open(path)) if os.path.exists(path) else {}
        scene = json.load(open(os.path.join(project, 'courtyard.scene'), encoding='utf-8'))
        report = [l for l in lines if l.startswith('sound banks:') or l.startswith('scene banks:')]
        if keep_shot and keep and os.path.exists(shot):
            shutil.copyfile(shot, keep)
        return data, scene, report

    one = [{'name': 'forest', 'clips': [{'clip': 'tone.wav', 'name': 'tone', 'sampleRate': 22050}]}]

    data, _, report = run(click('banks.add'))
    check('Add bank writes an empty bank', data.get('banks') == [{'name': 'bank', 'clips': []}], data)
    check('the scripted line counts it', 'sound banks: 1 banks' in report, report)

    data, _, report = run(click('banks.bank0.addclip') + click('banks.bank0.addclip/tone.wav'),
                          [{'name': 'forest', 'clips': []}])
    check('Add clip takes the project file, named after it',
          data.get('banks') == [{'name': 'forest', 'clips': [{'clip': 'tone.wav', 'name': 'tone', 'sampleRate': 22050}]}],
          data)

    data, _, report = run(click('banks.bank0.clip0.loop'), one, keep_shot=True)
    check('the loop switch saves loop', (data.get('banks') or [{}])[0].get('clips', [{}])[0].get('loop') is True, data)
    check('the scripted line shows it', 'sound banks: forest/tone tone.wav 22050 loop' in report, report)

    data, _, _ = run(click('banks.bank0.clip0.remove'), one)
    check('removing the clip leaves the bank', data.get('banks') == [{'name': 'forest', 'clips': []}], data)

    data, _, _ = run(click('banks.bank0.remove'), one)
    check('removing the bank leaves no banks key', 'banks' not in data, data)

    # The other disc settings keep the banks: switching the boot logo off.
    data, _, _ = run(click('disc.bootlogo'), one, tab=PROJECT)
    check('a Disc section edit keeps the banks', data.get('banks') == one and data.get('bootLogo') is False, data)

    # The scene preloads the bank.
    _, scene, report = run(click('scene.bank.forest'), one, tab=SCENE, save=True)
    check('the preload switch saves preloadBanks', scene['settings'].get('preloadBanks') == ['forest'], scene['settings'])
    check('the scene line shows it on', any('forest=on' in l for l in report), report)
