# SPDX-License-Identifier: GPL-3.0-only
"""Scratch fixtures only. Never inspect the host's Application Support."""
import json
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch
import uuid

from session_cache import expired_sessions, prune_sessions


class SessionCacheTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.home = Path(temp.name).resolve()
        self.data = self.home / 'GameData'
        self.data.mkdir()
        (self.data / 'save').write_bytes(b'keep')
        self.root = self.home / 'Sessions'
        self.current = self.root / str(uuid.uuid4())
        self.current.mkdir(parents=True)
        self.clock = 0

    def finished(self, game='screamer'):
        folder = self.root / str(uuid.uuid4())
        folder.mkdir()
        (folder / 'assets').mkdir()
        (folder / 'assets/texture').touch()
        (folder / 'state.json').write_text(json.dumps(
            dict(schema='screamer-live/v1', running=False, epoch='bridge-id')))
        engine = dict(state='stopped', engine_exit=0)
        layout = dict(epoch=folder.name)
        if game == 'screamerrally':
            engine.update(session_dir=str(folder), epoch='engine-id')
            layout.update(session_dir=str(folder), epoch='engine-id')
        elif game == 'screamer2':
            engine.update(profile='screamer2-3dfx-v1')
            layout.update(profile='screamer2-3dfx-v1')
        else:
            engine.update(profile='screamer1-original')
            layout.update(profile='screamer1-software-v1')
        (folder / 'layout.json').write_text(json.dumps(layout))
        status = folder / 'engine-status.json'
        status.write_text(json.dumps(engine))
        self.clock += 1
        os.utime(status, (self.clock, self.clock))
        return folder

    def test_per_game_retention_keeps_three_recent_and_current(self):
        for game in ['screamer', 'screamer2', 'screamerrally']:
            folders = [self.finished(game) for _ in range(6)]
            prune_sessions(self.current, self.data, game)
            self.assertEqual([p for p in folders if p.exists()], folders[-3:])
        self.assertTrue(self.current.is_dir())
        self.assertEqual(len(list(self.root.iterdir())), 10)
        self.assertEqual((self.data / 'save').read_bytes(), b'keep')

    def test_skip_active_damaged_unknown_and_symlinked_entries(self):
        protected = []
        for name, text in [('state.json', '{"schema":"screamer-live/v1","running":true}'),
                           ('engine-status.json', '{"state":"ready","engine_exit":0}'),
                           ('state.json', 'broken'), ('layout.json', '{}'),
                           ('my-save', 'keep')]:
            folder = self.finished()
            (folder / name).write_text(text)
            protected.append(folder)
        link = self.root / str(uuid.uuid4())
        link.symlink_to(protected[0], target_is_directory=True)
        protected.append(link)
        folder = self.finished()
        (folder / 'frames').symlink_to(self.data, target_is_directory=True)
        protected.append(folder)
        for _ in range(4):
            self.finished()
        prune_sessions(self.current, self.data, 'screamer')
        self.assertTrue(all(p.exists() for p in protected))
        self.assertEqual((self.data / 'save').read_bytes(), b'keep')

    def test_skip_non_gui_paths_and_current_even_if_marked_stopped(self):
        folders = [self.finished() for _ in range(6)]
        self.assertEqual(expired_sessions(folders[0], self.data, 'screamer'), folders[1:3][::-1])
        self.assertFalse(expired_sessions(self.current, self.home / 'other', 'screamer'))
        diagnostic = self.root / 'manual'
        diagnostic.mkdir()
        self.assertFalse(expired_sessions(diagnostic, self.data, 'screamer'))
        alias = self.home / 'linked'
        alias.symlink_to(self.home, target_is_directory=True)
        self.assertFalse(expired_sessions(alias / 'Sessions' / self.current.name,
                                          alias / 'GameData', 'screamer'))

    def test_failure_is_nonfatal(self):
        folders = [self.finished() for _ in range(4)]
        with patch('session_cache.shutil.rmtree', side_effect=PermissionError('busy')), \
                patch('session_cache.sys.stderr'):
            prune_sessions(self.current, self.data, 'screamer')
        self.assertTrue(all(p.exists() for p in folders))
