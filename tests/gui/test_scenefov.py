# Scene settings, Field of view (splashedit-ng#555): the H the game starts the
# scene with. It is shown in degrees with H beside, saved only when not 120,
# the Player view starts from it, its slider tries another and reset returns.
import json, os, re, tempfile
from support.editor import launch
from support.projects import copy_courtyard
from support.script import W, click, typed_inview


def test_scenefov(editor, check, keep):
    project = copy_courtyard()
    scene = os.path.join(project, 'courtyard.scene')
    prefs = tempfile.mkdtemp()

    def run(name, args):
        out = os.path.abspath(keep) + '-' + name + '.png' if keep else os.path.join(prefs, name + '.png')
        r = launch([editor, '--size', '1600x960', '--project', project, '--prefs-dir', prefs,
                    '--play-settings', os.path.join(prefs, 'play.cfg')] + W(10) + args + W(20) + ['--screenshot', out],
                   timeout=300)
        text = r.stdout + r.stderr
        check(name + ': every control was drawn', 'no such control drawn' not in text, text[-400:])
        return [int(v) for v in re.findall(r'^playerview: H (\d+) ', text, re.M)]

    def saved():
        return json.load(open(scene, encoding='utf-8')).get('settings', {}).get('projectionH')

    player = click('vp.camera') + click('camera/Player')
    save = ['--key', 'ctrl+s'] + W(3)
    check('a scene without the setting shows H 120', run('plain', player)[-1:] == [120] and saved() is None, saved())
    hs = run('typed', player + typed_inview('scene.fov', '60') + W(3) + save)
    check('60 degrees is H 208, saved', saved() == 208, saved())
    check('and the Player view follows the edit', hs[-1:] == [208], hs)
    check('it starts from it', run('start', player)[-1:] == [208])
    hs = run('slider', player + ['--drag', '@vp.projh,0,0,-60,0'] + W(3))
    tried = hs[-1] if hs else 208
    check('the slider tries another H', tried != 208, hs)
    check('which is kept, and not the scene\'s', run('kept', player)[-1:] == [tried] and saved() == 208, (tried, saved()))
    check('reset goes back to the scene\'s H', run('reset', player + click('vp.projh.reset'))[-1:] == [208])
    check('and stays', run('after', player)[-1:] == [208])
    run('slider-again', player + ['--drag', '@vp.projh,0,0,-60,0'] + W(3))
    hs = run('edited', player + typed_inview('scene.fov', '90') + W(3) + save)
    check('editing the scene drops the try-out', hs[-1:] == [120] and hs[0] == tried, hs)
    check('and 120 is not saved', saved() is None, saved())
