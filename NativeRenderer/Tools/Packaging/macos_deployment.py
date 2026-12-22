# SPDX-License-Identifier: GPL-3.0-only
"""Derive the deployment target from the complete bundled runtime."""
import os
import re
import subprocess

# SCREAMER_ARCH=x86_64 builds for Intel Macs, which macOS 27 no longer supports.
ARCH = os.environ.get('SCREAMER_ARCH', 'arm64')
MACOS_FLOOR = {"arm64": "27.2", "x86_64": "12.0"}[ARCH]


def minimum_macos(app):
    """Apply the product minimum without understating any bundled dependency."""
    magic = {bytes.fromhex(h) for h in ('cffaedfe', 'cefaedfe', 'feedfacf', 'feedface',
                                     'cafebabe', 'bebafeca', 'cafebabf', 'bfbafeca')}
    requirements = []
    for path in sorted(app.rglob('*')):
        if path.is_symlink() or not path.is_file():
            continue
        with path.open('rb') as handle:
            if handle.read(4) not in magic:
                continue
        result = subprocess.run(['otool', '-arch', ARCH, '-l', str(path)],
                                check=True, capture_output=True, text=True)
        versions = re.findall(r'^\s*minos\s+([\d.]+)', result.stdout, re.M)
        if not versions:
            for block in result.stdout.split('Load command '):
                if 'LC_VERSION_MIN_MACOSX' in block:
                    versions += re.findall(r'^\s*version\s+([\d.]+)', block, re.M)
        if not versions:
            raise ValueError('No macOS deployment target in private Mach-O: ' + str(path.relative_to(app)))
        minimum = max(versions, key=lambda version: tuple(map(int, version.split('.'))))
        requirements.append({'path': str(path.relative_to(app)), 'minimum_macos': minimum})
    if not requirements:
        raise ValueError('No native code in public bundle')
    versions = [MACOS_FLOOR] + [r['minimum_macos'] for r in requirements]
    minimum = max(versions, key=lambda version: tuple(map(int, version.split('.'))))
    return {'minimum_macos': minimum, 'binaries': requirements}
