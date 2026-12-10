"""pytest harness for the scripts under tests/.

  python -m pytest tests/cli --cli build/cli/splashpack-cli -v

--cli      the splashpack-cli binary the tests under tests/cli drive
--editor   the splashedit binary the tests under tests/gui drive (they skip without it)
--emulator-tests  the emulator_tests binary, the stand-in pcsx-redux some GUI tests start
--keep     where a GUI test may leave its screenshots (the old scripts' optional last argument)
"""
import os
import shutil
import sys

import pytest

HERE = os.path.dirname(os.path.abspath(__file__))
# Sibling modules some checks import (splashdiff, skinimport/make_rig).
for p in (HERE, os.path.join(HERE, 'skinimport')):
    if p not in sys.path:
        sys.path.insert(0, p)

from support import COURTYARD  # noqa: E402
from support.softcheck import SoftChecks  # noqa: E402

_STASH = pytest.StashKey[SoftChecks]()


def pytest_addoption(parser):
    parser.addoption('--cli', default=None, help='path to the splashpack-cli binary')
    parser.addoption('--editor', default=None, help='path to the splashedit binary')
    parser.addoption('--emulator-tests', default=None, help='path to the emulator_tests binary (the stand-in pcsx-redux)')
    parser.addoption('--keep', default=None, help='GUI tests: keep screenshots here')
    parser.addoption('--templates', default=None, help='test_sample only: the templates folder to check (default: templates/)')
    parser.addoption('--allow-missing-samples', action='store_true', help='test_sample only: skip samples that are not fetched')
    parser.addoption('--boot', nargs=3, default=None, metavar=('REDUX', 'ENGINE', 'PNG'),
                     help='test_player only: also boot the player with a real pcsx-redux and engine')


@pytest.fixture(scope='session')
def cli(request):
    path = request.config.getoption('--cli')
    if not path:
        pytest.fail('--cli <path to splashpack-cli> is required')
    return os.path.abspath(path)


@pytest.fixture(scope='session')
def editor(request):
    path = request.config.getoption('--editor')
    if not path:
        pytest.skip('--editor <path to splashedit> not given')
    return os.path.abspath(path)


@pytest.fixture(scope='session')
def emulator_tests(request):
    path = request.config.getoption('--emulator-tests')
    if not path:
        pytest.skip('--emulator-tests <path to emulator_tests> not given')
    return os.path.abspath(path)


@pytest.fixture
def keep(request):
    return request.config.getoption('--keep')


@pytest.fixture
def templates(request):
    return request.config.getoption('--templates')


@pytest.fixture
def allow_missing(request):
    return request.config.getoption('--allow-missing-samples')


@pytest.fixture
def boot(request):
    return request.config.getoption('--boot')


@pytest.fixture
def check(request):
    """check(name, ok, detail=''): a soft assert, reported when the test ends."""
    c = SoftChecks()
    request.node.stash[_STASH] = c
    return c


@pytest.fixture
def courtyard_copy(tmp_path):
    """courtyard_copy(dest=None): a fresh copy of examples/courtyard, returns its path."""
    def copy(dest=None):
        dest = str(dest) if dest else str(tmp_path / 'courtyard')
        shutil.copytree(COURTYARD, dest)
        return dest
    return copy


@pytest.hookimpl(wrapper=True)
def pytest_runtest_call(item):
    c = item.stash.get(_STASH, None)
    try:
        outcome = yield
    except pytest.skip.Exception:
        # A check that failed before the skip still fails the test.
        if c is not None and c.failed:
            pytest.fail(c.report(), pytrace=False)
        raise
    if c is not None and c.failed:
        pytest.fail(c.report(), pytrace=False)
    return outcome


def pytest_terminal_summary(terminalreporter):
    terminalreporter.write_line('named checks: %d run, %d failed' % (SoftChecks.total, SoftChecks.total_failed))
