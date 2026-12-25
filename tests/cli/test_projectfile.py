# splashpack-cli project-file: the courtyard with a scenes.list, disc.json,
# vram.json and player.json gets one courtyard.psxsplashproj in their place;
# export and disc then read their settings from it, and stop with its name
# when it cannot be read. A second run, a settings file that is not JSON and a
# folder that is not there are refused and change nothing.
import json, os, shutil, struct, subprocess
from support import COURTYARD
from support.projects import project_file


def test_projectfile(cli, check, tmp_path):
    def run(*args):
        r = subprocess.run([cli] + [str(a) for a in args], capture_output=True, text=True)
        return r.returncode, r.stdout, r.stderr

    proj = tmp_path / 'courtyard'
    shutil.copytree(COURTYARD, proj)
    old = {'scenes.list': 'courtyard.scene\n',
           'disc.json': json.dumps({'volume': 'FROMFILE', 'licence': 'none'}),
           'vram.json': json.dumps({'prohibited': [{'x': 320, 'y': 0, 'w': 704, 'h': 200}]}),
           'player.json': json.dumps({'exe': 'yard'})}
    for name, text in old.items():
        (proj / name).write_text(text)
    vram = lambda name: (tmp_path / (name + '.vram')).read_bytes()
    export = lambda name: run('export', proj / 'courtyard.scene', '-o', tmp_path / (name + '.splashpack'))
    rc, _, err = export('before')
    check('the older files export', rc == 0, err)

    rc, out, err = run('project-file', proj)
    check('it makes the file and names it', rc == 0 and out.strip() == str(proj / 'courtyard.psxsplashproj'), (rc, out, err))
    j = project_file(proj)
    check('it holds what the four files held', j == {
        'format': 'splashedit-ng/project', 'version': 1, 'scenes': ['courtyard.scene'],
        'disc': json.loads(old['disc.json']), 'vram': json.loads(old['vram.json']), 'player': json.loads(old['player.json'])}, j)
    check('the four files are gone', not set(old) & set(os.listdir(proj)), sorted(os.listdir(proj)))
    rc, _, err = export('after')
    check('the export packs around the same prohibited areas', rc == 0 and vram('before') == vram('after'), err)

    # Named from inside the project's folder, with no folder in the scene's path.
    r = subprocess.run([cli, 'export', 'courtyard.scene', '-o', str(tmp_path / 'inside.splashpack')], cwd=proj, capture_output=True, text=True)
    check('a bare scene name finds the project it is in', r.returncode == 0 and vram('inside') == vram('before'), r.stderr)

    # The disc takes its volume from it.
    exe = bytearray(4096)
    exe[:8] = b'PS-X EXE'
    struct.pack_into('<I', exe, 0x1C, 2048)
    (tmp_path / 'cd.ps-exe').write_bytes(exe)
    rc, _, err = run('disc', proj / 'courtyard.scene', '--project', proj, '--engine', tmp_path / 'cd.ps-exe', '-o', tmp_path / 'd.bin')
    raw = (tmp_path / 'd.bin').read_bytes() if rc == 0 else b''
    check('the disc has its volume name', raw[16 * 2352 + 64:16 * 2352 + 96] == b'FROMFILE'.ljust(32), (rc, err))

    rc, _, err = run('project-file', proj)
    check('a second run is refused', rc == 1 and 'already' in err and project_file(proj) == j, (rc, err))
    file = proj / 'courtyard.psxsplashproj'
    file.write_text('<<<<<<< ours\n')
    rc, _, err = export('broken')
    check('a project file that cannot be read stops the export and is named', rc == 1 and 'courtyard.psxsplashproj' in err and
          not (tmp_path / 'broken.splashpack').exists(), (rc, err))

    file.unlink()
    (proj / 'disc.json').write_text('{')
    (proj / 'scenes.list').write_text(old['scenes.list'])
    rc, _, err = run('project-file', proj)
    check('a settings file that is not JSON is refused, all left as they were',
          rc == 1 and 'disc.json' in err and (proj / 'scenes.list').exists() and not file.exists(), (rc, err))
    rc, _, err = run('project-file', tmp_path / 'nowhere')
    check('a folder that is not there is refused', rc == 1 and 'nowhere' in err and not (tmp_path / 'nowhere').exists(), (rc, err))
