# SPDX-License-Identifier: GPL-3.0-only
"""Bound the GUI's per-game scratch space while holding its engine lock."""
import json
import re
import shutil
import sys

KEEP = 3
UUID = re.compile(r'[0-9a-f]{8}-(?:[0-9a-f]{4}-){3}[0-9a-f]{12}', re.I)
# Avoid deleting unexpected content such as manually saved captures.
FILES = frozenset({
    'state.json', 'input.json', 'layout.json', 'engine-status.json',
    'session-info.json', 'performance.json', 'dosbox.conf', 'boot-ram.bin',
    'bridge.log', 'runtime.log', 'engine-launcher.log', 'session.log',
})
FOLDERS = frozenset({'assets', 'frames', 'hud'})


def _record(path):
    if path.is_symlink() or not path.is_file() or path.stat().st_size > 8 * 1024**2:
        return {}
    record = json.loads(path.read_bytes())
    return record if isinstance(record, dict) else {}


def _completed(folder, game):
    if folder.is_symlink() or not folder.is_dir() or not UUID.fullmatch(folder.name):
        return False
    for item in folder.iterdir():
        if item.is_symlink() or not ((item.name in FILES and item.is_file()) or
                                     (item.name in FOLDERS and item.is_dir())):
            return False
    state = _record(folder / 'state.json')
    engine = _record(folder / 'engine-status.json')
    if state.get('schema') != 'screamer-live/v1' or state.get('running') is not False:
        return False
    if engine.get('state') not in ('stopped', 'error') or type(engine.get('engine_exit')) is not int:
        return False
    layout = _record(folder / 'layout.json')
    if game == 'screamerrally':
        # Rally's engine and bridge generate their own epochs.
        return (engine.get('session_dir') == layout.get('session_dir') == str(folder)
                and bool(engine.get('epoch')) and engine['epoch'] == layout.get('epoch'))
    profiles = {'screamer': ('screamer1-original', 'screamer1-software-v1'),
                'screamer2': ('screamer2-3dfx-v1', 'screamer2-3dfx-v1')}
    return (layout.get('epoch') == folder.name and game in profiles
            and (engine.get('profile'), layout.get('profile')) == profiles[game])


def expired_sessions(current, data, game):
    """Only the GUI's Sessions/<UUID> and sibling GameData layout is managed."""
    root = current.parent
    if (root.name != 'Sessions' or root.parent / 'GameData' != data
            or not UUID.fullmatch(current.name) or not current.is_dir()
            or current.resolve() != current or data.resolve() != data):
        return []
    finished = []
    for folder in root.iterdir():
        try:
            if folder != current and _completed(folder, game):
                finished.append(((folder / 'engine-status.json').stat().st_mtime_ns, folder))
        except (OSError, ValueError, RecursionError):
            continue  # Unreadable, malformed or still being published.
    return [path for _, path in sorted(finished, reverse=True)[KEEP:]]


def prune_sessions(current, data, game):
    """Best effort only. The caller owns GameData/.running.lock throughout."""
    if not shutil.rmtree.avoids_symlink_attacks:
        return
    try:
        expired = expired_sessions(current, data, game)
    except (OSError, RuntimeError, ValueError) as error:
        print('Skipping session cleanup:', error, file=sys.stderr)
        return
    for folder in expired:
        try:
            if _completed(folder, game):
                shutil.rmtree(folder)
        except (OSError, ValueError, RecursionError) as error:
            print('Could not remove expired session:', error, file=sys.stderr)
