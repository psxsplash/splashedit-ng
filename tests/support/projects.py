"""Temp projects the GUI checks start from."""
import json
import os
import shutil
import tempfile
from . import COURTYARD
from . import TESTS


def ui_project_dir():
    """tests/ui/ui.scene as a project of its own, its fonts and texture copied in."""
    d = os.path.join(tempfile.mkdtemp(), 'ui')
    os.makedirs(os.path.join(d, 'fonts'))
    os.makedirs(os.path.join(d, 'textures'))
    s = json.load(open(os.path.join(TESTS, 'ui', 'ui.scene'), encoding='utf-8'))
    for f in s['fonts']:
        shutil.copy(os.path.join(TESTS, 'ui', f['source']), os.path.join(d, 'fonts'))
        f['source'] = 'fonts/' + os.path.basename(f['source'])
    for e in s['canvases'][0]['elements']:
        if 'texture' in e:
            shutil.copy(os.path.join(TESTS, 'ui', e['texture']), os.path.join(d, 'textures'))
            e['texture'] = 'textures/' + os.path.basename(e['texture'])
    json.dump(s, open(os.path.join(d, 'ui.scene'), 'w'), indent=1)
    return d


def light_project():
    d = os.path.join(tempfile.mkdtemp(), 'light')
    shutil.copytree(os.path.join(TESTS, 'light'), d)
    return d, os.path.join(d, 'light.scene')


def copy_courtyard():
    project = os.path.join(tempfile.mkdtemp(), 'courtyard')
    shutil.copytree(COURTYARD, project)
    return project
