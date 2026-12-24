# Build > Performance Map (src/editor/perfmap.hh, src/main_screen/play/perf_map.cpp),
# driven through the GUI on a copy of the courtyard.
#
# The menu item runs Play with the profiler build of the engine beside the
# configured one (psxsplash-profiler.ps-exe) and perfmap.pos in the Play
# folder: points sampled over the export's nav regions ("perfmap: walk points
# N regions R step S yaws Y"). The stand-in pcsx-redux (SPLASHEDIT_REDUX, a
# Python script) copies perfmap.pos, prints psxsplash's walk lines for every
# point and yaw with a render time that grows along X and a Lua-heavy total
# that does not, then exits. The editor must report "perfmap: done poses P
# min A median B max C" from the render times (not the totals), paint every
# region and point ("perfmap: painted regions R points N poses P") with the
# legend (perfmap.legend) over the Scene view, and a plain Play afterwards
# must find no perfmap.pos. Without the profiler build the map does not run
# and says why.
import json, os, re, shutil, stat, struct, subprocess, sys, tempfile
from support import TESTS as here
from support.editor import ENV
from support.png import read_png_rgb as png_rgb

MENU = ['--click', '@menu.build', '--wait', '3', '--click', '@menu.build/Performance Map', '--wait', '3']

FAKE = r'''#!%(python)s -I
# A stand-in pcsx-redux for Build > Performance Map: psxsplash-profiler's walk.
import os, struct, sys, time
args = sys.argv[1:]
pcdrv = args[args.index('-pcdrvbase') + 1]
engine = os.path.basename(args[args.index('-loadexe') + 1])
log = %(log)r
n = 0
while os.path.exists('%%s.%%d.json' %% (log, n)): n += 1
pos = os.path.join(pcdrv, 'perfmap.pos')
data = open(pos, 'rb').read() if os.path.exists(pos) else None
import json
json.dump({'engine': engine, 'pos': data.hex() if data else None}, open('%%s.%%d.json' %% (log, n), 'w'))
if data:
    count, yaws = struct.unpack_from('<HH', data, 6)
    xs = [struct.unpack_from('<i', data, 16 + 12 * i)[0] for i in range(count)]
    lo, hi = min(xs), max(xs)
    print('psxsplash: perf begin %%d %%d' %% (count, yaws), flush=True)
    for i in range(count):
        for k in range(yaws):
            render = 8000 + (40000 * (xs[i] - lo) // max(1, hi - lo)) + 500 * k
            lua = 60000 - render  # total = render + lua: flat, the map must not use it
            print('psxsplash: perf point %%d yaw %%d total %%d max %%d render %%d anim 0 coll 300 lua %%d ctrl 50 nav 200 '
                  'other 0 stream 0' %% (i, k, render + lua + 550, render + lua + 900, render, lua), flush=True)
    print('psxsplash: perf done %%d' %% count, flush=True)
time.sleep(2)
'''


def test_perfmap(editor, keep, check):
    example = os.path.join(here, '..', 'examples', 'courtyard')
    work = tempfile.mkdtemp()
    engines = os.path.join(work, 'engine')
    os.makedirs(engines)
    for name in ('psxsplash.ps-exe', 'psxsplash-profiler.ps-exe'):
        with open(os.path.join(engines, name), 'wb') as fh:
            fh.write(b'PS-X EXE fake')
    log = os.path.join(work, 'fake')
    redux = os.path.join(work, 'fake-redux.py')
    with open(redux, 'w', newline='\n') as fh:
        fh.write(FAKE % {'python': sys.executable, 'log': log})
    os.chmod(redux, os.stat(redux).st_mode | stat.S_IXUSR | stat.S_IXGRP | stat.S_IXOTH)
    PLAY = dict(ENV, SPLASHEDIT_REDUX=redux, SPLASHEDIT_PSXSPLASH=os.path.join(engines, 'psxsplash.ps-exe'))

    def run(name, args, env):
        project = os.path.join(tempfile.mkdtemp(), 'courtyard')
        shutil.copytree(example, project)
        shot = os.path.join(keep or work, 'perfmap-' + name + '.png')
        cmd = [editor, '--size', '1600x960', '--project', project, '--scene', os.path.join(project, 'courtyard.scene'),
               '--wait', '20', '--wait-export'] + args + ['--move', '760,940', '--wait', '10', '--screenshot', shot]
        r = subprocess.run(cmd, capture_output=True, text=True, env=env, timeout=300)
        lines = (r.stdout + r.stderr).strip().splitlines()
        missing = [l for l in lines if 'no such control drawn' in l]
        check(name + ': every control the script names was drawn', not missing, missing)
        rects = {}
        for l in lines:
            m = re.match(r'control (\S+) at (-?\d+),(-?\d+) (-?\d+),(-?\d+)$', l)
            if m: rects[m.group(1)] = tuple(int(v) for v in m.groups()[1:])
        return shot, lines, rects

    def runs():
        out, n = [], 0
        while os.path.exists('%s.%d.json' % (log, n)):
            with open('%s.%d.json' % (log, n)) as fh:
                out.append(json.load(fh))
            n += 1
        return out

    # Plain scene view, for the pixel comparison.
    plain, lines, _ = run('plain', [], PLAY)
    regions = next((int(m.group(1)) for m in (re.match(r'nav: regions (\d+) ', l) for l in lines) if m), None)

    # The map run, then a plain Play.
    mapped, lines, rects = run('map', MENU + ['--wait', '30', '--wait-stop', '--wait', '30'] +
                               ['--key', 'f5', '--wait', '30', '--wait-stop', '--wait', '20'], PLAY)
    perf = [l for l in lines if l.startswith('perfmap: ')]
    print('\n'.join(perf))
    walk = next((re.match(r'perfmap: walk points (\d+) regions (\d+) step (\S+) yaws (\d+)$', l) for l in perf
                 if l.startswith('perfmap: walk')), None)
    check('the map run sampled the nav regions', walk is not None and 0 < int(walk.group(1)) <= 64, perf)
    if walk is None:
        return
    points, yaws = int(walk.group(1)), int(walk.group(4))
    check('one region set per nav region', regions is None or int(walk.group(2)) == regions, (walk.group(0), regions))
    started = runs()
    check('the map run and the plain Play both started pcsx-redux', len(started) == 2, len(started))
    if len(started) < 1:
        return
    check('the map run boots the profiler build', started[0]['engine'] == 'psxsplash-profiler.ps-exe', started[0]['engine'])
    check('and says so', 'play: boots psxsplash-profiler.ps-exe' in lines, [l for l in lines if l.startswith('play: boots')])
    pos = bytes.fromhex(started[0]['pos'] or '')
    ok = len(pos) >= 16 and pos[:4] == b'PMAP'
    check('Play wrote perfmap.pos for the engine', ok, pos[:16])
    if ok:
        ver, count, nyaw, settle, sample, pad = struct.unpack_from('<6H', pos, 4)
        check('version 1, the walked points and yaws, settle and sample frames',
              (ver, count, nyaw, pad) == (1, points, yaws, 0) and settle >= 1 and 1 <= sample <= 1024 and len(pos) == 16 + 12 * count,
              (ver, count, nyaw, settle, sample, pad, len(pos)))
        xs = [struct.unpack_from('<i', pos, 16 + 12 * i)[0] for i in range(count)]
        lo, hi = min(xs), max(xs)
        renders = sorted(8000 + (40000 * (x - lo) // max(1, hi - lo)) + 500 * k for x in xs for k in range(nyaw))
        m = len(renders) // 2
        median = renders[m] if len(renders) % 2 else (renders[m - 1] + renders[m]) // 2
        want = 'perfmap: done poses %d min %d median %d max %d' % (len(renders), renders[0], median, renders[-1])
        check('the map reads render, not total', want in perf, (want, perf))
    painted = [l for l in perf if l.startswith('perfmap: painted')]
    check('every region and point is painted once the walk is done',
          painted and painted[-1] == 'perfmap: painted regions %d points %d poses %d' % (int(walk.group(2)), points, points * yaws),
          painted[-3:])
    check('the legend is drawn', 'perfmap.legend' in rects, sorted(k for k in rects if 'perf' in k))
    if len(started) > 1:
        check('a plain Play after the map finds no perfmap.pos', started[1]['pos'] is None and started[1]['engine'] == 'psxsplash.ps-exe',
              started[1])
    view = rects.get('vp.view')
    if view:
        a, b = png_rgb(plain), png_rgb(mapped)
        w, h, ra = a
        _, _, rb = b
        n = sum(1 for y in range(max(0, view[1]), min(h, view[3])) if ra[y] != rb[y]
                for x in range(max(0, view[0]), min(w, view[2])) if ra[y][3 * x:3 * x + 3] != rb[y][3 * x:3 * x + 3])
        print('scene view pixels changed by the map:', n)
        check('the map changes the Scene view', n > 5000, n)

    # Without psxsplash-profiler beside the engine the map does not run.
    os.remove(os.path.join(engines, 'psxsplash-profiler.ps-exe'))
    before = len(runs())
    _, lines, _ = run('noengine', MENU + ['--wait', '30', '--wait-play', '--wait', '10'], PLAY)
    check('no profiler build: the map says so', 'perfmap: no engine psxsplash-profiler.ps-exe' in lines,
          [l for l in lines if l.startswith('perfmap: ') or l.startswith('play: ')])
    check('and pcsx-redux is not started', len(runs()) == before, len(runs()) - before)
