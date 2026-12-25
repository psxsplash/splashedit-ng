# A Hit box in the editor: added to a mesh from the Add component picker it
# takes the mesh's size and centre, the inspector's letters switch its groups,
# its shape and Fit to mesh change it, and undo takes a change back.
import json, os, shutil, subprocess
from support import TESTS as here
from support.editor import launch
from support.script import click_inview as click, W


def test_hitboxgui(editor, tmp_path, check):
    project = os.path.join(str(tmp_path), 'courtyard')
    shutil.copytree(os.path.join(here, '..', 'examples', 'courtyard'), project)
    scene = os.path.join(project, 'courtyard.scene')

    def boxes():
        found = {}

        def walk(o):
            for c in o['components']:
                if c['type'] == 'hitbox':
                    found[o['name']] = c
            for child in o.get('children', []):
                walk(child)
        for o in json.load(open(scene, encoding='utf-8'))['objects']:
            walk(o)
        return found

    def run(name, args):
        r = launch([editor, '--size', '1600x960', '--project', project, '--select', 'Pillar'] + W(20) + args + ['--key', 'ctrl+s'] + W(10) +
                   ['--screenshot', os.path.join(project, name + '.png')], timeout=280)
        lines = (r.stdout + r.stderr).splitlines()
        missing = [l for l in lines if 'no such control drawn' in l]
        check(name + ': every control the script names was drawn', not missing, missing)
        return boxes().get('Pillar')

    b = run('add', click('obj.addcomp') + ['--text', 'hit box'] + W(3) + ['--key', 'enter'] + W(8))
    check('the picker adds one in group A', b and b['groups'] == ['A'] and b['hits'] == [], b)
    if not b:
        check.stop()
    fitted = b['size'], b['center']
    check('fitted to the mesh', fitted[0][1] > 2 * fitted[0][0] and fitted[0][0] == fitted[0][2], b)

    b = run('groups', click('obj.hgroupsA') + click('obj.hgroupsC') + click('obj.hhitsB') + click('obj.hhitsPlayer'))
    check('the letters switch groups', b['groups'] == ['C'] and b['hits'] == ['B', 'player'], b)
    b = run('undo', click('obj.hgroupsD') + ['--key', 'ctrl+z'] + W(8))
    check('undo', b['groups'] == ['C'], b)

    b = run('shape', click('obj.hshape') + click('hshape/Cylinder') + click('hfit'))
    side = fitted[0][0]
    check('a cylinder around the mesh', b.get('shape') == 'cylinder' and b['size'] == [side, fitted[0][1], side], b)
