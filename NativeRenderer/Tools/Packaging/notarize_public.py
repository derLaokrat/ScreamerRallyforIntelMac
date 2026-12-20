#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Validate game-free Developer ID builds and optionally submit them to Apple.

Authentication is exclusively through a local notarytool Keychain profile.
No upload is made without --submit. No GitHub credentials or service are used.
"""
import argparse
import hashlib
import json
from pathlib import Path
import plistlib
import re
import subprocess
import sys
import tempfile
import uuid

from build_public import GAMES
from bundle_runtime import MACH_MAGICS
from verify_public import verify_public


def run(*args):
    subprocess.run(list(map(str, args)), check=True)


def signature(path, team=None):
    details = subprocess.run(['/usr/bin/codesign', '-dvvv', str(path)],
                             check=True, capture_output=True, text=True).stderr
    match = re.search(r'^TeamIdentifier=([A-Z0-9]{10})$', details, re.M)
    if (not match or (team and match[1] != team)
            or 'Authority=Developer ID Application:' not in details
            or not re.search(r'^Timestamp=.+', details, re.M)
            or not re.search(r'^CodeDirectory .*flags=.*\bruntime\b', details, re.M)):
        raise ValueError('Missing Developer ID, matching team, timestamp or Hardened Runtime in ' + path.name)
    return match[1]


def check_app(app, game):
    name, identifier = GAMES[game]
    if app.is_symlink() or app.name != name + '.app':
        raise ValueError('Expected a public build with its original product name')
    inventory = verify_public(app)
    info = plistlib.loads((app / 'Contents/Info.plist').read_bytes())
    if inventory['game'] != game or info['CFBundleIdentifier'] != identifier:
        raise ValueError('Public application identity does not match its game')
    run('/usr/bin/codesign', '--verify', '--strict', '--deep', app)
    team = signature(app)
    count = 0
    for path in sorted(app.rglob('*')):
        if path.is_symlink() or not path.is_file():
            continue
        with path.open('rb') as handle:
            if handle.read(4) not in MACH_MAGICS:
                continue
        signature(path, team)
        run('/usr/bin/codesign', '--verify', '--strict', path)
        count += 1
    print(f'{name} passed verification with {count} signed native files.', flush=True)
    return inventory


def notary(profile, login, *args):
    command = ['/usr/bin/xcrun', 'notarytool', *map(str, args), '--output-format', 'json',
               '--keychain-profile', profile]
    if login:
        command.extend(['--keychain', str(Path.home() / 'Library/Keychains/login.keychain-db')])
    # Never relay authentication diagnostics, history or raw Apple responses.
    result = subprocess.run(command, capture_output=True, stdin=subprocess.DEVNULL)
    if result.returncode:
        raise RuntimeError(f'Apple notarytool {args[0]} failed. Check the local profile, connection and submission status.')
    return json.loads(result.stdout)


def archive(app, target):
    run('/usr/bin/ditto', '-c', '-k', '--keepParent', '--norsrc', '--noextattr',
        '--noqtn', '--noacl', app, target)


def check_archive(path, game, expected, *, stapled=False):
    with tempfile.TemporaryDirectory(dir=path.parent) as folder:
        run('/usr/bin/ditto', '-x', '-k', path, folder)
        app = Path(folder) / (GAMES[game][0] + '.app')
        if list(Path(folder).iterdir()) != [app] or app.is_symlink() or verify_public(app) != expected:
            raise ValueError('ZIP contents differ from the checked app')
        run('/usr/bin/codesign', '--verify', '--deep', '--strict', app)
        if stapled:
            run('/usr/bin/xcrun', 'stapler', 'validate', app)
            run('/usr/sbin/spctl', '--assess', '--type', 'execute', '--verbose=2', app)


def publish(build, profile, login):
    # Only accept the source builder's known product names. Never zip a build
    # folder, an installed app, or a user-supplied path from a manifest.
    record = json.loads((build / 'public-build.json').read_bytes())
    if record.get('schema') != 'screamer-public-build/v1' or not record.get('applications'):
        raise ValueError('Expected public-build.json from build_public.py')
    checked = {}
    for entry in record['applications']:
        game = entry['game']
        if (game not in GAMES or game in checked or entry.get('original_game_data') is not False
                or entry.get('signing') != 'developer-id' or entry['app'] != GAMES[game][0] + '.app'):
            raise ValueError('Only game-free Developer ID builds can be submitted')
        app = build / entry['app']
        inventory = check_app(app, game)
        if inventory != json.loads((build / (game + '-public-manifest.json')).read_bytes()):
            raise ValueError('Public app changed since build')
        checked[game] = app, inventory

    with tempfile.TemporaryDirectory(dir=build) as folder:
        stage = Path(folder)
        for game, (app, inventory) in checked.items():
            package = stage / (game + '.zip')
            archive(app, package)
            check_archive(package, game, inventory)
        if not profile:
            print('ZIP checks passed. No upload requested.')
            return

        notary(profile, login, 'history')
        jobs = {}
        for game, (app, inventory) in checked.items():
            # Save only the submission ID and payload fingerprint so a
            # timeout can resume without uploading the same software twice.
            receipt = build / (game + '-submission.json')
            digest = hashlib.sha256(json.dumps(inventory, sort_keys=True).encode()).hexdigest()
            if receipt.exists():
                saved = json.loads(receipt.read_bytes())
                if saved['fingerprint'] != digest:
                    raise ValueError('Submission belongs to another build')
                job = str(uuid.UUID(saved['id']))
            else:
                result = notary(profile, login, 'submit', stage / (game + '.zip'), '--no-wait')
                job = str(uuid.UUID(result['id']))
                with receipt.open('x') as handle:
                    json.dump({'fingerprint': digest, 'id': job}, handle)
            print(f'{app.name} submission {job}', flush=True)
            jobs[game] = job
        for game, job in jobs.items():
            result = notary(profile, login, 'wait', job, '--timeout', '20m')
            if result.get('status') != 'Accepted':
                raise RuntimeError(f'Apple did not accept {game}. Inspect notarytool log for {job} locally.')
            print(f'Apple accepted {game}.', flush=True)

        # Staple copies so retries always start from the original signed bytes.
        release = stage / 'release'
        release.mkdir()
        for game, (app, _) in checked.items():
            copy = release / app.name
            run('/usr/bin/ditto', '--norsrc', '--noextattr', '--noqtn', '--noacl', app, copy)
            run('/usr/bin/xcrun', 'stapler', 'staple', copy)
            run('/usr/bin/xcrun', 'stapler', 'validate', copy)
            run('/usr/bin/syspolicy_check', 'distribution', copy)
            package = release / (copy.stem + '.zip')
            archive(copy, package)
            check_archive(package, game, verify_public(copy), stapled=True)
        release.rename(build / 'release')
        print('Verified apps and ZIPs are in', build / 'release')


def main():
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument('--build', type=Path, required=True)
    parser.add_argument('--submit', action='store_true', help='Submit verified apps to Apple and staple accepted copies')
    parser.add_argument('--keychain-profile', help='Local notarytool profile name only')
    parser.add_argument('--login-keychain', action='store_true', help='Use the file-based macOS login keychain')
    args = parser.parse_args()
    if sys.platform != 'darwin':
        parser.error('Requires macOS')
    if args.submit != bool(args.keychain_profile) or (args.login_keychain and not args.submit):
        parser.error('Use --submit with --keychain-profile, or omit both for local checks')
    build = args.build.expanduser().resolve(strict=True)
    if args.submit and (build / 'release').exists():
        parser.error('The release folder already exists')
    try:
        publish(build, args.keychain_profile, args.login_keychain)
    except (OSError, ValueError, KeyError, RuntimeError, subprocess.CalledProcessError) as error:
        parser.exit(1, str(error) + '\n')


if __name__ == '__main__':
    main()
