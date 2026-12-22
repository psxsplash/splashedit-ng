# The project file (core/project_file.hh) in the editor:
# - Project settings > Make a project file turns a copy of the courtyard into a
#   project with courtyard.psxsplashproj, and the build list then changes there;
# - a project opens by its file: named on the command line, picked in File >
#   Open, or dropped on the window;
# - in the UI tab, a scene's font is shared with the link button once the scene
#   is saved, another scene adds it with From project, and Project settings
#   lists it and stops sharing it;
# - a project file that cannot be read says so in Project settings.
import json, os, subprocess, tempfile
from support.editor import ENV, launch
from support.logs import controls
from support.projects import copy_courtyard, project_file, ui_project_dir
from support.script import click

SETTINGS = click('inspector.tab/Project settings')


def test_projectfilegui(editor, cli, check, tmp_path):
    def run(args, env=None, shot=None):
        cmd = [editor, '--size', '1600x960'] + args + ['--wait', '5', '--screenshot', shot or str(tmp_path / 'shot.png')]
        r = launch(cmd, env=dict(ENV, **(env or {})), timeout=180)
        lines = (r.stdout + r.stderr).strip().splitlines()
        missing = [l for l in lines if 'no such control drawn' in l]
        check('every control the script names was drawn', not missing, missing)
        return lines

    def make(project):
        subprocess.run([cli, 'project-file', project], check=True, capture_output=True)
        return os.path.join(project, os.path.basename(project) + '.psxsplashproj')

    # Made from the inspector; the build list goes there from then on.
    p = copy_courtyard()
    lines = run(['--project', p, '--wait', '5'] + SETTINGS + ['--scroll-to', '@project.makefile'] + click('project.makefile') +
                ['--wait', '5', '--scroll-to', '@build.add'] + click('build.add') + click('build.add/courtyard.scene'))
    check('Make a project file makes it', 'projectfile: made courtyard.psxsplashproj' in lines, [l for l in lines if l.startswith('projectfile')])
    check('the button goes once there is one', 'project.makefile' not in controls(lines))
    check('the build list is written there', project_file(p).get('scenes') == ['courtyard.scene'] and
          not os.path.exists(os.path.join(p, 'scenes.list')), (project_file(p), sorted(os.listdir(p))))

    # Opening by the file.
    other = ui_project_dir()
    file = make(other)
    lines = run([file, '--wait', '5'])
    check('a project file on the command line opens its project', 'tree.panel' in controls(lines) or any('ui' in l for l in lines), lines[-5:])
    settings = run([file, '--wait', '5'] + SETTINGS)
    check('and it is the UI project', 'project.font.0.delete' not in controls(settings) and 's_projectfonts' in controls(settings),
          sorted(controls(settings)))
    lines = run(['--project', p, '--wait', '5', '--key', 'ctrl+o', '--wait', '5'], env={'SPLASHEDIT_FILE_DIALOG': 'pick:' + file})
    check('File > Open takes a project file', 'openproject: opened ui ui.scene' in lines, [l for l in lines if l.startswith(('openproject', 'status'))])
    lines = run(['--project', p, '--wait', '5', '--drop-now', file + '@700,400', '--wait', '5'])
    check('one dropped on the window opens', 'openproject: opened ui ui.scene' in lines, [l for l in lines if l.startswith(('openproject', 'status'))])

    # A font shared from one scene, added in another, then no longer shared.
    save = ['--key', 'ctrl+s', '--wait', '5']
    run(['--project', other, '--ui', '--wait', '5'] + click('cvfont.0.share') + save, shot=str(tmp_path / 'share.png'))
    fonts = project_file(other).get('fonts')
    check('the link button shares the font once the scene is saved', [f['name'] for f in fonts or []] == ['title'] and 'shared' not in fonts[0], fonts)
    scene = os.path.join(other, 'ui.scene')
    s = json.load(open(scene, encoding='utf-8'))
    check('the scene keeps a copy, marked shared', [f.get('shared') for f in s['fonts']] == [True, None], s['fonts'])
    second = os.path.join(other, 'second.scene')
    s['fonts'] = []
    s['canvases'] = [dict(c, defaultFont=None, elements=[]) for c in s['canvases'][:1]]
    json.dump(s, open(second, 'w'))
    lines = run([second, '--ui', '--wait', '5'] + click('cvfonts.addshared') + click('cvfonts.addshared/title') + save,
                shot=str(tmp_path / 'add.png'))
    got = json.load(open(second, encoding='utf-8'))['fonts']
    check('From project adds it to another scene', got == [dict(fonts[0], shared=True)], got)
    lines = run([second, '--wait', '5'] + SETTINGS + ['--scroll-to', '@project.font.0.delete', '--shot', str(tmp_path / 'fonts.png')] +
                click('project.font.0.delete') + save, shot=str(tmp_path / 'gone.png'))
    got = json.load(open(second, encoding='utf-8'))['fonts']
    check('Project settings stops sharing it; the scene keeps its own', project_file(other).get('fonts') == [] and got == [fonts[0]],
          (project_file(other), got))

    # Not readable: said, and left alone.
    bad = os.path.join(p, 'courtyard.psxsplashproj')
    open(bad, 'w').write('<<<<<<< ours\n')
    lines = run(['--project', p, '--wait', '5'] + SETTINGS, shot=str(tmp_path / 'bad.png'))
    check('a project file that cannot be read is said in Project settings', 'project.file.error' in controls(lines), sorted(controls(lines)))
    check('and is not written over', open(bad).read() == '<<<<<<< ours\n')
