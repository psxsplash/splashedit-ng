# The Disc section's "Songs (XM)" list, driven through the GUI on copies of the courtyard. Each step adds or
# removes a song and checks the scripted lines the editor prints ("disc songs: <n> songs", "disc songs: <path>
# <voices and sound RAM, or !why not>") and disc.json on disk after the step.
import json, os, re, shutil, tempfile
from support import TESTS as here
from support.editor import launch
from support.script import click


def test_discsonglist(editor, keep, check):
    example = os.path.join(here, '..', 'examples', 'courtyard')
    tune = os.path.join(here, 'audio', 'tune.xm')
    env = dict(os.environ, SPLASHEDIT_REDUX='/nonexistent/pcsx-redux', SPLASHEDIT_PSXSPLASH='/nonexistent/psxsplash')
    folds = ['--click', '@inspector.tab/Project settings', '--wait', '3', '--click', '@s_vram', '--wait', '5']

    def run(args, songs=None, keep_shot=False, bar=False):
        project = os.path.join(tempfile.mkdtemp(), 'courtyard')
        shutil.copytree(example, project)
        for name in ('tune.xm', 'other.xm', 'averylongname.xm'):
            shutil.copyfile(tune, os.path.join(project, name))
        open(os.path.join(project, 'junk.xm'), 'wb').write(b'not a song' * 40)
        path = os.path.join(project, 'disc.json')
        if songs:
            json.dump({'volume': '', 'licence': '', 'songs': songs}, open(path, 'w'))
        shot = os.path.join(project, 'shot.png')
        r = launch([editor, '--size', '1600x1300', '--project', project, '--wait', '5'] + folds + args +
                   ['--wait', '5', '--screenshot', shot], env=env, timeout=180)
        lines = (r.stdout + r.stderr).strip().splitlines()
        missing = [l for l in lines if 'no such control drawn' in l]
        check('every control the script names was drawn', not missing, missing)
        if keep_shot and keep and os.path.exists(shot):
            shutil.copyfile(shot, keep)
        data = json.load(open(path)) if os.path.exists(path) else {}
        return [l for l in lines if l.startswith('statusbar: ' if bar else 'disc songs:')], data

    lines, data = run(click('disc.addsong') + click('disc.addsong/tune.xm'))
    check('adding a song writes it to disc.json', data.get('songs') == ['tune.xm'], data)
    check('a song shows its voices and sound RAM', 'disc songs: tune.xm 2 voices  1 KB sound' in lines, lines)

    lines, data = run(click('disc.song0.remove'), ['tune.xm', 'other.xm'])
    check('the remove button drops the song', data.get('songs') == ['other.xm'], data)

    lines, data = run([], ['tune.xm', 'gone.xm', 'junk.xm', 'averylongname.xm'], keep_shot=True)
    check('a file that is gone says so', 'disc songs: gone.xm !missing' in lines, lines)
    check('a file that is no song says why', 'disc songs: junk.xm !junk.xm is not an XM file.' in lines, lines)
    check('a name the disc cannot hold says so', 'disc songs: averylongname.xm !name too long' in lines, lines)

    # The meters count the song under the largest reverb area, a second or so after the project opens,
    # against the same project without one.
    def meters(songs):
        out, _ = run(['--wait-export', '--wait', '150'], songs, bar=True)
        return [[l for l in out if l.startswith(p)] for p in ('statusbar: spu ', 'statusbar: ram parts ')]

    (spu0, parts0), (spu, parts) = meters(None), meters(['tune.xm'])
    spu0, spu = ([l for l in s if '/' in l] for s in (spu0, spu))
    used = lambda l: int(l.split()[2].split('/')[0])
    size = lambda l: int(dict(p.rsplit('=', 1) for p in re.findall(r'[A-Z][^=]*=\d+', l))['Song'])
    check('the SPU RAM meter takes the song in', spu0 and spu and 0x18040 < used(spu[-1]) - used(spu0[-1]) <= 0x18040 + 1024, (spu0[-1:], spu[-1:]))
    check('the RAM meter takes its patterns in', parts0 and parts and size(parts0[-1]) == 0 and size(parts[-1]) > 64, (parts0[-1:], parts[-1:]))
