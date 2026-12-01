"""Compile and run host tests of shared timekeeping and the PL031 provider."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]


class TimekeepingTests(unittest.TestCase):
    def check_program(self, sources):
        with tempfile.TemporaryDirectory(prefix='neutrino-time-') as directory:
            program = Path(directory) / 'check'
            compiler = shlex.split(os.environ.get('HOST_CXX', 'c++'))
            subprocess.run([*compiler, '-std=c++20', '-I' + str(ROOT / 'src'),
                            '-I' + str(ROOT / 'shared/include'),
                            *[str(ROOT / source) for source in sources], '-o', str(program)], check=True)
            subprocess.run([str(program)], check=True)

    def test_core_clock(self):
        self.check_program(['tests/timekeeping.cpp', 'src/kernel/time.cpp'])

    def test_pl031_validation(self):
        self.check_program(['tests/aarch64/pl031.cpp', 'src/arch/aarch64/platform/wall_clock.cpp'])


if __name__ == '__main__':
    unittest.main()
