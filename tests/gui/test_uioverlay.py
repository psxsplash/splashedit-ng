# The Scene view's UI button (splashedit-ng#555): hidden (the default), scene
# and UI, UI only. The canvases shown at start are drawn in the 4:3 frame of
# the game, blended elements over the scene's own picture.
import json, os, re, tempfile
from support.editor import launch
from support.png import read_png_rgb
from support.projects import copy_courtyard
from support.script import W, click

RED, GREY = (255, 0, 0), (132, 132, 132)


def box(name, rect, color, **kw):
    e = {'type': 'box', 'name': name, 'visible': True, 'rect': rect, 'anchorMin': [0, 0], 'anchorMax': [0, 0], 'color': color}
    e.update(kw)
    return e


def project():
    d = copy_courtyard()
    path = os.path.join(d, 'courtyard.scene')
    s = json.load(open(path, encoding='utf-8'))
    cv = lambda n, els, visible=True: {'name': n, 'visible': visible, 'sortOrder': 0, 'defaultFont': None, 'elements': els}
    # `edge` is flush with the screen's left side; `half` blends.
    s['canvases'] = [cv('hud', [box('edge', [0, 60, 24, 40], [1, 0, 0]), box('solid', [40, 60, 40, 30], [1, 0, 0]),
                                box('half', [40, 150, 60, 40], [0.5, 0.5, 0.5], blend='half'),
                                box('plus', [120, 150, 60, 40], [0.5, 0.5, 0.5], blend='add'),
                                box('minus', [200, 150, 60, 40], [0.5, 0.5, 0.5], blend='subtract')]),
                     cv('off', [box('off', [120, 60, 40, 30], [0, 1, 0])], visible=False),
                     cv('loading', [box('loading', [200, 60, 40, 30], [0, 0, 1])])]
    s.setdefault('settings', {})['loadingCanvas'] = 'loading'
    json.dump(s, open(path, 'w'), indent=1)
    return d


def test_uioverlay(editor, check, keep):
    d = project()
    work = tempfile.mkdtemp()
    settings = os.path.join(work, 'play.cfg')

    def run(name, args, player):
        out = os.path.abspath(keep) + '-' + name + '.png' if keep else os.path.join(work, name + '.png')
        # The gizmos draw over the canvases, the nav region's fill among them: off.
        cam = click('vp.gizmos') + (click('vp.camera') + click('camera/Player') if player else [])
        r = launch([editor, '--size', '1600x960', '--project', d, '--play-settings', settings, '--prefs-dir', work] +
                   W(10) + cam + args + ['--move', '700,900'] + W(20) + ['--screenshot', out], timeout=300)
        text = r.stdout + r.stderr
        check(name + ': every control was drawn', 'no such control drawn' not in text, text[-400:])
        ctl = {m[0]: tuple(map(int, m[1:])) for m in re.findall(r'^control (\S+) at (\d+),(\d+) (\d+),(\d+)$', text, re.M)}
        saved = dict(l.split('=', 1) for l in open(settings).read().splitlines()) if os.path.exists(settings) else {}
        return read_png_rgb(out), ctl, saved.get('ui_overlay')

    for player in (True, False):
        view = 'player' if player else 'perspective'
        if os.path.exists(settings):
            os.remove(settings)
        plain, ctl, _ = run(view + '-hidden', [], player)
        check(view + ': the UI is hidden at first', 'vp.uiframe' not in ctl, ctl.get('vp.uiframe'))
        if 'vp.ui' not in ctl:
            check(view + ': there is a UI button', False, sorted(ctl)[:30])
            check.stop()
        both, ctl, saved = run(view + '-both', click('vp.ui'), player)
        check(view + ': the button shows scene and UI, and it is kept', 'vp.uiframe' in ctl and saved == '1', saved)
        if 'vp.uiframe' not in ctl:
            check.stop()
        x0, y0, x1, y1 = ctl['vp.uiframe']
        vx0, vy0, vx1, vy1 = ctl['vp.view']
        check(view + ': the frame is 4:3 and inside the view',
              abs((x1 - x0) * 3 - (y1 - y0) * 4) <= 8 and x0 >= vx0 and x1 <= vx1 and y0 >= vy0 and y1 <= vy1,
              (ctl['vp.uiframe'], ctl['vp.view']))
        if player and 'vp.playerframe' in ctl:
            check('the frame is the Player view\'s', all(abs(a - b) <= 1 for a, b in zip(ctl['vp.uiframe'], ctl['vp.playerframe'])),
                  (ctl['vp.uiframe'], ctl['vp.playerframe']))

        def at(img, sx, sy, dx=0):
            x = int(x0 + (sx + 0.5) * (x1 - x0) / 320) + dx
            y = int(y0 + (sy + 0.5) * (y1 - y0) / 240)
            return tuple(img[2][y][x * 3:x * 3 + 3])

        near = lambda a, b, t=4: all(abs(i - j) <= t for i, j in zip(a, b))
        check(view + ': an opaque box is drawn where the game has it', near(at(both, 60, 75), RED), at(both, 60, 75))
        check(view + ': and its edge is at its edge', near(at(both, 40, 75, 1), RED) and near(at(both, 79, 75, -1), RED)
              and not near(at(both, 38, 75), RED) and not near(at(both, 81, 75), RED),
              [at(both, 38, 75), at(both, 81, 75)])
        check(view + ': a box at x 0 starts at the frame\'s edge', near(at(both, 0, 80), RED) and not near(at(both, 0, 80, -4), RED),
              (at(both, 0, 80), at(both, 0, 80, -4)))
        check(view + ': a hidden canvas is not drawn', near(at(both, 140, 75), at(plain, 140, 75)), at(both, 140, 75))
        check(view + ': nor the loading canvas', near(at(both, 220, 75), at(plain, 220, 75)), at(both, 220, 75))
        for name, sx, mix in (('half', 70, lambda s: tuple((c + 132) // 2 for c in s)),
                              ('add', 150, lambda s: tuple(min(255, c + 132) for c in s)),
                              ('subtract', 230, lambda s: tuple(max(0, c - 132) for c in s))):
            pts = [(sx + i, 170 + j) for i in (-12, 0, 12) for j in (-8, 0, 8)]
            good = sum(near(at(both, *p), mix(at(plain, *p))) for p in pts)
            check(view + ': ' + name + ' blends with the scene behind it', good >= 8,
                  (good, [(at(plain, *p), at(both, *p)) for p in pts[:3]]))

        only, ctl, saved = run(view + '-only', click('vp.ui'), player)
        check(view + ': a second click shows the UI only, and it is kept', saved == '2', saved)
        check(view + ': the box stays', near(at(only, 60, 75), RED), at(only, 60, 75))
        flat = {at(only, sx, sy) for sx in range(120, 200, 7) for sy in range(100, 130, 7)}
        check(view + ': the scene is gone', len(flat) <= 2, sorted(flat)[:6])
        again, ctl, saved = run(view + '-again', [], player)
        check(view + ': it is UI only at the next start', 'vp.uiframe' in ctl and at(again, 150, 110) == at(only, 150, 110),
              (at(again, 150, 110), at(only, 150, 110)))
        back, ctl, saved = run(view + '-back', click('vp.ui'), player)
        check(view + ': a third click hides it', 'vp.uiframe' not in ctl and saved == '0' and near(at(back, 60, 75), at(plain, 60, 75)),
              (saved, at(back, 60, 75)))
