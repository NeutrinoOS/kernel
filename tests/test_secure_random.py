"""Verify that secure entropy never uses the opaque-ID fallback."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]


class SecureRandomTests(unittest.TestCase):
    def test_absent_exhausted_and_transient_sources(self):
        with tempfile.TemporaryDirectory(prefix='neutrino-entropy-') as temporary:
            executable = Path(temporary) / 'secure-random'
            compiler = shlex.split(os.environ.get('HOST_CXX', 'c++'))
            subprocess.run([*compiler, '-std=c++20', '-I' + str(ROOT / 'src'),
                            str(ROOT / 'tests/secure_random.cpp'),
                            str(ROOT / 'src/kernel/random.cpp'), '-o', str(executable)], check=True)
            subprocess.run([str(executable)], check=True)


if __name__ == '__main__':
    unittest.main()
