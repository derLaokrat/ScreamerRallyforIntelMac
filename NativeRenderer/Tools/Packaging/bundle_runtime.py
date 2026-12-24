#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Put a DOSBox and a Python into an app, with everything that both of them load.

Signs all of it. build_app.py signs the app itself afterwards.
"""

import argparse
import collections
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import uuid

from macos_deployment import ARCH

MACH_MAGICS = {bytes.fromhex(h) for h in ('cffaedfe', 'cefaedfe', 'feedfacf', 'feedface', 'cafebabe', 'bebafeca', 'cafebabf', 'bfbafeca')}
SYSTEM = ('/usr/lib/', '/System/Library/')


def command(*args):
    result = subprocess.run([str(a) for a in args], check=True, text=True, capture_output=True)
    return result.stdout


def macho(path):
    return path.is_file() and path.open('rb').read(4) in MACH_MAGICS


def copy_fresh(source, destination):
    destination.parent.mkdir(parents=True, exist_ok=True)
    temporary = destination.with_name(destination.name + '.staging-' + uuid.uuid4().hex)
    shutil.copyfile(source, temporary)
    temporary.chmod(source.stat().st_mode & 0o777)
    os.replace(temporary, destination)


def rpaths(path):
    lines = command('otool', '-arch', ARCH, '-l', path).splitlines()
    values = []
    for i, line in enumerate(lines):
        if line.strip() == 'cmd LC_RPATH':
            for following in lines[i + 1:i + 4]:
                if following.strip().startswith('path '):
                    values.append(following.strip()[5:].split(' (offset ', 1)[0])
    return values


def install_id(path):
    lines = command('otool', '-arch', ARCH, '-D', path).splitlines()
    return next((line.strip() for line in lines if line.strip() and not line.rstrip().endswith(':') and '(architecture ' not in line), None)


def dependencies(path):
    return [line.strip().split(' (', 1)[0] for line in command('otool', '-arch', ARCH, '-L', path).splitlines()
            if line[:1].isspace() and ' (compatibility version ' in line]


def expand(token, loader, executable):
    if token.startswith('@loader_path/'):
        return loader.parent / token[len('@loader_path/'):]
    if token.startswith('@executable_path/'):
        return executable.parent / token[len('@executable_path/'):]
    return Path(token)


def resolve_dependency(name, source, executable):
    if name.startswith(SYSTEM):
        return None
    candidates = []
    if name.startswith('@rpath/'):
        for search in rpaths(source) + rpaths(executable):
            candidates.append(expand(search, source, executable) / name[len('@rpath/'):])
    else:
        candidates.append(expand(name, source, executable))
    for candidate in candidates:
        if str(candidate).startswith(SYSTEM):
            return None
        if candidate.is_file():
            return candidate.resolve()
    raise RuntimeError(f'Cannot resolve {name} from {source}; searched {candidates}')


def python_layout(prefix):
    prefix = prefix.expanduser().resolve(strict=True)
    framework = prefix / 'Frameworks/Python.framework'
    if not framework.is_dir():
        raise RuntimeError('--python-prefix must contain Frameworks/Python.framework')
    versions = sorted(p for p in (framework / 'Versions').iterdir() if p.is_dir() and not p.is_symlink() and p.name.startswith('3.14'))
    if len(versions) != 1:
        raise RuntimeError('Expected one Python 3.14 framework version')
    version = versions[0]
    # Framework bin/python is a small launcher that posix_spawns Python.app.
    # Embed the actual interpreter directly so the private prefix is sufficient.
    executable = version / 'Resources/Python.app/Contents/MacOS/Python'
    library = version / 'Python'
    stdlib = version / 'lib/python3.14'
    if not all(p.exists() for p in (executable, library, stdlib / 'encodings')):
        raise RuntimeError('Incomplete framework Python layout')
    return prefix, version, executable.resolve(), library.resolve(), stdlib


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--app', required=True, type=Path)
    parser.add_argument('--engine', required=True, type=Path)
    parser.add_argument('--python-prefix', required=True, type=Path)
    args = parser.parse_args()
    if sys.platform != 'darwin':
        parser.error('This packager requires macOS install_name_tool, lipo and codesign')
    app = args.app.expanduser().resolve()
    if app.suffix != '.app':
        parser.error('--app must end in .app')
    engine = args.engine.expanduser().resolve(strict=True)
    prefix, version, python_exe, python_library, stdlib = python_layout(args.python_prefix)
    macos, resources = app / 'Contents/MacOS', app / 'Contents/Resources'
    libdir, pyroot = macos / 'lib', resources / 'Python'
    if pyroot.exists():
        raise RuntimeError('Python runtime already exists; package into a freshly staged app')
    macos.mkdir(parents=True, exist_ok=True)
    resources.mkdir(parents=True, exist_ok=True)
    libdir.mkdir(exist_ok=True)
    pyversion = pyroot / 'Python.framework/Versions/3.14'
    pyversion.mkdir(parents=True)
    # CPython's optional test suite ships sample private keys and certificates.
    # The development config also links back to the framework binary under
    # two other filenames. Copying it dereferenced leaves unsigned duplicates.
    shutil.copytree(stdlib, pyversion / 'lib/python3.14',
                    ignore=shutil.ignore_patterns('site-packages', '__pycache__', '*.pyc',
                                                  'test', 'tests', 'config-*-darwin'))
    (pyversion / 'Resources').mkdir()
    shutil.copyfile(version / 'Resources/Info.plist', pyversion / 'Resources/Info.plist')
    framework = pyroot / 'Python.framework'
    (framework / 'Versions/Current').symlink_to('3.14')
    (framework / 'Python').symlink_to('Versions/Current/Python')
    (framework / 'Resources').symlink_to('Versions/Current/Resources')
    # Keep the public PYTHONHOME contract at Resources/Python. Python's usual
    # prefix/lib/python3.14 lookup follows this entirely bundle-relative link.
    (pyroot / 'lib').symlink_to('Python.framework/Versions/Current/lib')
    # Homebrew keeps the license beside its framework, python.org inside it.
    license_file = prefix / 'LICENSE' if (prefix / 'LICENSE').is_file() else stdlib / 'LICENSE.txt'
    shutil.copyfile(license_file, pyroot / 'LICENSE')
    engine_target = macos / 'dosbox'
    python_target = pyroot / 'bin/python3.14'
    library_target = pyversion / 'Python'
    mapping = {engine: engine_target, python_exe: python_target, python_library: library_target}
    contexts = {engine: engine, python_exe: python_exe, python_library: python_exe}
    for source, destination in list(mapping.items()):
        copy_fresh(source, destination)
    # Its debug records name folders of the Mac that built it.
    command('xcrun', 'strip', '-S', engine_target)
    for target in (pyversion / 'lib/python3.14').rglob('*'):
        if target.is_file() and not target.is_symlink() and macho(target):
            source = (stdlib / target.relative_to(pyversion / 'lib/python3.14')).resolve()
            mapping[source] = target
            contexts[source] = python_exe
    pending = collections.deque(mapping)
    edges = {}
    dynamic_dependencies = []
    while pending:
        source = pending.popleft()
        identity = install_id(source)
        edges[source] = []
        # SDL2-compat dlopens SDL3 by name; it is intentionally absent from
        # LC_LOAD_DYLIB and therefore cannot be found by an otool-only closure.
        if source.name.startswith('libSDL2-') and b'@loader_path/libSDL3.dylib' in source.read_bytes():
            # Already portable engines have no LC_RPATH entries: SDL2's
            # explicit dlopen path resolves beside its loader in that case.
            adjacent = source.parent / 'libSDL3.dylib'
            sdl3 = adjacent.resolve() if adjacent.is_file() else resolve_dependency(
                '@rpath/libSDL3.dylib', source, contexts[source])
            if sdl3 not in mapping:
                mapping[sdl3] = libdir / 'libSDL3.dylib'
                contexts[sdl3] = contexts[source]
                copy_fresh(sdl3, mapping[sdl3])
                pending.append(sdl3)
            dynamic_dependencies.append({'loader': str(mapping[source].relative_to(app)),
                                         'library': str(mapping[sdl3].relative_to(app))})
        for dependency in dependencies(source):
            if dependency == identity:
                continue
            resolved = resolve_dependency(dependency, source, contexts[source])
            if resolved is None:
                continue
            if resolved not in mapping:
                name = resolved.name
                if any(p.name == name and s != resolved for s, p in mapping.items()):
                    name = resolved.stem + '-' + hashlib.sha256(str(resolved).encode()).hexdigest()[:8] + resolved.suffix
                mapping[resolved] = libdir / name
                contexts[resolved] = contexts[source]
                copy_fresh(resolved, mapping[resolved])
                pending.append(resolved)
            edges[source].append((dependency, resolved))
    for source, destination in mapping.items():
        architectures = command('lipo', '-archs', destination).split()
        if ARCH not in architectures:
            raise RuntimeError(f'No {ARCH} slice: {source}: {architectures}')
        if architectures != [ARCH]:
            temporary = destination.with_name(destination.name + '.' + ARCH)
            command('lipo', destination, '-thin', ARCH, '-output', temporary)
            temporary.chmod(destination.stat().st_mode & 0o777)
            os.replace(temporary, destination)
        if install_id(source):
            command('install_name_tool', '-id', '@rpath/' + destination.name, destination)
        for old, resolved in edges[source]:
            relative = os.path.relpath(mapping[resolved], destination.parent)
            command('install_name_tool', '-change', old, '@loader_path/' + relative, destination)
        # Every imported non-system edge is now explicit @loader_path. Do not
        # retain Homebrew's relative paths that can also escape the app bundle.
        for search in rpaths(destination):
            command('install_name_tool', '-delete_rpath', search, destination)
    signing = ['/usr/bin/codesign', '--force', '--sign', '-', '--timestamp=none']
    for destination in sorted(set(mapping.values()), key=lambda p: len(p.parts), reverse=True):
        command(*signing, destination)
        command('codesign', '--verify', '--strict', destination)
        for dependency in dependencies(destination):
            if dependency == install_id(destination) or dependency.startswith(SYSTEM):
                continue
            if not dependency.startswith('@loader_path/'):
                raise RuntimeError(f'Nonportable load command in {destination}: {dependency}')
            if not (destination.parent / dependency[len('@loader_path/'):]).resolve().is_file():
                raise RuntimeError(f'Missing bundled dependency in {destination}: {dependency}')
    command(*signing, framework)
    command('codesign', '--verify', '--deep', '--strict', framework)
    print(json.dumps({'engine': engine_target.name, 'python': python_target.name, 'files': len(mapping),
                      'loaded by name': dynamic_dependencies}))


if __name__ == '__main__':
    main()
