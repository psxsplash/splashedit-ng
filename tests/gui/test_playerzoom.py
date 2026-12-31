# The wheel in the Player view (splashedit-ng#555): the camera stays where the
# player is, so the wheel enlarges the finished picture around the pointer.
# Picking, the gizmo, the 4:3 frame and the canvases follow it, a pan drag
# moves it, the percentage button goes back. The UI alone zooms the same way.
import os, re, tempfile
from support.editor import launch
from support.png import read_png_rgb
from support.projects import copy_courtyard
from support.script import W, click


def test_playerzoom(editor, check, keep):
    project = copy_courtyard()
    work = tempfile.mkdtemp()
    settings = os.path.join(work, 'play.cfg')

    def run(name, args):
        out = os.path.abspath(keep) + '-' + name + '.png' if keep else os.path.join(work, name + '.png')
        if os.path.exists(settings):
            os.remove(settings)
        r = launch([editor, '--size', '1600x960', '--project', project, '--play-settings', settings, '--prefs-dir', work] +
                   W(10) + click('vp.gizmos') + args + ['--move', '700,900'] + W(20) + ['--screenshot', out], timeout=300)
        text = r.stdout + r.stderr
        check(name + ': every control was drawn', 'no such control drawn' not in text, text[-400:])
        ctl = {m[0]: tuple(map(int, m[1:])) for m in re.findall(r'^control (\S+) at (-?\d+),(-?\d+) (-?\d+),(-?\d+)$', text, re.M)}
        zoom = re.findall(r'^scene view: zoom (\d+)% at (\S+) (\S+)$', text, re.M)
        picked = re.findall(r'^selection: .*?all=(.*)$', text, re.M)
        state = (int(zoom[-1][0]), float(zoom[-1][1]), float(zoom[-1][2])) if zoom else None
        return read_png_rgb(out), ctl, state, picked[-1] if picked else ''

    player = click('vp.camera') + click('camera/Player')
    base, ctl, state, _ = run('base', player)
    vx0, vy0, vx1, vy1 = ctl['vp.view']
    w, h = vx1 - vx0, vy1 - vy0
    # The pointer on the front crate.
    px, py = int(vx0 + 0.323 * w), int(vy0 + 0.69 * h)
    wheel = lambda steps: ['--wheel', '%d,%d,%d' % (px, py, steps)] + W(5)
    z = 1.25 ** 4

    def pix(img, x, y):
        return tuple(img[2][int(y)][int(x) * 3:int(x) * 3 + 3])

    # Points of the view clear of the buttons over it.
    grid = [(x, y) for x in range(vx0 + 60, vx1 - 160, 23) for y in range(vy0 + 90, vy1 - 110, 19)]
    near = lambda a, b: all(abs(i - j) <= 24 for i, j in zip(a, b))
    same = lambda a, b: sum(near(a(p), b(p)) for p in grid) / len(grid)
    under = lambda x, y: (px + (x - px) / z, py + (y - py) / z)  # the unzoomed point seen at x, y

    big, bctl, state, _ = run('zoomed', player + wheel(4))
    check('four notches give 244%', state and state[0] == 244, state)
    if not state or state[0] != 244:
        check.stop()
    enlarged = same(lambda p: pix(big, *p), lambda p: pix(base, *under(*p)))
    unmoved = same(lambda p: pix(big, *p), lambda p: pix(base, *p))
    check('the picture is the unzoomed one enlarged around the pointer', enlarged > 0.8 and unmoved < 0.5, (enlarged, unmoved))
    check('there is a way back on screen', 'vp.zoom' in bctl, sorted(bctl)[:20])
    frame = ctl['vp.playerframe']
    want = [px + (frame[0] - px) * z, py + (frame[1] - py) * z, px + (frame[2] - px) * z, py + (frame[3] - py) * z]
    check('the 4:3 frame follows', all(abs(a - b) <= 4 for a, b in zip(bctl['vp.playerframe'], want)), (bctl['vp.playerframe'], want))

    # The front crate under a point that shows the floor at 100%.
    qx, qy = px + 110, py + 50
    _, _, _, flat = run('pick-100', player + ['--click', '%d,%d' % (qx, qy)] + W(3))
    _, pctl, _, picked = run('pick', player + wheel(4) + ['--click', '%d,%d' % (qx, qy)] + W(3))
    check('a click picks what the zoomed picture shows', picked == 'Crate' and flat != 'Crate', (picked, flat))
    if 'vp.move.c' in pctl:
        _, octl, _, _ = run('gizmo-100', player + ['--click', '%d,%d' % tuple(map(int, under(qx, qy)))] + W(3))
        a, b = octl['vp.move.c'], pctl['vp.move.c']
        want = (px + ((a[0] + a[2]) / 2 - px) * z, py + ((a[1] + a[3]) / 2 - py) * z)
        got = ((b[0] + b[2]) / 2, (b[1] + b[3]) / 2)
        check('the gizmo follows', abs(got[0] - want[0]) <= 4 and abs(got[1] - want[1]) <= 4, (got, want))
    else:
        check('the gizmo is drawn', False, sorted(pctl)[:20])

    drag = ['--drag', '%d,%d,%d,%d,2' % (px, py, px + 96, py - 64)] + W(3)
    _, _, moved, _ = run('dragged', player + wheel(4) + drag)
    check('a middle drag moves the picture with the pointer', moved and abs(moved[1] - (state[1] + 96 / w)) < 0.01
          and abs(moved[2] - (state[2] - 64 / h)) < 0.01, (state, moved))
    hand = click('tool.hand') + ['--drag', '%d,%d,%d,%d,0' % (px, py, px + 96, py - 64)] + W(3)
    _, _, moved2, _ = run('hand', player + wheel(4) + hand)
    check('and so does the hand tool', moved2 == moved, (moved, moved2))

    back, kctl, state, _ = run('back', player + wheel(4) + drag + click('vp.zoom'))
    check('the button goes back to 100%', state == (100, 0, 0) and 'vp.zoom' not in ctl, state)
    restored = same(lambda p: pix(back, *p), lambda p: pix(base, *p))
    check('and to the same picture, the camera unmoved by all of it', restored > 0.98, restored)
    _, _, state, _ = run('notches', player + wheel(4) + wheel(-4))
    check('wheeling back out ends at 100%', state == (100, 0, 0), state)

    away = click('vp.camera') + click('camera/Perspective') + click('vp.camera') + click('camera/Player')
    _, _, state, _ = run('left', player + wheel(4) + away)
    check('leaving the Player view resets it', state == (100, 0, 0), state)

    free, _, _, _ = run('free-before', [])
    dollied, _, state, _ = run('free-wheel', wheel(4))
    moved3 = same(lambda p: pix(dollied, *p), lambda p: pix(free, *under(*p)))
    check('a free view keeps the wheel for the camera', state == (100, 0, 0) and
          same(lambda p: pix(dollied, *p), lambda p: pix(free, *p)) < 0.9 and moved3 < 0.8, (state, moved3))

    _, uctl, _, _ = run('ui', player + click('vp.ui'))
    over, octl, state, _ = run('ui-zoomed', player + click('vp.ui') + wheel(4))
    scaled = lambda f: [px + (f[0] - px) * z, py + (f[1] - py) * z, px + (f[2] - px) * z, py + (f[3] - py) * z]
    check('the canvases follow', state[0] == 244 and all(abs(a - b) <= 4 for a, b in zip(octl['vp.uiframe'], scaled(uctl['vp.uiframe']))),
          (state, octl.get('vp.uiframe'), uctl.get('vp.uiframe')))

    only = click('vp.ui') + click('vp.ui')
    _, actl, _, _ = run('alone', only)
    _, zctl, state, _ = run('alone-zoomed', only + wheel(4))
    check('the UI alone zooms, whatever the camera', state[0] == 244 and
          all(abs(a - b) <= 4 for a, b in zip(zctl['vp.uiframe'], scaled(actl['vp.uiframe']))),
          (state, zctl.get('vp.uiframe'), actl.get('vp.uiframe')))
    _, _, moved, _ = run('alone-dragged', only + wheel(4) + drag)
    check('and a middle drag moves it', abs(moved[1] - (state[1] + 96 / w)) < 0.01, (state, moved))
    _, _, state, _ = run('alone-off', only + wheel(4) + click('vp.ui'))
    check('showing the scene again in a free view resets it', state == (100, 0, 0), state)
