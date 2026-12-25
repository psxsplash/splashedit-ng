"""Running build/splashedit with the scripted flags the GUI checks use.

The editor takes its script on the command line: --size, --project, then any
of --click/--key/--wait/--select/--screenshot ... in order, and exits when the
script ends. Run it under a display (xvfb-run -a) with LIBGL_ALWAYS_SOFTWARE=1.
"""
import os
import subprocess
import tempfile

SIZE = '1600x960'
# First on PATH: an xdg-open that does nothing, so a reveal or link the editor
# opens starts no browser or file manager over the window under test.
NO_OPEN_BIN = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'bin')
PATH = NO_OPEN_BIN + os.pathsep + os.environ.get('PATH', '')
# Keeps the editor from starting a real emulator or picking up a real engine build.
ENV = dict(os.environ, PATH=PATH, SPLASHEDIT_REDUX='/nonexistent/pcsx-redux', SPLASHEDIT_PSXSPLASH='/nonexistent/psxsplash.ps-exe')


class EditorRun(subprocess.CompletedProcess):
    """A finished editor run: returncode, stdout, stderr, and out = both, stripped."""

    @property
    def out(self):
        return (self.stdout + self.stderr).strip()


def launch(cmd, env=None, timeout=120):
    """Runs a full command line (the editor first) and captures its output as text."""
    r = subprocess.run(cmd, capture_output=True, text=True, env=ENV if env is None else env, timeout=timeout)
    return EditorRun(r.args, r.returncode, r.stdout, r.stderr)


def dock_height(px):
    """The flags that start the editor with its bottom dock `px` high (play settings of their own).

    For checks that find things in the dock by position."""
    cfg = os.path.join(tempfile.mkdtemp(), 'play.cfg')
    with open(cfg, 'w') as fh:
        fh.write('dock_height=%d\n' % px)
    return ['--play-settings', cfg]


def run_editor(editor, project, *flags, size=SIZE, env=None, timeout=120, screenshot=None):
    """editor --size S --project P <flags> [--screenshot PNG]; returns an EditorRun."""
    cmd = [editor, '--size', size, '--project', project] + [str(f) for f in flags]
    if screenshot:
        cmd += ['--screenshot', screenshot]
    return launch(cmd, env=env, timeout=timeout)
