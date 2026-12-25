# SPDX-License-Identifier: GPL-3.0-only
"""Which macOS an app needs: the highest that anything inside it asks for."""
import re
import subprocess

ARCH, MACOS_FLOOR = 'x86_64', '12.0'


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
