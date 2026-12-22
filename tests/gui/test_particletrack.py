# Particle tracks in the Timeline, driven through the GUI on a project made
# from tests/particles (emitters Fountain and Sparks, a crate): Add track >
# Particles offers the emitters (not the crate) in a cutscene and in an
# animation and adds a track on the one picked; with a key selected the key
# row's action picker sets what it does and, for Burst, the COUNT field the
# particle count. Each run saves with Ctrl+S and the check reads the saved
# scene. Controls are clicked by name, so no pixel positions live here.
import json, os, re, shutil, tempfile
from support import TESTS as here
from support.editor import launch
from support.script import click, typed, W
from support.timeline import key


def menu(item):
    """Hover a menu's row: its submenu opens."""
    return ['--move', '@' + item, '--wait', '5']


def test_particletrack(editor, check, keep):
    src = os.path.join(here, 'particles')
    courtyard = os.path.join(here, '..', 'examples', 'courtyard')

    def fixture(tracks):
        project = os.path.join(tempfile.mkdtemp(), 'pt')
        os.makedirs(os.path.join(project, 'meshes'))
        os.makedirs(os.path.join(project, 'textures'))
        for f in ('spark.png', 'particles.lua', 'crate.lua'):
            shutil.copy(os.path.join(src, f), project)
        shutil.copy(os.path.join(courtyard, 'meshes', 'crate.mesh'), os.path.join(project, 'meshes'))
        shutil.copy(os.path.join(courtyard, 'textures', 'crate.png'), os.path.join(project, 'textures'))
        s = json.load(open(os.path.join(src, 'particles.scene'), encoding='utf-8'))
        for o in s['objects']:
            for c in o['components']:
                if c['type'] == 'mesh':
                    c['mesh'] = 'meshes/crate.mesh'
                    c['materials'][0]['texture'] = 'textures/crate.png'
        s['cutscenes'] = [{'name': 'pop', 'durationFrames': 60, 'audioEvents': [], 'tracks': tracks}]
        s['animations'] = [{'name': 'puff', 'durationFrames': 30, 'tracks': []}]
        json.dump(s, open(os.path.join(project, 'particles.scene'), 'w', encoding='utf-8'), indent=1)
        return project

    def run(seq, args, tracks=()):
        project = fixture(list(tracks))
        scene = os.path.join(project, 'particles.scene')
        cmd = [editor, '--size', '1600x960', '--project', project, '--scene', scene, '--timeline', seq] + W(10) + args + \
            ['--key', 'ctrl+s'] + W(10) + ['--screenshot', os.path.join(project, 'shot.png')]
        r = launch(cmd, timeout=180)
        lines = (r.stdout + r.stderr).strip().splitlines()
        missing = [l for l in lines if 'no such control drawn' in l]
        check(seq + ': every control the script names was drawn', not missing, missing)
        controls = set()
        for l in lines:
            m = re.match(r'control (\S.*) at -?\d+,-?\d+ -?\d+,-?\d+$', l)
            if m: controls.add(m.group(1))
        return json.load(open(scene, encoding='utf-8')), controls

    # Add track > Particles lists the emitters; picking Sparks adds its track, in both kinds.
    OPEN = click('addtrack') + menu('timeline.addtrack/Particles')
    for seq, kind in (('pop', 'cutscenes'), ('puff', 'animations')):
        _, c = run(seq, OPEN)
        offered = sorted(n[len('timeline.addtrack/Particles/'):] for n in c if n.startswith('timeline.addtrack/Particles/'))
        check(seq + ': Add track > Particles offers the emitters', offered == ['Fountain', 'Sparks'], offered)
        saved, _ = run(seq, OPEN + click('timeline.addtrack/Particles/Sparks'))
        tracks = saved[kind][0]['tracks']
        check(seq + ': picking Sparks adds a particle track on it',
              [(t['type'], t['target']) for t in tracks] == [('particle', 'Sparks')], tracks)

    # The key row: Burst, then a count of 9; Clear leaves the count out of the pack.
    ONE = [{'type': 'particle', 'target': 'Sparks', 'keyframes': [key(10, [1, 0, 0], 'step')]}]
    saved, c = run('pop', click('timeline.key.0.0') + click('timeline.kaction/Burst') + W(3) + typed('timeline.kcount', '9'), ONE)
    k = saved['cutscenes'][0]['tracks'][0]['keyframes'][0]
    check('the action picker and COUNT make the key a burst of 9', k['value'][:2] == [2, 9] and k['frame'] == 10, k)
    check('the picker offers the four actions', all('timeline.kaction/' + a in c for a in ('Stop', 'Play', 'Burst', 'Clear')),
          sorted(n for n in c if n.startswith('timeline.kaction')))
    check('the key row has no curve picker for a particle key', not any(n.startswith('kinterp/') for n in c),
          sorted(n for n in c if n.startswith('kinterp')))
    saved, c = run('pop', click('timeline.key.0.0') + click('timeline.kaction/Stop'), ONE)
    k = saved['cutscenes'][0]['tracks'][0]['keyframes'][0]
    check('Stop sets action 0', k['value'][0] == 0, k)
    check('no COUNT field unless the key bursts', 'timeline.kcount' not in c, sorted(n for n in c if n.startswith('timeline.k')))

    # The Scene view shows what the keys have done to the emitter at the scrub head: a burst of 9 on frame 0.
    BURST = [{'type': 'particle', 'target': 'Sparks', 'keyframes': [key(0, [2, 9, 0], 'step')]}]
    project = fixture(BURST)
    r = launch([editor, '--size', '1600x960', '--project', project, '--scene', os.path.join(project, 'particles.scene'),
                '--timeline', 'pop', '--wait', '10',
                '--screenshot', keep or os.path.join(project, 'shot.png')], timeout=180)
    shown = [l for l in r.stdout.splitlines() if l.startswith('particle preview: Sparks frame ')]
    check('the burst shows at the scrub head', shown == ['particle preview: Sparks frame 0 live 9'], shown)
