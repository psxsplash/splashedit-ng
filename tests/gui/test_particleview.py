# The Scene view's particles toggle and an emitter's Preview buttons (splashedit-ng#525),
# driven through the GUI on tests/particles: 'Fountain' loops, 'Sparks' is a one-shot
# with a burst. An emitter's drawn quads are named vp.ptbox.<name>.
#  - The toggle beside the trigger boxes' one hides every emitter and shows them again.
#  - Hidden, Play in the inspector plays the selected emitter alone until Stop,
#    and Burst spawns its burst once; both are over when the last particle dies.
#  - Nothing of it is saved in the scene.
import os, re, shutil, tempfile
from support import TESTS as here
from support.editor import launch
from support.script import W, click, click_scrolled


def test_particleview(editor, check):
    src = os.path.join(here, 'particles')
    courtyard = os.path.join(here, '..', 'examples', 'courtyard')

    def run(name, select, args):
        """The emitters drawn once `args` have run, the controls and the scene unchanged or not."""
        project = os.path.join(tempfile.mkdtemp(), 'pt')
        for d in ('meshes', 'textures'):
            os.makedirs(os.path.join(project, d))
        for f in ('spark.png', 'particles.lua', 'crate.lua'):
            shutil.copy(os.path.join(src, f), project)
        shutil.copy(os.path.join(courtyard, 'meshes', 'crate.mesh'), os.path.join(project, 'meshes'))
        shutil.copy(os.path.join(courtyard, 'textures', 'crate.png'), os.path.join(project, 'textures'))
        scene = os.path.join(project, 'particles.scene')
        shutil.copy(os.path.join(src, 'particles.scene'), scene)
        before = open(scene, encoding='utf-8').read()
        shot = os.path.join(project, name + '.png')
        r = launch([editor, '--size', '1600x960', '--project', project, '--scene', scene, '--select', select] + W(60) + args +
                   ['--screenshot', shot], timeout=280)
        lines = (r.stdout + r.stderr).splitlines()
        missing = [l for l in lines if 'no such control drawn' in l]
        check(name + ': every control the script names was drawn', not missing, missing)
        check(name + ': the scene is as it was', open(scene, encoding='utf-8').read() == before)
        rects = set(m.group(1) for m in (re.match(r'control (\S+) at ', l) for l in lines) if m)
        print(name, shot)
        return sorted(c[len('vp.ptbox.'):] for c in rects if c.startswith('vp.ptbox.')), rects

    hide = click('vp.particles')
    drawn, _ = run('shown', 'Fountain', [])
    check('the Scene view plays the Fountain', 'Fountain' in drawn, drawn)
    drawn, _ = run('hidden', 'Fountain', hide + W(20))
    check('the toggle hides every emitter', drawn == [], drawn)
    drawn, _ = run('again', 'Fountain', hide + W(20) + click('vp.particles') + W(40))
    check('and shows them again', 'Fountain' in drawn, drawn)

    play = hide + click_scrolled('obj.ptplay')
    drawn, _ = run('play', 'Fountain', play + W(200))
    check('hidden, Play plays the Fountain alone, and it loops', drawn == ['Fountain'], drawn)
    drawn, _ = run('stop', 'Fountain', play + W(60) + click('obj.ptplay') + W(140))
    check('Stop ends it', drawn == [], drawn)

    drawn, _ = run('burst', 'Sparks', hide + click_scrolled('obj.ptburstnow') + W(5))
    check('hidden, Burst spawns the Sparks\' burst', drawn == ['Sparks'], drawn)
    drawn, _ = run('burst-over', 'Sparks', hide + click_scrolled('obj.ptburstnow') + W(200))
    check('once', drawn == [], drawn)
