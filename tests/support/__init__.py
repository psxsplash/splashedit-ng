"""Shared helpers for the pytest suites under tests/.

Everything here is plain Python with no third-party imports, so the checks
run the same on every OS the workflow uses.
"""
import os

TESTS = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
REPO = os.path.dirname(TESTS)
COURTYARD = os.path.join(REPO, 'examples', 'courtyard')
