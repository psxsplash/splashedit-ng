# The Platform switch of a static collider: it is saved with the scene, undo
# takes it back, several objects switch together, and a dynamic collider has
# no such switch.
import json, os, shutil
from support import TESTS as here
from support.editor import launch
from support.logs import shown_last as shown
from support.script import click_inview as click, W


def test_platformswitch(editor, tmp_path, check):
    project = os.path.join(str(tmp_path), 'courtyard')
    shutil.copytree(os.path.join(here, '..', 'examples', 'courtyard'), project)
    scene = os.path.join(project, 'courtyard.scene')

    def platforms():
        found = []

        def walk(o):
            found.extend(o['name'] for c in o['components'] if c['type'] == 'collider' and c.get('platform'))
            for child in o.get('children', []):
                walk(child)
        for o in json.load(open(scene, encoding='utf-8'))['objects']:
            walk(o)
        return found

    # Platform and Crate selected: Ctrl+click adds the second row.
    BOTH = ['--keydown', 'ctrl'] + W(2) + ['--click', '@tree.Crate'] + W(3) + ['--keyup', 'ctrl'] + W(3)

    def run(name, args):
        r = launch([editor, '--size', '1600x960', '--project', project, '--select', 'Platform'] + W(20) + args + ['--key', 'ctrl+s'] +
                   W(10) + ['--screenshot', os.path.join(project, name + '.png')], timeout=280)
        return (r.stdout + r.stderr).splitlines()

    run('on', click('obj.platform'))
    check('the switch is saved', platforms() == ['Platform'], platforms())
    run('undo', click('obj.platform') + ['--key', 'ctrl+z'] + W(8))
    check('undo takes it back', platforms() == ['Platform'], platforms())

    lines = run('dynamic', click('obj.shape') + click('shape/Dynamic') + click('obj.platform'))
    check('a dynamic collider has no switch', any('no such control drawn' in l and 'obj.platform' in l for l in lines), lines[-5:])
    run('static', click('obj.shape') + click('shape/Static'))

    lines = run('two', BOTH)
    check('two that differ', shown(lines, 'platform') == 'mixed', shown(lines, 'platform'))
    run('both', BOTH + click('obj.platform'))
    check('a click sets both', sorted(platforms()) == ['Crate', 'Platform'], platforms())
