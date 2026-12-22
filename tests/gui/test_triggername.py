# The Trigger section's "In scripts" row: TriggerBoxes.<object name>, in
# brackets when the name is not one word, and a warning on a second box of the
# same name, which scripts cannot reach. A Trigger that is not exported has none.
import json, os
from support.editor import run_editor


def trigger(name, x, active=True):
    return {'name': name, 'active': active,
            'transform': {'position': [x, 1.0, 0.0], 'rotation': [0.0, 0.0, 0.0, 1.0], 'scale': [1.0, 1.0, 1.0]},
            'components': [{'type': 'trigger', 'size': [1.0, 2.0, 1.0], 'lua': None}], 'children': []}


def test_triggername(editor, tmp_path, check, courtyard_copy, keep):
    project = courtyard_copy(os.path.join(str(tmp_path), 'courtyard'))
    path = os.path.join(project, 'courtyard.scene')
    s = json.load(open(path))
    s['objects'] += [trigger('Door', -4.0), trigger('Back yard', 4.0), trigger('Off', 2.0, False)]
    twin = {'name': 'Twins', 'active': True, 'transform': trigger('', 0.0)['transform'], 'components': [], 'children': [trigger('Door', 0.0)]}
    s['objects'].append(twin)
    json.dump(s, open(path, 'w'))

    def rows(name, *then):
        flags = ['--select', name, '--wait', '5', *then]
        shot = os.path.join(keep or str(tmp_path), 'triggername.png')
        r = run_editor(editor, project, '--wait', '10', *flags, screenshot=shot)
        return [l for l in r.out.splitlines() if l.startswith('trigger name: ')], r

    got, r = rows('Back yard')
    check('a name of two words goes in brackets', got == ['trigger name: TriggerBoxes["Back yard"]'], r.out[-1500:])
    got, r = rows('Door')
    check('a one-word name is a field', got == ['trigger name: TriggerBoxes.Door'], r.out[-1500:])
    got, r = rows('Twins', '--click', '@tree.Door', '--wait', '10')
    check('a second box of that name says to rename', got == ['trigger name: Same name as Trigger 0: rename the object'], r.out[-1500:])
    got, r = rows('Off')
    check('a box that is not exported has no name', got == [], r.out[-1500:])
