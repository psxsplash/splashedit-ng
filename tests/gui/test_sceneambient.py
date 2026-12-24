# The scene's Ambient colour (#470) in the Rendering section: Paste on its
# well sets settings.ambient (one undo step, black is not saved), and the
# viewport draws Baked vertices lighter with it, as the export does.
import json, os, re, shutil, tempfile
from support import TESTS as here
from support.editor import launch
from support.png import read_png_rgb as png
from support.projects import light_project
from support.rects import centre_xy as centre


def q(c):
    return [round(v * 255) for v in c[:3]]


def light_of(s, name):
    o = next(o for o in s['objects'] if o['name'] == name)
    return next(c for c in o['components'] if c['type'] == 'light')


def test_sceneambient(editor, check):
    W = ['--wait', '3']

    def run(make, head, args):
        d, scene = make()
        cmd = [editor, '--size', '1600x960', '--project', d, '--scene', scene] + head + args + ['--wait', '5']
        png_path = os.path.join(d, 'shot.png')
        cmd += ['--screenshot', png_path]
        r = launch(cmd, timeout=150)
        lines = (r.stdout + r.stderr).strip().splitlines()
        missing = [l for l in lines if 'no such control drawn' in l]
        check('every control the script names was drawn', not missing, missing)
        rects = {}
        for l in lines:
            m = re.match(r'control (\S+) at (-?\d+),(-?\d+) (-?\d+),(-?\d+)$', l)
            if m: rects[m.group(1)] = tuple(int(v) for v in m.groups()[1:])
        out = '\n'.join(l for l in lines if not l.startswith('control '))
        return json.load(open(scene, encoding='utf-8')), out, rects, png_path

    # ---------------- Paste a light's colour on Ambient ----------------
    lorig = json.load(open(os.path.join(here, 'light', 'light.scene'), encoding='utf-8'))
    check('the light scene starts with no ambient', 'ambient' not in lorig['settings'], lorig['settings'])
    RED = light_of(lorig, 'Red')['color']
    _, out, frects, _ = run(light_project, ['--wait', '20'], [])
    check('the scene Ambient well is named scene.ambientcol', 'scene.ambientcol' in frects, sorted(frects)[:30])
    check('the inspector reports a black ambient', 'ambient #000000' in out, out[-300:])
    _, _, rects, _ = run(light_project, ['--select', 'Red', '--wait', '20'], [])
    if 'scene.ambientcol' not in frects or 'obj.lcol' not in rects or 'tree.Lit' not in rects:
        check.stop()
    AMB, LCOL, lit = frects['scene.ambientcol'], rects['obj.lcol'], rects['tree.Lit']
    ROOT = '%d,%d' % ((lit[0] + lit[2]) // 2, lit[1] - (lit[3] - lit[1]) // 2)  # the scene's own row
    PASTE = (['--click', centre(LCOL, 1)] + W + ['--click', '@obj.lcol.menu/Copy'] + W + ['--click', ROOT] + W +
             ['--click', centre(AMB, 1)] + W + ['--click', '@scene.ambientcol.menu/Paste'] + W)
    HEAD = ['--select', 'Red', '--wait', '20']
    s, out, _, _ = run(light_project, HEAD, PASTE + ['--key', 'ctrl+s'] + W)
    check("Paste on Ambient sets settings.ambient to Red's colour", q(s['settings'].get('ambient', [0, 0, 0])) == q(RED),
          (s['settings'].get('ambient'), out[-300:]))
    check('the fog block is as it was', s['settings']['fog'] == lorig['settings']['fog'], s['settings']['fog'])
    # One Ctrl+Z takes it back; a Duplicate after it makes the save write; black is not saved.
    s, out, _, _ = run(light_project, HEAD, PASTE + ['--key', 'ctrl+z'] + W + ['--click', '@tree.Lit'] + W +
                       ['--key', 'ctrl+d'] + W + ['--key', 'ctrl+s'] + W)
    check('the Duplicate after the undo was saved (the save wrote)', len(s['objects']) == len(lorig['objects']) + 1,
          [o['name'] for o in s['objects']])
    check('one Ctrl+Z puts the ambient back to black, which is not saved', 'ambient' not in s['settings'], s['settings'])

    # ---------------- The viewport draws it ----------------
    def courtyard(ambient):
        def make():
            project = os.path.join(tempfile.mkdtemp(), 'courtyard')
            shutil.copytree(os.path.join(here, '..', 'examples', 'courtyard'), project)
            scene = os.path.join(project, 'courtyard.scene')
            if ambient:
                d = json.load(open(scene, encoding='utf-8'))
                d['settings']['ambient'] = ambient
                json.dump(d, open(scene, 'w', encoding='utf-8'), indent=2)
            return project, scene
        return make

    def mean(ambient):
        _, out, rects, shot = run(courtyard(ambient), ['--no-overlays', '--wait', '10'], [])
        v = rects.get('vp.view')
        if not v: return None, out
        _, _, rows = png(shot)
        n = tot = 0
        for y in range(v[1] + 4, v[3] - 4, 4):
            r = rows[y]
            for x in range(v[0] + 4, v[2] - 4, 4):
                n += 1
                tot += r[3 * x] + r[3 * x + 1] + r[3 * x + 2]
        return tot / max(n, 1), out

    dark, out0 = mean(None)
    light, out1 = mean([0.5, 0.5, 0.5])
    check('the inspector reports the ambient colour', 'ambient #808080' in out1, out1[-300:])
    check('with a grey ambient the viewport is lighter', dark is not None and light is not None and light > dark + 10,
          (dark, light))
