"""The check(name, ok, detail) pattern the scripts used, as a soft assert.

A converted script keeps its many named checks in order; a failed check is
recorded and printed (`ok   name` / `FAIL name: detail`, as before) and the
test fails once it returns, listing every failed check by name.
"""
import pytest


class SoftChecks:
    # Counted over the whole session, for the summary line conftest prints.
    total = 0
    total_failed = 0

    def __init__(self):
        self.checks = 0
        self.failed = []

    def __call__(self, name, ok, detail=''):
        self.checks += 1
        SoftChecks.total += 1
        if not ok:
            self.failed.append((name, detail))
            SoftChecks.total_failed += 1
        print(('ok   ' if ok else 'FAIL ') + name + ('' if ok else ': ' + str(detail)))
        return bool(ok)

    def report(self):
        lines = ['%d of %d checks failed:' % (len(self.failed), self.checks)]
        for name, detail in self.failed:
            lines.append('  FAIL ' + name + (': ' + str(detail) if detail else ''))
        return '\n'.join(lines)

    def stop(self):
        """Give up here: what follows cannot run (the script's old sys.exit(1))."""
        pytest.fail(self.report() if self.failed else 'stopped early', pytrace=False)
