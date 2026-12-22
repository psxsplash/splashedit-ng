# The inspector's In the game section (editor/livestate.hh) while Play runs: a
# stand-in for livestate.lua answers live.want with a moving crate, a typed
# position reaches it as live.set on that axis alone, the Active switch as a
# flag, and Copy position to the scene saves where the crate is.
# Play runs the fake pcsx-redux of test_gamedock.py.
import json, os, shutil, stat, sys, tempfile
from support import TESTS as here
from support.editor import launch
from support.logs import tagged

GAME = r'''
import os, sys, time
d = sys.argv[1]
at, flags = [2 << 12, -(1 << 12), 3 << 12], 1
emulator = os.getppid()
while os.getppid() == emulator:  # two runs share the Play directory: this one ends with its emulator
    time.sleep(0.05)
    try:
        want = open(os.path.join(d, 'live.want')).read().strip()
    except OSError:
        continue
    try:
        s = open(os.path.join(d, 'live.set')).read().strip()
        os.remove(os.path.join(d, 'live.set'))
        f = s.split(' ')
        at = [a if v == '-' else int(v) for a, v in zip(at, f[1:4])]
        flags = flags & ~int(f[4]) | int(f[4]) & int(f[5])
    except OSError:
        pass
    with open(os.path.join(d, 'live.part'), 'w') as fh:
        fh.write('for %s\nstate 1 0 17\nobject %d %d %d 4096 0 0 0 4096 0 0 0 4096 %d\nplayer 0 0 0\n' % (want, *at, flags))
    os.replace(os.path.join(d, 'live.part'), os.path.join(d, 'live.txt'))
'''


def test_ingame(editor, keep, check):
    display = os.path.join(os.path.dirname(editor), 'emulator_tests')
    work = tempfile.mkdtemp()
    project = os.path.join(work, 'project')
    shutil.copytree(os.path.join(here, '..', 'examples', 'courtyard'), project)
    scene = os.path.join(project, 'courtyard.scene')
    s = json.load(open(scene))
    s['settings']['gteScaling'] = 1.0  # one metre is one unit: round numbers below
    json.dump(s, open(scene, 'w'))
    engine = os.path.join(work, 'psxsplash.ps-exe')
    open(engine, 'wb').write(b'PS-X EXE fake')
    game = os.path.join(work, 'game.py')
    open(game, 'w').write(GAME)
    redux = os.path.join(work, 'fake-redux.sh')
    with open(redux, 'w', newline='\n') as fh:
        fh.write('#!/bin/sh\nfor a in "$@"; do [ "$last" = -portable ] && dir=$a; last=$a; done\n'
                 '"%s" -I "%s" "$dir" &\nSPLASHEDIT_FAKE_REDUX=320x240 exec "%s" "$@"\n' % (sys.executable, game, display))
    os.chmod(redux, os.stat(redux).st_mode | stat.S_IXUSR)
    env = dict(os.environ, SPLASHEDIT_REDUX=redux, SPLASHEDIT_PSXSPLASH=engine)
    settings = os.path.join(work, 'play.cfg')
    open(settings, 'w').write('console_docked=1\n')

    def run(args, shot):
        cmd = [editor, '--size', '1600x960', '--project', project, '--scene', scene, '--play-settings', settings, '--wait', '10',
               '--select', 'Crate (2)', '--key', 'f5', '--wait', '240'] + args + ['--screenshot', shot]
        r = launch(cmd, env=env, timeout=300)
        lines = (r.stdout + r.stderr).strip().splitlines()
        check('every control was drawn', not [l for l in lines if 'no such control drawn' in l], lines[-20:])
        return lines, tagged(lines, 'live:')

    lines, live = run([], (keep or os.path.join(work, 'a')) + '-live.png')
    check('the crate is where the game says', live[-1:] == ['live: Crate (2) 2.00 1.00 3.00 active'], live)

    lines, live = run(['--dblclick', '@obj.livepos.x', '--wait', '3', '--key', 'ctrl+a', '--text', '5', '--key', 'enter', '--wait', '60',
                       '--click', '@obj.liveactive', '--wait', '60', '--click', '@obj.livekeep', '--wait', '30', '--key', 'ctrl+s', '--wait', '20'],
                      os.path.join(work, 'b.png'))
    check('moved on one axis, then switched off', 'live: Crate (2) 5.00 1.00 3.00 off' in live, live)
    crate = [o for p in json.load(open(scene))['objects'] for o in p.get('children', []) if o['name'] == 'Crate (2)']
    check('its place is saved in the scene', crate and [round(v, 3) for v in crate[0]['transform']['position']] == [5, 1, 3],
          crate and crate[0]['transform'])
