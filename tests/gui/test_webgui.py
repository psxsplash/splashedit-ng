# Build > Export for the Web... in the editor: off with no pcsx-redux web
# build set (its row's click does nothing), and with a stand-in one it writes
# the web export where --export-web-to says, the status-bar notice's Show in
# folder link revealing its index.html. What the page holds is editor_tests'
# business (testWebExport); here only that the editor writes one. Then
# Build > Export Web Link... with no web build set writes the link form there.
import os, shutil, subprocess, tempfile
from support import TESTS as here
from support.editor import launch


item = '@menu.build/Export for the Web...'


link_item = '@menu.build/Export Web Link...'


def test_webgui(editor, check):
    example = os.path.join(here, '..', 'examples', 'courtyard')
    tmp = tempfile.mkdtemp()

    engine = os.path.join(tmp, 'cd.ps-exe')
    open(engine, 'wb').write(b'PS-X EXE' + bytes(2040) + b'code' * 300 + b'SCENE%d/SCENE_%d.SPK;1\0' + bytes(100))
    web = os.path.join(tmp, 'redux-web')
    os.makedirs(web)
    for f in ('pcsx-redux.js', 'pcsx-redux.wasm', 'pcsx-redux.data', 'enable-threads.js'):
        open(os.path.join(web, f), 'wb').write(b'stand-in')

    project = os.path.join(tmp, 'courtyard')
    shutil.copytree(example, project)

    def run(redux_web, out, link=False):
        env = dict(os.environ, SPLASHEDIT_REDUX_WEB=redux_web, SPLASHEDIT_PSXSPLASH='/nonexistent/psxsplash.ps-exe',
                   SPLASHEDIT_DISC_ENGINE=engine)
        cmd = [editor, '--size', '1600x960', '--project', project, '--export-web-link-to' if link else '--export-web-to', out,
               '--wait', '30', '--click', '@menu.build', '--wait', '3', '--click', link_item if link else item, '--wait-play', '--wait', '5',
               '--click', '@notice.reveal', '--wait', '3', '--screenshot', os.path.join(tmp, 'shot.png')]
        r = launch(cmd, env=env)
        return r, (r.stdout + r.stderr).strip()

    off = os.path.join(tmp, 'off')
    r, out = run('', off)
    check('no web build: the item is off, nothing built or written', r.returncode == 0 and not os.path.exists(off) and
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

    # Export Web Link: no web build needed; the disc and a page sending the browser
    # to the hosted pcsx-redux, over the full export (the emulator's files go).
    r, out = run('', dest, link=True)
    text = open(page).read() if os.path.isfile(page) else ''
    check('Export Web Link writes the disc and the page', r.returncode == 0 and
          os.path.isfile(os.path.join(dest, 'game', 'courtyard.bin')) and
          os.path.isfile(os.path.join(dest, 'game', 'courtyard.cue')) and
          not os.path.exists(os.path.join(dest, 'pcsx-redux.wasm')), out[-300:])
    check('the link page redirects to the hosted pcsx-redux with the cue', '<title>courtyard</title>' in text and
          'var redux = "https://tools.psx.dev/redux/";' in text and
          'new URL("game/courtyard.cue", location.href)' in text, text[-400:])
    check('it says where', 'web: ' + page in r.stdout.splitlines(), out[-300:])
    lines = [l for l in r.stdout.splitlines() if l.startswith('build report: Export Web Link')]
    check('its build report has no errors', len(lines) == 1 and 'errors 0' in lines[0], lines)
