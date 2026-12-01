"""Check persisted SDK target selection and prevent host-OS macro leakage."""
import os
import json
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
PORT = ROOT / 'userspace/newlib-port'


class ToolchainTests(unittest.TestCase):
    def test_launchers_keep_target_and_hide_linux_macros(self):
        for arch, compiler, machine, macro in (
                ('x86_64', 'x86_64-elf-gcc', 62, '__x86_64__'),
                ('aarch64', 'aarch64-linux-gnu-gcc', 183, '__aarch64__')):
            with self.subTest(arch=arch):
                if not shutil.which(compiler):
                    continue
                with tempfile.TemporaryDirectory(prefix='neutrino compiler ') as temporary:
                    output = Path(temporary) / 'compiler launcher'
                    sysroot = ROOT / 'userspace' / ('build' if arch == 'x86_64' else 'build-aarch64') / 'newlib-pie-sysroot'
                    subprocess.run(['python3', str(PORT / 'write-cc-launcher.py'), str(output),
                                    '--arch', arch, '--sysroot', str(sysroot),
                                    '--target', arch + '-elf', '--compiler', compiler], check=True)
                    env = os.environ.copy()
                    # Conflicting parent settings must not override the saved target.
                    env.update(ARCH='invalid', NEUTRINO_TARGET='invalid',
                               NEUTRINO_SYSROOT='/missing', NEUTRINO_CROSS_CC='invalid')
                    result = subprocess.run([str(output), '-E', '-dM', '-x', 'c', '-'],
                                            input='', env=env, text=True, capture_output=True)
                    self.assertEqual(result.returncode, 0, result.stderr)
                    self.assertIn(f'#define {macro} 1', result.stdout)
                    self.assertIn('#define __NEUTRINO__ 1', result.stdout)
                    for linux in ('__linux__', '__linux', 'linux', '__gnu_linux__'):
                        self.assertNotIn(f'#define {linux} ', result.stdout)
                    obj = Path(temporary) / 'test.o'
                    result = subprocess.run([str(output), '-x', 'c', '-c', '-', '-o', str(obj)],
                                            input='int target_test(void) { return 42; }\n', env=env,
                                            text=True, capture_output=True)
                    self.assertEqual(result.returncode, 0, result.stderr)
                    self.assertEqual(int.from_bytes(obj.read_bytes()[18:20], 'little'), machine)


    def test_newlib_hooks_and_math_link_without_linux_libraries(self):
        source = """#include <math.h>
#include <reent.h>
#include <sys/times.h>
int main(void) {
    struct _reent state = {0};
    struct tms usage;
    volatile double value = 2.0;
    return (int)sqrt(value) + (int)_times_r(&state, &usage)
           + _link_r(&state, "old", "new");
}
"""
        for arch, prefix in (('x86_64', 'x86_64-elf'), ('aarch64', 'aarch64-linux-gnu')):
            with self.subTest(arch=arch):
                if not shutil.which(prefix + '-gcc'):
                    continue
                sdk = ROOT / 'userspace' / ('build' if arch == 'x86_64' else 'build-aarch64') / 'newlib-pie-sysroot'
                if not (sdk / (arch + '-elf') / 'lib/libneutrino.a').exists():
                    continue
                with tempfile.TemporaryDirectory() as temporary:
                    binary = Path(temporary) / 'sdk-link.elf'
                    env = os.environ.copy()
                    env.update(ARCH=arch, NEUTRINO_TARGET=arch + '-elf',
                               NEUTRINO_SYSROOT=str(sdk), NEUTRINO_CROSS_CC=prefix + '-gcc')
                    result = subprocess.run([str(PORT / 'neutrino-cc'), '-x', 'c', '-', '-x', 'none',
                                             '-lm', '-o', str(binary)], input=source, env=env,
                                            text=True, capture_output=True)
                    self.assertEqual(result.returncode, 0, result.stderr)
                    dynamic = subprocess.run([prefix + '-readelf', '-d', str(binary)],
                                             text=True, capture_output=True, check=True)
                    self.assertNotIn('(NEEDED)', dynamic.stdout)


    def test_ffmpeg_configuration_selects_target_tools_and_library_paths(self):
        for arch, prefix, stage in (('x86_64', 'x86_64-elf', 'library'),
                                    ('aarch64', 'aarch64-linux-gnu', 'out-aarch64/library')):
            with self.subTest(arch=arch), tempfile.TemporaryDirectory() as temporary:
                directory = Path(temporary)
                source = directory / 'source'
                source.mkdir()
                configure = source / 'configure'
                configure.write_text("#!/usr/bin/env python3\nimport json,sys\nfrom pathlib import Path\nPath('arguments.json').write_text(json.dumps(sys.argv[1:]))\n")
                configure.chmod(0o755)
                sdk = directory / 'sdk'
                library = sdk / (arch + '-elf') / 'lib'
                library.mkdir(parents=True)
                for name in ('crt0.o', 'libneutrino.a', 'libc.a', 'libm.a'):
                    (library / name).write_bytes(b'sdk fingerprint fixture')
                bearssl = directory / 'bearssl'
                zlib = directory / 'zlib'
                bearssl.mkdir()
                zlib.mkdir()
                env = os.environ.copy()
                for key in ('MAKEFLAGS', 'MFLAGS', 'MAKEOVERRIDES'):
                    env.pop(key, None)
                env.update(ARCH=arch, NEUTRINO_TARGET=arch + '-elf', NEUTRINO_SYSROOT=str(sdk),
                           BEARSSL_ROOT=str(bearssl), ZLIB_ROOT=str(zlib))
                env.pop('BEARSSL_LIBRARY_DIR', None)
                build = directory / 'build'
                subprocess.run(['bash', str(PORT / 'configure-ffmpeg.sh'), str(source), str(build)],
                               env=env, check=True, capture_output=True, text=True)
                arguments = json.loads((build / 'arguments.json').read_text())
                self.assertIn('--arch=' + arch, arguments)
                self.assertIn('--ar=' + prefix + '-ar', arguments)
                flags = next(arg for arg in arguments if arg.startswith('--extra-ldflags='))
                self.assertIn('-L' + str(bearssl / stage), flags)
                self.assertTrue((build / '.neutrino-toolchain').is_file())


if __name__ == '__main__':
    unittest.main()
