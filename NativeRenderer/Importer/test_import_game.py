# SPDX-License-Identifier: GPL-3.0-only
"""Imports of authored games. No file of the original is needed."""
import contextlib
import hashlib
import io
import json
from pathlib import Path
import struct
import tempfile
import unittest
from unittest.mock import patch

import disc
import icon
import import_game


def game(root, sr='SR'):
    """An installed game with the right names and authored contents."""
    for name in import_game.KNOWN:
        path = root / name.replace('SR/', sr + '/')
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(name.encode() * 50)
    # What the app has no use for.
    for name in ('GAME.EXE', 'DATA/SOUND.DAT', 'CONFIG/SETUP.CFG'):
        path = root / sr / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(b'x')
    (root / 'cd/srally.cue').write_text('FILE "srally.img" BINARY\n  TRACK 01 MODE1/2352\n')
    return root


class ImportTests(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.root = Path(folder.name)
        self.target = self.root / 'support/Content'
        known = patch.object(import_game, 'KNOWN', {name: hashlib.sha256(name.encode() * 50).hexdigest() for name in import_game.KNOWN})
        known.start()
        self.addCleanup(known.stop)

    def take(self, source, language='en'):
        said = io.StringIO()
        with contextlib.redirect_stdout(said):
            code = import_game.main(['--source', str(source), '--destination', str(self.target), '--language', language])
        answer = json.loads(said.getvalue())
        self.assertEqual(code == 0, answer['ok'])
        # Nothing stays behind, whatever happened.
        self.assertEqual({path.name for path in self.target.parent.iterdir()} - {'Content', '.import-lock'}, set())
        return answer

    def names(self):
        return {str(path.relative_to(self.target)) for path in self.target.rglob('*') if path.is_file()}

    def test_a_game_and_a_game_inside_an_app(self):
        source = game(self.root / 'Game')
        before = {path: path.read_bytes() for path in source.rglob('*') if path.is_file()}
        self.assertTrue(self.take(source)['ok'])
        self.assertEqual(self.names(), {f'game/{name}' for name in (*import_game.KNOWN, import_game.CUE)})
        self.assertEqual({path: path.read_bytes() for path in before}, before)
        game(self.root / 'Old.app/Contents/Resources/game')
        self.assertTrue(self.take(self.root / 'Old.app')['ok'])

    def test_names_get_the_letters_that_the_app_expects(self):
        source = game(self.root / 'Game', 'sr')
        (source / 'sr/DATA/GAME.DAT').rename(source / 'sr/DATA/game.dat')
        (source / 'cd/srally.cue').write_text('\ufeffFILE "SRALLY.IMG" BINARY\r\n', encoding='utf-8')
        self.assertTrue(self.take(source)['ok'])
        self.assertIn('game/SR/DATA/GAME.DAT', self.names())
        self.assertIn('game/SR/GFX/MAP12.DAT', self.names())
        self.assertEqual((self.target / 'game/cd/srally.cue').read_text(encoding='utf-8').split(), ['FILE', '"srally.img"', 'BINARY'])

    def test_what_is_refused_and_why(self):
        for change, english, german in (
                (lambda root: (root / 'SR/GFX/MAP12.DAT').write_bytes(b'another'), 'another version', 'andere Version'),
                (lambda root: (root / 'cd/srally.img').unlink(), 'missing', 'fehlt'),
                (lambda root: (root / 'SR/DATA/GAME.DAT').unlink(), 'No Screamer Rally', 'kein Screamer Rally'),
                (lambda root: ((root / 'SR/DATA/MAP1.DAT').unlink(), (root / 'SR/DATA/MAP1.DAT').symlink_to('/etc/hosts')), 'link', 'Verknüpfung'),
                (lambda root: (root / 'cd/srally.cue').write_text('FILE "../srally.img" BINARY'), '.cue file', '.cue-Datei')):
            with tempfile.TemporaryDirectory() as folder:
                source = game(Path(folder) / 'Game')
                change(source)
                for language, words in (('en', english), ('de', german)):
                    answer = self.take(source, language)
                    self.assertFalse(answer['ok'])
                    self.assertIn(words, answer['message'])
        self.assertFalse(self.target.exists())
        self.assertIn('nothing', self.take(self.root / 'nowhere')['message'])

    def test_a_failure_keeps_the_game_that_is_there(self):
        self.take(game(self.root / 'Game'))
        before = self.names()
        broken = game(self.root / 'Broken')
        (broken / 'SR/GFX/CARS102.DAT').write_bytes(b'')
        self.assertFalse(self.take(broken)['ok'])
        self.assertEqual(self.names(), before)

    def test_every_sentence_has_a_translation(self):
        source = Path(import_game.__file__).read_text()
        for sentence in import_game.re.findall(r"Refused\('([^']+)'", source):
            self.assertIn(sentence, import_game.GERMAN)


def authored_disc(files):
    """A raw image with a root folder, whose files are given."""
    sectors = {16: bytearray(2048)}
    entries, place = b'', 20
    def entry(name, first, size, folder=False):
        record = struct.pack('<BBI4xI4x7sB6xB', 33 + len(name) + (len(name) + 1) % 2, 0, first, size, bytes(7), 2 if folder else 0, len(name)) + name
        return record.ljust(record[0], b'\0')
    for name, data in files.items():
        entries += entry(name.encode() + b';1', place, len(data))
        for n in range(-(-len(data) // 2048)):
            sectors[place + n] = data[n * 2048:(n + 1) * 2048].ljust(2048, b'\0')
        place += -(-len(data) // 2048)
    sectors[18] = entries.ljust(2048, b'\0')
    sectors[16][1:6], sectors[16][40:72] = b'CD001', b'SRALLY'.ljust(32)
    struct.pack_into('<I4xI', sectors[16], 158, 18, len(entries))
    return b''.join(disc.SYNC + bytes((0, 0, 0, 1)) + bytes(sectors.get(n, bytes(2048))) + bytes(288) for n in range(place))


class DiscTests(unittest.TestCase):
    def test_files_come_out_of_a_raw_image(self):
        files = {'ONE.TXT': b'hello' * 1000, 'TWO.DAT': b'\1\2\3'}
        read = disc.Disc(io.BytesIO(authored_disc(files)))
        self.assertEqual({name: read.read(name) for name in read.files}, files)

    def test_other_and_damaged_images(self):
        image = bytearray(authored_disc({'A': b'x'}))
        with self.assertRaises(ValueError):
            disc.Disc(io.BytesIO(bytes(image[:16 * 2352])))
        image[16 * 2352 + 16 + 40:16 * 2352 + 16 + 46] = b'OTHERS'
        with self.assertRaises(ValueError):
            disc.Disc(io.BytesIO(bytes(image)))


class IconTests(unittest.TestCase):
    def test_pictures_get_softer_and_larger(self):
        row = [(0., 0., 0., 0.), (1., 1., 1., 1.), (0., 0., 0., 0.)]
        self.assertEqual(icon.softened(row)[1], (.5, .5, .5, .5))
        wide = icon.stretched(row, 30)
        self.assertEqual(len(wide), 30)
        self.assertGreater(wide[15][3], wide[2][3])
        self.assertEqual(icon.halved(bytearray((200, 100, 0, 255)) * 4, 2), bytearray((200, 100, 0, 255)))


if __name__ == '__main__':
    unittest.main()
