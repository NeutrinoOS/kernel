"""Persist a package's cross-toolchain environment for CMake/configure builds."""
import argparse
from pathlib import Path
import shlex

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('output', type=Path)
parser.add_argument('--arch', required=True, choices=('x86_64', 'aarch64'))
parser.add_argument('--sysroot', required=True)
parser.add_argument('--target', required=True)
parser.add_argument('--compiler', required=True)
args = parser.parse_args()
wrapper = Path(__file__).resolve().with_name('neutrino-cc')
settings = {'ARCH': args.arch, 'NEUTRINO_SYSROOT': args.sysroot,
            'NEUTRINO_TARGET': args.target, 'NEUTRINO_CROSS_CC': args.compiler}
content = '#!/bin/sh\nexec env ' + ' '.join(
    shlex.quote(f'{key}={value}') for key, value in settings.items())
content += ' ' + shlex.quote(str(wrapper)) + ' "$@"\n'
args.output.parent.mkdir(parents=True, exist_ok=True)
if not args.output.exists() or args.output.read_text() != content:
    args.output.write_text(content)
args.output.chmod(0o755)
