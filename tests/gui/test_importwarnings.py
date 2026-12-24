# Import warnings: a model whose import gives several warnings lists all of
# them in the inspector's Import settings, each with its fix, and the status
# bar counts them instead of showing the first. Drops tests/skinimport/rig.gltf
# (blended skin weights and cubic-spline keys: two warnings) on the viewport of
# a copy of the courtyard example, then reads what the editor reports drawing
# and the screenshot.
import os, shutil, subprocess, tempfile
from support import TESTS as here
from support.editor import ENV, launch
from support.png import read_png_rgb as png_rgb


WARN = (0xf0, 0xa4, 0x3a)  # color::warn


def test_importwarnings(editor, keep, check):
    example = os.path.join(here, '..', 'examples', 'courtyard')
    rig = os.path.join(here, 'skinimport', 'rig.gltf')

    project = os.path.join(tempfile.mkdtemp(), 'courtyard')
    shutil.copytree(example, project)
    shot = os.path.join(project, 'shot.png')
    cmd = [editor, '--size', '1600x960', '--project', project, '--wait', '5', '--drop', rig + '@800,400', '--wait', '20',
           '--screenshot', shot]
    r = launch(cmd)
    out = (r.stdout + r.stderr).strip()
    if keep and os.path.exists(shot): shutil.copyfile(shot, keep)

    status = next((l[len('status: '):] for l in out.splitlines() if l.startswith('status: ')), '')
    listed = [l.strip()[len('import warning: '):] for l in out.splitlines() if l.strip().startswith('import warning: ')]
    check('the model imports', status.startswith('Imported rig.gltf'), out[-400:])
    check('the status bar counts the warnings and points at the inspector',
          status.endswith('. 2 import warnings, see the inspector'), status)
    check('the status bar does not show only the first warning', 'Note:' not in status, status)
    check('the inspector lists both warnings', len(listed) == 2, listed)
    check('one is the blended skin weights', any('the heaviest joint wins' in w for w in listed), listed)
    check('one is the cubic-spline keys', any('cubic-spline keys' in w for w in listed), listed)

    # The list is drawn: warning-coloured marks (a bullet per warning and the
    # heading's icon) in the inspector below the Import settings rows.
    w, h, rows = png_rgb(shot)
    marks = 0
    for y in range(590, min(h, 900)):
        row = rows[y]
        for x in range(1256, min(w, 1590)):
            px = row[x * 3:x * 3 + 3]
            marks += all(abs(px[i] - WARN[i]) <= 24 for i in range(3))
    check('warning marks are drawn in the inspector', marks >= 30, f'{marks} warning-coloured pixels')
