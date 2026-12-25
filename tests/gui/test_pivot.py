# Import settings' Pivot row: drops a glTF cube whose node is moved, turned and
# scaled on the viewport of a copy of the courtyard example (it comes in drawing
# the node's own mesh), checks the row is on, picks Bottom centre and checks the
# mesh file now sits on its origin (lowest y 0, x and z centred) with the pivot
# kept in the sidecar. A second run picks Custom and keeps the screenshot of the
# rows with their x/y/z fields open. Then Custom's own (#526): the rows stay open
# after Apply, Move by goes on from where the origin is, Origin reads and takes
# where it is in the model's file, and Move in scene puts handles in the Scene
# view that set the point without touching the object. The editor prints
#   import pivot: by X,Y,Z at X,Y,Z
import json, os, re, shutil, subprocess, tempfile
from support import TESTS as here
from support.editor import ENV
from support.script import W, click, typed


MESH = 'models/pivotcube/Cube.mesh'


def test_pivot(editor, keep, check):
    example = os.path.join(here, '..', 'examples', 'courtyard')

    root = tempfile.mkdtemp()
    src = os.path.join(root, 'pivotcube.gltf')
    # The triangle (0,0,0) (1,0,0) (0,1,0) on a node moved to (5,1,0), turned 90
    # degrees about Y and scaled 2 along X.
    open(src, 'w').write('''{"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],
"nodes":[{"name":"Cube","mesh":0,"translation":[5,1,0],"rotation":[0,0.70710678,0,0.70710678],"scale":[2,1,1]}],
"meshes":[{"primitives":[{"attributes":{"POSITION":0}}]}],
"accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3","min":[0,0,0],"max":[1,1,0]}],
"bufferViews":[{"buffer":0,"byteLength":36}],
"buffers":[{"byteLength":36,"uri":"data:application/octet-stream;base64,AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAA"}]}''')

    def run(name, args):
        """The drop on a fresh copy of the courtyard, then `args`: the editor's
    output, the node mesh's positions and the sidecar."""
        project = os.path.join(root, name)
        shutil.copytree(example, project)
        shot = os.path.join(root, name + '.png')
        r = subprocess.run([editor, '--size', '1600x960', '--project', project] + W(5) + ['--drop-now', src + '@800,400'] + W(10) +
                           ['--wait-import'] + W(10) + ['--scroll-to', '@ipivot'] + W(10) + args + ['--screenshot', shot],
                           capture_output=True, text=True, env=ENV, timeout=300)
        if keep and name == 'custom' and os.path.exists(shot): shutil.copyfile(shot, keep)
        out = (r.stdout + r.stderr).strip()
        for l in out.splitlines():
            if l.startswith('@'): print('editor: ' + l)  # a scripted control it could not find
        mesh = os.path.join(project, MESH)
        pos = None
        if os.path.exists(mesh):
            p = json.load(open(mesh))['positions']
            pos = list(zip(p[0::3], p[1::3], p[2::3]))
        side = os.path.join(project, 'models', 'pivotcube.gltf.import.json')
        return out, pos, json.load(open(side)) if os.path.exists(side) else {}

    out, before, side = run('ready', [])
    check('the dropped cube draws its node mesh', before is not None and len(before) == 3, out[-600:])
    check('the Pivot row is on', 'import pivot: ready' in out, out[-600:])
    check('no pivot in the sidecar yet', 'pivots' not in side, side)

    out, after, side = run('bottom', ['--click', '@ipivot'] + W(10) + ['--click', '@ipivot/Bottom centre'] + W(20) + ['--wait-import'] + W(20))
    check('Bottom centre sets the pivot', 'pivot: set ' + MESH in out, out[-600:])
    if after:
        lo = [min(v[i] for v in after) for i in range(3)]
        hi = [max(v[i] for v in after) for i in range(3)]
        check('the mesh sits on its origin', abs(lo[1]) < 1e-4 and abs(lo[0] + hi[0]) < 1e-4 and abs(lo[2] + hi[2]) < 1e-4, (lo, hi))
    else:
        check('the mesh is still there', False, out[-600:])
    check('the sidecar keeps the pivot', MESH in side.get('pivots', {}), side)

    out, _, side = run('custom', ['--click', '@ipivot'] + W(10) + ['--click', '@ipivot/Custom'] + W(20))
    check('Custom opens the x/y/z row', 'import pivot: ready custom' in out, out[-600:])
    check('Custom alone changes nothing', 'pivots' not in side, side)

    CUSTOM = click('ipivot') + W(7) + click('ipivot/Custom') + W(10) + ['--scroll-to', '@ipivotapply'] + W(5)
    APPLY = click('ipivotapply') + W(17) + ['--wait-import'] + W(20)

    def point(out):
        hits = re.findall(r'^import pivot: by (\S+) at (\S+)$', out, re.M)
        return [tuple(float(v) for v in p.split(',')) for p in hits[-1]] if hits else None

    def near(a, b, tol=1e-3):
        return a is not None and all(abs(x - y) <= tol for x, y in zip(a, b))

    def kept(side):
        p = side.get('pivots', {}).get(MESH)
        return p and tuple(p[k] for k in 'xyz') if isinstance(p, dict) else p

    out, _, side = run('nudge', CUSTOM + typed('ipivotby.y', '0.1') + APPLY + typed('ipivotby.y', '0.05') + APPLY)
    check('every control was drawn', 'no such control drawn' not in out, [l for l in out.splitlines() if l.startswith('@')])
    check('two moves add up in the sidecar', near(kept(side), (0, 0.15, 0)), side)
    check('the rows are still open, at no move from there', near((point(out) or [None])[0], (0, 0, 0)) and near(point(out)[1], (0, 0.15, 0)),
          point(out))
    widths = [int(m.group(2)) - int(m.group(1)) for m in re.finditer(r'^control ipivot(?:by|at)\.[xyz] at (\d+),\d+ (\d+),\d+$', out, re.M)]
    check('the six fields have room for a value', len(widths) == 6 and min(widths) >= 70, widths)

    out, _, side = run('absolute', CUSTOM + typed('ipivotby.y', '0.1') + APPLY + typed('ipivotat.y', '0.25') + typed('ipivotat.x', '-0.5'))
    check('Origin given, Move by follows', near((point(out) or [None])[0], (-0.5, 0.15, 0)), point(out))

    out, _, side = run('handles', CUSTOM + click('ipivothandles') + W(5) + ['--drag', '@vp.move.y,0,0,0,-40'] + W(5) + APPLY)
    check('every control was drawn', 'no such control drawn' not in out, [l for l in out.splitlines() if l.startswith('@')])
    p = kept(side)
    print('dragged to', p)
    check('dragging the Y handle up moves the origin up alone', p and p[1] > 0.05 and abs(p[0]) < 1e-3 and abs(p[2]) < 1e-3, p)
    check('Apply set it', 'pivot: set ' + MESH in out, out[-600:])
