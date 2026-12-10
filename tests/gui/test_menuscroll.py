# Long menus and the Add object picker in a short window (#378), driven
# through the GUI:
#  - a menu taller than the window stays inside it and shows a thumb, and
#    dragging the thumb brings its last row into view, as the title-bar menus
#    do. Right-click menus: the Project panel's menu for a mesh (its last row
#    Copy path), the Scene tree's menu for an object (its last row Pin in
#    Inspector) and the Project panel's type filter (its last row Other files);
#  - a title-bar menu longer than the window stops at its bottom and shows a
#    thumb; dragging the thumb brings its last row into view;
#  - View > Panels and View > Timeline are submenus: the View menu lists
#    them, not their rows, and Panels opens its rows beside it;
#  - the Add object picker fills a tall window, and in a short one shows a
#    thumb that scrolls it.
import os, re, shutil, tempfile
import pytest
from support import TESTS as here
from support.editor import launch


# At 1000x170: "meshes" in the Project panel's folder tree, then the first
# file in its grid (a mesh) once that folder is open.
SHORT = '1000x170'


MESHES_ROW = '350,92'


MESH_TILE = '530,85'


# At 1000x300: the "Floor" row in the Scene tree.
TREE = '1000x300'


FLOOR_ROW = '98,179'


# At 1000x240 the Project panel's header is clear of the title bar (at 170 it
# is not) and its type filter's list still does not fit.
TYPES = '1000x240'


def inside(rect, box):
    return bool(rect and box) and rect[1] >= box[1] and rect[3] <= box[3]


@pytest.fixture
def run(editor, check):
    example = os.path.join(here, '..', 'examples', 'courtyard')
    work = tempfile.mkdtemp()
    settings = os.path.join(work, 'prefs', 'play.cfg')
    ENV = dict(os.environ, SPLASHEDIT_REDUX='/nonexistent/pcsx-redux')

    def run(size, args, shot=None):
        """Runs the editor at `size` on a fresh courtyard copy, then `args`, and
    returns the controls drawn in the last frame {name: (x0, y0, x1, y1)}.
    `shot` names the screenshot in the work folder (else shot.png in the copy)."""
        project = os.path.join(tempfile.mkdtemp(), 'courtyard')
        shutil.copytree(example, project)
        cmd = [editor, '--size', size, '--project', project, '--play-settings', settings, '--wait', '5'] + args + \
            ['--wait', '5', '--screenshot', os.path.join(work, shot) if shot else os.path.join(project, 'shot.png')]
        r = launch(cmd, env=ENV, timeout=180)
        lines = (r.stdout + r.stderr).strip().splitlines()
        missing = [l for l in lines if 'no such control drawn' in l]
        check(size + ': every control the script names was drawn', not missing, missing)
        rects = {}
        for l in lines:
            m = re.match(r'control (.+) at (-?\d+),(-?\d+) (-?\d+),(-?\d+)$', l)
            if m:
                rects[m.group(1)] = tuple(int(v) for v in m.groups()[1:])
        return rects
    run.work = work
    return run


CONTEXT_MENUS = [
    pytest.param('the Project menu for a mesh', SHORT, 170,
                 ['--click', MESHES_ROW, '--wait', '3', '--click', MESH_TILE + ',1', '--wait', '3'], 'assets.menu', 'Copy path', 'assets',
                 id='project-mesh'),
    pytest.param("the Scene tree's menu", TREE, 300, ['--click', FLOOR_ROW + ',1', '--wait', '3'], 'treemenu', 'Pin in Inspector', 'tree',
                 id='scene-tree'),
    pytest.param("the Project panel's type filter", TYPES, 240, ['--click', '@project.typefilter', '--wait', '3'], 'project.types',
                 'Other files', 'types', id='type-filter'),
]


@pytest.mark.parametrize('label, size, height, open_args, menu, last, shot', CONTEXT_MENUS)
def test_contextmenuscroll(run, check, label, size, height, open_args, menu, last, shot):
    names = lambda c: sorted(k for k in c if k.startswith(menu))
    c = run(size, open_args, shot + '-open.png')
    box = c.get(menu + '#popup')
    check(label + ' opens', box is not None, names(c))
    check(label + ' stays inside the window', box and box[1] >= 0 and box[3] <= height, box)
    check(label + ' shows a thumb', menu + '/thumb' in c, names(c))
    check(label + ': ' + last + ', at the bottom, is not wholly in view yet', not inside(c.get(menu + '/' + last), box),
          (c.get(menu + '/' + last), box))
    c = run(size, open_args + ['--drag', '@' + menu + '/thumb,0,0,0,300', '--wait', '3'], shot + '-dragged.png')
    row, box = c.get(menu + '/' + last), c.get(menu + '#popup')
    check(label + ': the dragged thumb shows ' + last + ' inside the menu', inside(row, box) and box[3] <= height, (row, box))
    print('screenshots in ' + run.work)


def test_menuscroll(run, check):
    VIEW = ['--click', '@menu.view', '--wait', '3']

    # View in a tall window: Panels and Timeline are rows of their own, no thumb.
    c = run('1600x960', VIEW)
    check('View lists Panels and Timeline', 'menu.view/Panels' in c and 'menu.view/Timeline' in c, sorted(k for k in c if k.startswith('menu.')))
    check("View does not list the panels' rows", 'menu.view/Project' not in c and 'menu.view/Console' not in c, sorted(c))
    check('View fits: no thumb', 'menu.view/thumb' not in c, c.get('menu.view/thumb'))

    # Panels opens beside the View menu with its rows.
    c = run('1600x960', VIEW + ['--click', '@menu.view/Panels', '--wait', '3'])
    sub, menu = c.get('menu.view/Panels#popup'), c.get('menu.view#popup')
    check('Panels opens a submenu right of the View menu', sub and menu and sub[0] >= menu[2], (sub, menu))
    check('Panels lists the panels', all('menu.view/Panels/' + k in c for k in ('Project', 'Console', 'Strings', 'Frame Debugger')),
          sorted(k for k in c if k.startswith('menu.view/Panels/')))

    # View in a short window: cut at the window's bottom, with a thumb.
    c = run('900x360', VIEW)
    menu = c.get('menu.view#popup')
    check('View stops at the window bottom', menu and menu[3] <= 360, menu)
    check('View shows a thumb', 'menu.view/thumb' in c, sorted(k for k in c if k.startswith('menu.view')))
    check('Timeline, past the bottom, is not clickable yet', 'menu.view/Timeline' not in c, c.get('menu.view/Timeline'))

    # Dragging the thumb down brings the last row, Timeline, into view.
    c = run('900x360', VIEW + ['--drag', '@menu.view/thumb,0,0,0,300', '--wait', '3'])
    row, menu = c.get('menu.view/Timeline'), c.get('menu.view#popup')
    check('the dragged thumb shows Timeline inside the menu', row and menu and row[1] >= menu[1] and row[3] <= menu[3], (row, menu))

    # Add object: every preset in a tall window, a thumb in a short one.
    c = run('1600x960', ['--key', 'ctrl+a', '--wait', '3'])
    rows = [k for k in c if k.startswith('##addobject/') and k != '##addobject/thumb']
    check('Add object shows more than 10 rows in a tall window', len(rows) > 10, len(rows))
    c = run('1024x600', ['--key', 'ctrl+a', '--wait', '3'])
    check('Add object shows a thumb in a short window', '##addobject/thumb' in c, sorted(k for k in c if k.startswith('##addobject')))
    check('Path, the last preset, is not shown yet', '##addobject/Path' not in c, c.get('##addobject/Path'))
    c = run('1024x600', ['--key', 'ctrl+a', '--wait', '3', '--drag', '@##addobject/thumb,0,0,0,300', '--wait', '3'])
    check('dragging the thumb shows Path', '##addobject/Path' in c, sorted(k for k in c if k.startswith('##addobject')))

