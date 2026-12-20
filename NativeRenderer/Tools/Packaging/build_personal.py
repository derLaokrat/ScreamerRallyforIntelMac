#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Build a private, self-contained app from a local build and a verified import.

The output contains original game data. Never publish or submit it for
notarization. Use the unstapled candidate directory from build_public.py.
"""
import argparse
import json
from pathlib import Path
import plistlib
import shutil
import subprocess
import sys
import tempfile

from build_public import (GAMES, ROOT, clone, compile_launcher, developer_identity,
                          run, sign, write_json, write_plist)
from notarize_public import signature
from verify_public import verify_public

sys.path.insert(0, str(ROOT / 'Importer'))
import import_game


def copy_content(game, content, resources):
    """Copy only immutable game resources and verify both sides of the copy."""
    files = import_game.check_tree(content)
    manifest = import_game.validate(game, content, deep=True)
    import_game.preflight(game, content / 'game')
    entries = {'game', 'SelectionBackground.png', 'manifest.json'}
    if game == 'screamer':
        entries.add('S1Scenes')
    recorded = set(manifest['files'])
    if any(Path(name).parts[0] not in entries - {'manifest.json'} for name in recorded):
        raise ValueError('Unexpected file in game manifest')
    actual = {path.relative_to(content).as_posix() for path in files}
    if actual != recorded | {'manifest.json'}:
        raise ValueError('Unrecorded files in imported game data')
    for name in sorted(entries):
        src, dst = content / name, resources / name
        if dst.exists() or dst.is_symlink():
            raise ValueError('Refusing to replace an existing resource: ' + name)
        if src.is_dir():
            shutil.copytree(src, dst, copy_function=shutil.copyfile)
        else:
            shutil.copyfile(src, dst)
    import_game.validate(game, resources, deep=True)


def set_metadata(app, icon, version, build):
    path = app / 'Contents/Info.plist'
    info = plistlib.loads(path.read_bytes())
    info.update(CFBundleShortVersionString=version, CFBundleVersion=str(build))
    if icon:
        target = app / 'Contents/Resources/GameIcon.icns'
        shutil.copyfile(icon, target)
        info['CFBundleIconFile'] = target.name
    write_plist(path, info)


def build_personal(args):
    artwork = getattr(args, 'rally_car_artwork', None)
    terrain = getattr(args, 'rally_track_artwork', None)
    if (artwork or terrain) and args.game != 'screamerrally':
        raise ValueError('Rally artwork requires Screamer Rally')
    title, identifier = GAMES[args.game]
    source = args.build.resolve(strict=True) / (title + '.app')
    output = args.output.resolve()
    app = output / source.name
    content = args.content.resolve(strict=True)
    if (app.exists() or app.is_symlink() or output.is_relative_to(content)
            or output.is_relative_to(source)):
        raise ValueError('Use a fresh output path separate from the source and game files')
    if source.is_symlink() or (source / 'Contents/CodeResources').exists():
        raise ValueError('Use a local unstapled candidate, not a release or installed app')
    if args.icon and args.icon.read_bytes()[:4] != b'icns':
        raise ValueError('Expected an .icns app icon')
    if args.build_number < 1:
        raise ValueError('The build number must be positive')
    if verify_public(source)['game'] != args.game:
        raise ValueError('Unexpected game in candidate')
    info = plistlib.loads((source / 'Contents/Info.plist').read_bytes())
    if info['CFBundleIdentifier'] != identifier:
        raise ValueError('Unexpected bundle identifier')
    run('/usr/bin/codesign', '--verify', '--strict', '--deep', source)
    identity = developer_identity(args.developer_id) if args.developer_id else '-'
    team = signature(source) if identity != '-' else None
    output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output, prefix='.personal-') as temp:
        staged = Path(temp) / app.name
        clone(source, staged)
        contents = staged / 'Contents'
        resources = contents / 'Resources'
        copy_content(args.game, content, resources)
        if artwork or terrain:
            sys.path.insert(0, str(ROOT / 'Tools/RallyTextures'))
        if terrain:
            from track_pack import compile_tracks
            pack = resources / 'RallyTracksHD'
            if pack.exists():
                # Only override the two ground maps in the new staging copy.
                custom = Path(temp) / 'custom'
                compile_tracks(terrain, custom)
                for name in ('gravel.png', 'verge.png'):
                    (custom / name).replace(pack / name)
            else:
                compile_tracks(terrain, pack)
        if artwork:
            from compile_pack import compile_pack
            compile_pack(resources / 'game/SR', artwork, resources / 'RallyCarsHD')
        profile = resources / 'SelectionConfig.json'
        settings = json.loads(profile.read_text())
        settings.update(requires_import=False, bundled_content=True)
        write_json(profile, settings)
        helper = contents / 'Helpers/Game Selection.app'
        classic = resources / 'Classic/Game.app'
        launcher = contents / 'MacOS/GameLauncher'
        compile_launcher(ROOT / 'Launcher/Launcher.m', launcher)
        shutil.copyfile(launcher, helper / 'Contents/MacOS/GameSelection')
        for bundle in (helper, classic, staged):
            set_metadata(bundle, args.icon, args.version, args.build_number)
            sign(bundle, identity)
            if team:
                signature(bundle, team)
        run('/usr/bin/codesign', '--verify', '--strict', '--deep', staged)
        for mode in ('classic', 'upgraded'):
            plan = json.loads(subprocess.check_output([
                launcher, '--dry-run', '--' + mode, '--support-directory', Path(temp) / 'empty'
            ], timeout=60))
            if (plan.get('import_required') is not False or plan['settings']['mode'] != mode
                    or Path(plan['content_root']) != resources):
                raise ValueError('Private launch check failed for ' + mode)
        staged.rename(app)
    print('Private game bundle created at', app)


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--game', required=True, choices=GAMES)
    p.add_argument('--build', type=Path, required=True, help='Local build_public.py output directory')
    p.add_argument('--content', type=Path, required=True, help='Verified private Content directory')
    p.add_argument('--icon', type=Path)
    p.add_argument('--rally-track-artwork', type=Path, help='Local Rally artwork kit for road and verge detail')
    p.add_argument('--rally-car-artwork', type=Path, help='Local Rally artwork kit for optional HD cars')
    p.add_argument('--output', type=Path, required=True)
    p.add_argument('--version', required=True)
    p.add_argument('--build-number', type=int, required=True)
    p.add_argument('--developer-id', nargs='?', const='auto', metavar='FINGERPRINT')
    build_personal(p.parse_args())


if __name__ == '__main__':
    main()
