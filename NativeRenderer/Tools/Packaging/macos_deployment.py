# SPDX-License-Identifier: GPL-3.0-only
"""Derive the deployment target from the complete bundled ARM64 runtime."""
import re
import subprocess

MACOS_FLOOR = "27.2"


def minimum_macos(app):
    """Apply the product minimum without understating any ARM64 dependency."""
    magic = {bytes.fromhex(h) for h in ('cffaedfe', 'cefaedfe', 'feedfacf', 'feedface',
                                     'cafebabe', 'bebafeca', 'cafebabf', 'bfbafeca')}
    requirements = []
    for path in sorted(app.rglob('*')):
        if path.is_symlink() or not path.is_file():
            continue
        with path.open('rb') as handle:
            if handle.read(4) not in magic:
                continue
        result = subprocess.run(['otool', '-arch', 'arm64', '-l', str(path)],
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
