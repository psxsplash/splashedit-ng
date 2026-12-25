# The Pool field beside Start active (obj.spawnpool) and the Pool name row
# under it (obj.spawnpoolname), which is there only for a pool: typed on a
# courtyard Crate, they are saved as "spawnPool", and 0 with an empty name
# takes the key off again.
import json, os, shutil, tempfile
from support import TESTS as here
from support.editor import launch

EXAMPLE = os.path.join(here, '..', 'examples', 'courtyard')


def crate(objects):
    for o in objects:
        if o['name'] == 'Crate':
            return o
        found = crate(o.get('children', []))
        if found:
            return found
    return None


def typed(control, text):
    return ['--dblclick', control, '--wait', '3', '--key', 'ctrl+a', '--text', text, '--key', 'enter', '--wait', '5']


def test_spawnpool(editor, keep, check):
    project = os.path.join(tempfile.mkdtemp(), 'courtyard')
    shutil.copytree(EXAMPLE, project)
    scene = os.path.join(project, 'courtyard.scene')

    def run(args, shot):
        shot = os.path.join(keep or project, shot)
        r = launch([editor, '--size', '1600x960', '--project', project, '--wait', '5', '--select', 'Crate', '--wait', '5'] + args +
                   ['--key', 'ctrl+s', '--wait', '10', '--screenshot', shot], timeout=180)
        lines = (r.stdout + r.stderr).splitlines()
        return [l for l in lines if 'no such control drawn' in l], crate(json.load(open(scene, encoding='utf-8'))['objects'])

    missing, before = run([], 'spawnpool-off.png')
    check('no pool at first', 'spawnPool' not in before and not missing, (before.get('spawnPool'), missing))
    missing, o = run(typed('@obj.spawnpool', '4') + typed('@obj.spawnpoolname', 'crates'), 'spawnpool-on.png')
    check('the count and the name are saved', o.get('spawnPool') == {'count': 4, 'name': 'crates'} and not missing, (o.get('spawnPool'), missing))
    missing, o = run(typed('@obj.spawnpool', '900'), 'spawnpool-most.png')
    check('255 is the most', o.get('spawnPool', {}).get('count') == 255, o.get('spawnPool'))
    check('Start active is not changed by it', o.get('startActive', True), o.get('startActive'))
    # The name goes first: its row is gone once the count is 0.
    missing, o = run(typed('@obj.spawnpoolname', ' ') + ['--dblclick', '@obj.spawnpoolname', '--wait', '3', '--key', 'ctrl+a', '--key', 'delete',
                                                        '--key', 'enter', '--wait', '5'] + typed('@obj.spawnpool', '0'), 'spawnpool-gone.png')
    check('0 without a name takes it off', 'spawnPool' not in o and not missing, (o.get('spawnPool'), missing))
