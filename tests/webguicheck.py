# Build > Export for the Web... in the editor: its popup's choice between
# bundling the emulator (the default) and linking to tools.psx.dev. Bundling
# with no pcsx-redux web build set writes nothing (Export becomes Tools...);
# with a stand-in one it writes the web export where --export-web-to says,
# the status-bar notice's Show in folder link revealing its index.html.
# Linking writes the disc and the page, no emulator files, with or without a
# web build. What the pages hold is editor_tests' business (testWebExport);
# here only that the editor writes them.
# usage: python3 webguicheck.py <splashedit> [<popup.png>]   (needs a display: xvfb-run -a)
#   <popup.png>: a screenshot of the popup with Link to tools.psx.dev picked
import os, shutil, subprocess, sys, tempfile

editor = os.path.abspath(sys.argv[1])
here = os.path.dirname(os.path.abspath(__file__))
example = os.path.join(here, '..', 'examples', 'courtyard')
tmp = tempfile.mkdtemp()
fails = 0


def check(name, ok, detail=''):
    global fails
    print(('ok   ' if ok else 'FAIL ') + name + ('' if ok else ': ' + str(detail)))
    fails += not ok


engine = os.path.join(tmp, 'cd.ps-exe')
open(engine, 'wb').write(b'PS-X EXE' + bytes(2040) + b'code' * 300 + b'SCENE%d/SCENE_%d.SPK;1\0' + bytes(100))
web = os.path.join(tmp, 'redux-web')
os.makedirs(web)
for f in ('pcsx-redux.js', 'pcsx-redux.wasm', 'pcsx-redux.data', 'enable-threads.js'):
    open(os.path.join(web, f), 'wb').write(b'stand-in')

project = os.path.join(tmp, 'courtyard')
shutil.copytree(example, project)
item = '@menu.build/Export for the Web...'


def run(redux_web, out, link=False, shot=None):
    env = dict(os.environ, SPLASHEDIT_REDUX_WEB=redux_web, SPLASHEDIT_PSXSPLASH='/nonexistent/psxsplash.ps-exe',
               SPLASHEDIT_DISC_ENGINE=engine)
    pick = ['--click', '@web.mode/Link to tools.psx.dev', '--wait', '3'] if link else []
    cmd = [editor, '--size', '1600x960', '--project', project, '--export-web-to', out, '--wait', '30',
           '--click', '@menu.build', '--wait', '3', '--click', item, '--wait', '3', *pick,
           *(['--shot', shot] if shot else []), '--click', '@web.export', '--wait-play', '--wait', '5',
           '--click', '@notice.reveal', '--wait', '3', '--screenshot', os.path.join(tmp, 'shot.png')]
    r = subprocess.run(cmd, capture_output=True, text=True, env=env, timeout=120)
    return r, (r.stdout + r.stderr).strip()


off = os.path.join(tmp, 'off')
r, out = run('', off)
check('no web build: bundling builds and writes nothing', r.returncode == 0 and not os.path.exists(off) and
      'web: ' not in r.stdout and 'build report: Export for the Web' not in r.stdout, out[-300:])

dest = os.path.join(tmp, 'web-out')
r, out = run(web, dest)
page = os.path.join(dest, 'index.html')
check('with a web build it writes the export', r.returncode == 0 and os.path.isfile(page) and
      os.path.isfile(os.path.join(dest, 'game', 'courtyard.bin')) and
      os.path.isfile(os.path.join(dest, 'pcsx-redux.wasm')), out[-300:])
check('the page is titled after the project', os.path.isfile(page) and '<title>courtyard</title>' in open(page).read())
check('it says where', 'web: ' + page in r.stdout.splitlines(), out[-300:])
check('Show in folder reveals the page', 'reveal: ' + page in r.stdout.splitlines(),
      [l for l in r.stdout.splitlines() if l.startswith('reveal')])
lines = [l for l in r.stdout.splitlines() if l.startswith('build report: Export for the Web')]
check('the build report has no errors', len(lines) == 1 and 'errors 0' in lines[0], lines)

linked = os.path.join(tmp, 'link-out')
r, out = run('', linked, link=True, shot=sys.argv[2] if len(sys.argv) > 2 else None)
page = os.path.join(linked, 'index.html')
check('linking, with no web build, writes the disc and the page', r.returncode == 0 and os.path.isfile(page) and
      os.path.isfile(os.path.join(linked, 'game', 'courtyard.bin')) and
      os.path.isfile(os.path.join(linked, 'game', 'courtyard.cue')), out[-300:])
check('and no emulator files', not any(os.path.exists(os.path.join(linked, f)) for f in
                                       ('pcsx-redux.js', 'pcsx-redux.wasm', 'pcsx-redux.data', 'enable-threads.js')))
check('the page links to tools.psx.dev', os.path.isfile(page) and 'https://tools.psx.dev/redux/?cue=' in open(page).read())
check('it says where', 'web: ' + page in r.stdout.splitlines(), out[-300:])

print(f'{fails} failures')
shutil.rmtree(tmp, ignore_errors=True)
sys.exit(1 if fails else 0)
