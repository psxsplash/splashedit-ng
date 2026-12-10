"""Reading and building the scene JSON the checks inspect."""
import json
import os


def find(objs, name):
    for o in objs:
        if o['name'] == name: return o
        c = find(o.get('children', []), name)
        if c: return c
    return None


def mesh_of(scene, name):
    o = find(scene['objects'], name) if scene else None
    return next((c for c in o.get('components', []) if c.get('type') == 'mesh'), None) if o else None


def crate_mesh(d):
    crates = next(o for o in d['objects'] if o['name'] == 'Crates')
    crate = next(o for o in crates['children'] if o['name'] == 'Crate')
    return next(c for c in crate['components'] if c['type'] == 'mesh')


def courtyard_scene(project):
    return json.load(open(os.path.join(project, 'courtyard.scene'), encoding='utf-8'))


def names(objects):
    return [o['name'] for o in objects]


def obj(name, pos, components, rot=(0, 0, 0, 1)):
    return {'name': name, 'active': True, 'transform': {'position': list(pos), 'rotation': list(rot), 'scale': [1, 1, 1]},
            'components': components, 'children': []}


def elements(cv):
    return {e['name']: e for e in cv['elements']}


def font_of(scene, element):
    for e in scene['canvases'][0]['elements']:
        if e['name'] == element:
            return e.get('font') or ''  # the system font is saved as null
    return None
