# The Console panel's stack (#416) in the docked Console tab: Play first, what a
# build reported as its own entry, and terminals: + opens a command shell in
# the project's folder, a typed command prints there, the trash can removes it.
# Play runs the fake pcsx-redux of test_gamedock.py.
import os, shutil, stat, tempfile
from support import TESTS as here
from support.editor import launch
from support.logs import tagged


def test_consolestack(editor, keep, check):
    display = os.path.join(os.path.dirname(editor), 'emulator_tests')
    work = tempfile.mkdtemp()
    project = os.path.join(work, 'stackproject')
    shutil.copytree(os.path.join(here, '..', 'examples', 'courtyard'), project)
    engine = os.path.join(work, 'psxsplash.ps-exe')
    open(engine, 'wb').write(b'PS-X EXE fake')
    redux = os.path.join(work, 'fake-redux.sh')
    with open(redux, 'w', newline='\n') as fh:
        fh.write('#!/bin/sh\nSPLASHEDIT_FAKE_REDUX=320x240 exec "%s" "$@"\n' % display)
    os.chmod(redux, os.stat(redux).st_mode | stat.S_IXUSR)
    settings = os.path.join(work, 'play.cfg')
    open(settings, 'w').write('console_docked=1\n')
    env = dict(os.environ, SPLASHEDIT_REDUX=redux, SPLASHEDIT_PSXSPLASH=engine)

    def run(args, shot):
        cmd = [editor, '--size', '1600x960', '--project', project, '--scene', os.path.join(project, 'courtyard.scene'),
               '--play-settings', settings, '--wait', '10', '--click', '@tab_console', '--wait', '5'] + args + ['--screenshot', shot]
        r = launch(cmd, env=env, timeout=300)
        lines = (r.stdout + r.stderr).strip().splitlines()
        check('every control was drawn', not [l for l in lines if 'no such control drawn' in l], lines[-20:])
        return lines, tagged(lines, 'console: stack')

    lines, stack = run([], os.path.join(work, 'empty.png'))
    check('Play alone at first', stack == ['console: stack play, shows play'], stack)

    typed = ['--click', '@console.new', '--wait', '10', '--text', 'pwd', '--key', 'enter', '--wait', '60',
             '--text', 'echo one; echo two', '--key', 'enter', '--wait', '60']
    lines, stack = run(typed + ['--click', '@term1.copy', '--wait', '5'], (keep or os.path.join(work, 'term')) + '-term.png')
    check('+ opens a terminal in front', 'console: stack play term1+, shows term1' in stack, stack)
    copied = [l for l in lines if l.startswith('console: term1 copied')]
    check('its folder, two commands and their three lines are there', copied == ['console: term1 copied 6 lines'], copied or lines[-10:])

    lines, stack = run(typed + ['--click', '@console.new', '--wait', '20', '--click', '@console.play', '--wait', '5',
                                '--click', '@console.term1.trash', '--wait', '20'], os.path.join(work, 'trash.png'))
    check('the trash can removes one', stack[-1:] == ['console: stack play term2+, shows play'], stack)

    lines, stack = run(['--click', '@console.new', '--wait', '10', '--key', 'f5', '--wait', '240'],
                       (keep or os.path.join(work, 'play')) + '-play.png')
    check('Play comes to the front when it starts, and its build is an entry of its own',
          stack[-1:] and stack[-1].startswith('console: stack play+ build') and stack[-1].endswith('shows play'), stack)
