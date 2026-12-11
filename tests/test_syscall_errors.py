"""Pin public error numbers and check translation against a different libc ABI."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
EXPECTED = {
    'EPERM': 1, 'ENOENT': 2, 'ESRCH': 3, 'EINTR': 4, 'EIO': 5,
    'ENOEXEC': 8, 'EBADF': 9, 'ECHILD': 10, 'EAGAIN': 11, 'ENOMEM': 12,
    'EACCES': 13, 'EFAULT': 14, 'EBUSY': 16, 'EEXIST': 17, 'ENODEV': 19,
    'ENOTDIR': 20, 'EISDIR': 21, 'EINVAL': 22, 'EMFILE': 24, 'ENOTTY': 25,
    'ENOSPC': 28, 'ESPIPE': 29, 'EROFS': 30, 'EPIPE': 32, 'ERANGE': 34,
    'ENAMETOOLONG': 36, 'ENOSYS': 38, 'ENOTEMPTY': 39, 'EOVERFLOW': 75,
    'ENOTSUP': 95, 'ETIMEDOUT': 110,
}


class ErrorTests(unittest.TestCase):
    def test_wire_values_and_libc_translation(self):
        with tempfile.TemporaryDirectory(prefix='neutrino-errors-host-') as temporary:
            work = Path(temporary)
            # Give every errno a deliberately different value to catch direct
            # numeric assignment as well as omitted switch cases.
            (work / 'errno.h').write_text(''.join(
                f'#define {name} {1000 + index}\n'
                for index, name in enumerate(EXPECTED)))
            source = '#include "neutrino_errno.h"\nint main(void) {\n'
            for name, value in EXPECTED.items():
                source += (f'if (NEUTRINO_{name} != {value}) return 1;\n'
                           f'if (neutrino_errno(-{value}) != {name}) return 2;\n')
            source += ('if (NEUTRINO_EWOULDBLOCK != NEUTRINO_EAGAIN) return 3;\n'
                       'if (neutrino_errno(-9999) != EIO) return 4;\nreturn 0; }\n')
            for compiler, suffix in [('cc', 'c'), ('c++', 'cpp')]:
                with self.subTest(language=suffix):
                    path = work / ('test.' + suffix)
                    path.write_text(source)
                    program = work / ('check-' + suffix)
                    subprocess.run([compiler, '-Wall', '-Wextra', '-Werror',
                        '-I' + str(work), '-I' + str(ROOT / 'shared/include'),
                        '-I' + str(ROOT / 'userspace/newlib-port'), str(path),
                        '-o', str(program)], check=True)
                    subprocess.run([str(program)], check=True)

    def test_published_header_copies(self):
        packages = ROOT.parent / 'neutrino-packages'
        if not packages.is_dir():
            self.skipTest('sibling package tree unavailable')
        expected = (ROOT / 'shared/include/neutrino/error.h').read_bytes()
        wrappers = list(packages.glob('*/include/syscall.hpp'))
        wrappers.append(packages / 'userspace-support/crt/syscall.hpp')
        for wrapper in wrappers:
            with self.subTest(wrapper=str(wrapper)):
                self.assertEqual((wrapper.parent / 'neutrino/error.h').read_bytes(), expected)
                self.assertNotIn('return -1;', wrapper.read_text())


if __name__ == '__main__':
    unittest.main()
