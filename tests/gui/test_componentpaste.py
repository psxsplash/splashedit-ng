# Copy component and Paste: the "..." menu on a component's header copies it,
# the button beside Add component pastes it on what is selected then. An object
# that has the component already asks first, several at once ask once, one that
# cannot take it greys the button. Ctrl+V pastes it too. One undo step each.
# keep-dir, when given, receives one picture of each.
import json, os, shutil
from support import TESTS as here
from support.editor import launch
from support.script import W


def light(intensity):
    return {'type': 'light', 'kind': 'point', 'color': [1, 0.5, 0.25], 'intensity': intensity, 'range': 9, 'enabled': True}


COLLIDER = {'type': 'collider', 'kind': 'dynamic'}
MESH = {'type': 'mesh', 'mesh': 'meshes/crate.mesh', 'materials': [{'texture': 'textures/crate.png', 'color': [1, 1, 1, 1]}]}
PROPS = {'PropA': [dict(MESH), light(3), COLLIDER], 'PropB': [dict(MESH), light(1)], 'PropC': [], 'PropD': []}


def test_componentpaste(editor, keep, tmp_path, check):
    def run(name, args):
        """A fresh copy with PropA selected, then `args` and Ctrl+S: each prop's components by type, and the output."""
        project = os.path.join(str(tmp_path), name, 'courtyard')
        shutil.copytree(os.path.join(here, '..', 'examples', 'courtyard'), project)
        scene = os.path.join(project, 'courtyard.scene')
        s = json.load(open(scene, encoding='utf-8'))
        for i, (prop, comps) in enumerate(PROPS.items()):
            s['objects'].append({'name': prop, 'active': True, 'components': comps, 'children': [],
                                 'transform': {'position': [i * 2.0 - 2, 0.5, 4.0], 'rotation': [0, 0, 0, 1], 'scale': [1, 1, 1]}})
        json.dump(s, open(scene, 'w', encoding='utf-8'))
        shot = os.path.join(str(tmp_path), name + '.png')
        r = launch([editor, '--size', '1600x960', '--project', project, '--select', 'PropA'] + W(20) + args +
                   ['--screenshot', shot, '--key', 'ctrl+s'] + W(10), timeout=240)
        out = r.stdout + r.stderr
        missing = [l for l in out.splitlines() if 'no such control drawn' in l]
        check(name + ': every control the script names was drawn', not missing, missing)
        if keep: shutil.copyfile(shot, os.path.join(keep, 'componentpaste_' + name + '.png'))
        saved = json.load(open(scene, encoding='utf-8'))['objects']
        return {o['name']: {c['type']: c for c in o['components']} for o in saved if o['name'] in PROPS}, out

    def click(name):
        scroll = [] if name.startswith(('tree.', 'replacecomp.')) or '/' in name else ['--scroll-to', '@' + name]
        return scroll + ['--click', '@' + name] + W(4)

    def copy(section):
        return click(section + '#dots') + click(section + '#menu/Copy component')

    def until(name):
        return ['--keydown', 'shift'] + W(2) + click('tree.' + name) + ['--keyup', 'shift'] + W(5)

    UNDO = ['--key', 'ctrl+z'] + W(5)
    before, _ = run('untouched', [])
    a = before['PropA']
    check('the props load', a['light']['intensity'] == 3 and before['PropB']['light']['intensity'] == 1, before)

    s, _ = run('paste', copy('s_light') + click('tree.PropC') + click('obj.pastecomp'))
    check('the button pastes the copied light', s['PropC'].get('light') == a['light'], s['PropC'])
    check('and nothing else', list(s['PropC']) == ['light'] and {k: v for k, v in s.items() if k != 'PropC'} ==
          {k: v for k, v in before.items() if k != 'PropC'}, s)
    s, _ = run('key', copy('s_light') + click('tree.PropC') + ['--key', 'ctrl+v'] + W(5))
    check('Ctrl+V pastes it too', s['PropC'].get('light') == a['light'], s['PropC'])

    s, _ = run('cancel', copy('s_light') + click('tree.PropB') + click('obj.pastecomp') + click('replacecomp.cancel'))
    check('Cancel keeps the light it had', s == before, s['PropB'])
    s, _ = run('replace', copy('s_light') + click('tree.PropB') + click('obj.pastecomp') + click('replacecomp.ok'))
    check('Replace takes the copied one', s['PropB'].get('light') == a['light'] and list(s['PropB']) == ['mesh', 'light'], s['PropB'])
    s, out = run('prompt', copy('s_light') + click('tree.PropB') + click('obj.pastecomp'))
    check('the prompt is up and nothing pasted yet', 'control replacecomp.ok' in out and s == before, s['PropB'])

    s, out = run('greyed', copy('s_col') + click('tree.PropC'))
    check('the button is greyed where the component cannot go', 'control obj.pastecomp.off at' in out and 'control obj.pastecomp at' not in out)
    s, _ = run('greyedkey', copy('s_col') + click('tree.PropC') + ['--key', 'ctrl+v'] + W(5))
    check('and Ctrl+V leaves the object as it was', s == before, s['PropC'])

    MANY = copy('s_light') + click('tree.PropB') + until('PropD') + click('obj.pastecomp')
    s, _ = run('many', MANY + click('replacecomp.ok'))
    check('several selected all take it after one prompt',
          all(s[p].get('light') == a['light'] for p in ('PropB', 'PropC', 'PropD')), s)
    s, _ = run('manyundo', MANY + click('replacecomp.ok') + UNDO)
    check('one undo takes it off all of them', s == before, s)
    s, _ = run('some', copy('s_col') + click('tree.PropB') + until('PropD') + click('obj.pastecomp'))
    check('those that can take it do', s['PropB'].get('collider') == a['collider'] and not s['PropC'] and not s['PropD'], s)

    s, _ = run('remove', click('s_light#dots') + click('s_light#menu/Remove component'))
    check('Remove component is still there', list(s['PropA']) == ['mesh', 'collider'], s['PropA'])
