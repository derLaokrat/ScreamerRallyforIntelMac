#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Copy the player's own Screamer Rally to where the app can use it.

It takes the folder with the image of the CD (.cue and .img), or a game that is
installed or unpacked, also inside another app. Nothing of it is run, and the
player's files stay as they are. A copy appears only when it is complete.
"""
import argparse
import fcntl
import hashlib
import json
from pathlib import Path
import re
import shutil
import signal
import sys
import tempfile

sys.dont_write_bytecode = True
import disc

# The one version that is known, and what of it nobody can do without.
KNOWN = {
    'SR/START65H.EXE': '0785e38567c475f25663e4022ec125e447a799004e34efa59758b50cfd84901d',
    'SR/STRT3FX.EXE': '9eac6e12ab309389bdda019cfa695bfbbc791fbda1a4634464a444fce35165d1',
    'SR/DOS4GW.EXE': 'b8265123ac8a189637448618409ef3ecd2e9f3e1a47062c685a02240f688dec1',
    'SR/GLIDE2X.OVL': '6981a7bd77445be7b360ca367af1e527927db396546db15b69803b16a67676a9',
    'SR/GFX/GRAF2.DAT': '170a0f1b96c144c016b239966bf13a7dead197730e89a67d22b91ce5acad79cd',
    'cd/srally.img': 'd27bc54aee4627087fb06b631a80f96460b0f42ea04e1831423a3b9b340488d1',
}
CUE, IMAGE, PROGRAM = 'cd/srally.cue', 'cd/srally.img', 'SR/STRT3FX.EXE'
FOLDERS = ('SR/GFX', 'SR/DATA', 'SR/TABS', 'SR/CONFIG')
MOST_FILES, MOST_BYTES, MOST_FOLDERS = 5000, 4 * 1024**3, 1200

GERMAN = {
    'There is nothing at this place.': 'Dort liegt nichts.',
    'No Screamer Rally was found there. Choose the folder with the image of the CD, or the game itself.':
        'Dort war kein Screamer Rally zu finden. Wähle den Ordner mit dem Abbild der CD oder das Spiel selbst.',
    'The folder is too large. Choose the game itself.': 'Der Ordner ist zu groß. Wähle das Spiel selbst.',
    'This is another version of the game, or it is damaged: ': 'Das ist eine andere Version des Spiels, oder sie ist beschädigt: ',
    'Something is missing: ': 'Es fehlt etwas: ',
    'A link instead of a file: ': 'Eine Verknüpfung statt einer Datei: ',
    'The .cue file does not belong to an image beside it.': 'Die .cue-Datei gehört zu keinem Abbild daneben.',
    'Another import is still running.': 'Es läuft noch ein anderer Import.',
    'Cancelled.': 'Abgebrochen.',
    'The files could not be copied: ': 'Die Dateien ließen sich nicht kopieren: ',
}


class Refused(Exception):
    """Said to the player: one of the sentences above, and what it is about."""

    def __init__(self, sentence, about=''):
        super().__init__(sentence, about)

    def words(self, language):
        sentence, about = self.args
        return (GERMAN[sentence] if language == 'de' else sentence) + about


def digest(path):
    with path.open('rb') as file:
        return hashlib.file_digest(file, 'sha256').hexdigest()


def inside(root, name):
    """A file or folder in there, whatever the case of its letters."""
    current = root
    for part in name.split('/'):
        found = [entry for entry in current.iterdir() if entry.name.casefold() == part.casefold()] if current.is_dir() else []
        if len(found) != 1:
            raise Refused('Something is missing: ', name)
        current = found[0]
        if current.is_symlink():
            raise Refused('A link instead of a file: ', name)
    return current


def has_game(folder):
    try:
        return inside(folder, PROGRAM).is_file()
    except (OSError, Refused):
        return False


def image_of(cue):
    """The image that a cue sheet names. It has to lie beside it."""
    names = re.findall(r'^\s*FILE\s+"([^"/\\:\r\n]+)"\s+BINARY\s*$', cue.read_text(encoding='utf-8-sig', errors='replace')[:65536], re.I | re.M)
    if len(names) != 1:
        raise Refused('The .cue file does not belong to an image beside it.')
    return inside(cue.parent, names[0])


def cd_image(source):
    """The cue sheet and the image, if that is what somebody has chosen."""
    if source.is_dir():
        sheets = [entry for entry in source.iterdir() if entry.suffix.lower() == '.cue'] if not has_game(source) else []
    else:
        sheets = [entry for entry in source.parent.iterdir() if entry.name.casefold() == source.stem.casefold() + '.cue']
    return (sheets[0], image_of(sheets[0])) if len(sheets) == 1 else None


def installed(source):
    """The folder with SR and cd, there or further inside, as in another app."""
    waiting, seen = [source], 0
    while waiting:
        folder = waiting.pop(0)
        seen += 1
        if has_game(folder):
            return folder
        if seen > MOST_FOLDERS:
            raise Refused('The folder is too large. Choose the game itself.')
        waiting += sorted(entry for entry in folder.iterdir() if entry.is_dir() and not entry.is_symlink())
    raise Refused('No Screamer Rally was found there. Choose the folder with the image of the CD, or the game itself.')


def files_of(root):
    files, total = [], 0
    for path in sorted(entry for folder in ('SR', 'cd') for entry in inside(root, folder).rglob('*')):
        if path.is_symlink() or not (path.is_file() or path.is_dir()):
            raise Refused('A link instead of a file: ', path.name)
        if path.is_file():
            files.append(path)
            total += path.stat().st_size
        if len(files) > MOST_FILES or total > MOST_BYTES:
            raise Refused('The folder is too large. Choose the game itself.')
    return files


def check(root):
    """The version that is known, and all of it."""
    for name, expected in KNOWN.items():
        if digest(inside(root, name)) != expected:
            raise Refused('This is another version of the game, or it is damaged: ', name)
    for name in FOLDERS:
        if not any(inside(root, name).iterdir()):
            raise Refused('Something is missing: ', name)


def copy(root, game):
    """Under the names that the app uses, whatever the case of the letters was before."""
    if image_of(inside(root, CUE)) != inside(root, IMAGE):
        raise Refused('The .cue file does not belong to an image beside it.')
    names = {inside(root, name): name for name in (*KNOWN, CUE)}
    for path in files_of(root):
        # The two folders first, in the way the app spells them.
        parts = path.relative_to(root).parts
        target = game / names.get(path, '/'.join(('SR' if parts[0].casefold() == 'sr' else 'cd', *parts[1:])))
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(path, target)
    # The sheet has to name the image as it is called now.
    sheet = (game / CUE).read_text(encoding='utf-8-sig', errors='replace')
    (game / CUE).write_text(re.sub(r'(?im)^(\s*FILE\s+)"[^"]+"', lambda found: f'{found[1]}"{Path(IMAGE).name}"', sheet), encoding='utf-8')


def take_over(source, destination):
    source, destination = source.expanduser().absolute(), destination.expanduser().absolute()
    if not source.exists():
        raise Refused('There is nothing at this place.')
    destination.parent.mkdir(parents=True, exist_ok=True)
    with (destination.parent / '.import-lock').open('a+b') as lock:
        try:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            raise Refused('Another import is still running.') from None
        # Beside its later place, so that the last step is only a new name.
        with tempfile.TemporaryDirectory(dir=destination.parent, prefix='.import-') as temporary:
            work = Path(temporary)
            found = cd_image(source)
            if found:
                root = work / 'installed'
                disc.install(*found, root)
            elif source.is_dir():
                root = installed(source)
            else:
                raise Refused('No Screamer Rally was found there. Choose the folder with the image of the CD, or the game itself.')
            new = work / 'new'
            copy(root, new / 'game')
            check(new / 'game')
            old = work / 'old'
            if destination.exists():
                destination.rename(old)
            try:
                new.rename(destination)
            except BaseException:
                if old.exists() and not destination.exists():
                    old.rename(destination)
                raise


def cancelled(*_):
    raise Refused('Cancelled.')


def main(arguments=None):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('--source', type=Path, required=True, help='The folder with the image of the CD, or the game')
    parser.add_argument('--destination', type=Path, required=True, help='A folder that will have game/SR and game/cd')
    parser.add_argument('--language', choices=('en', 'de'), default='en')
    args = parser.parse_args(arguments)
    signal.signal(signal.SIGTERM, cancelled)
    signal.signal(signal.SIGINT, cancelled)
    result = {'ok': False, 'message': ''}
    try:
        take_over(args.source, args.destination)
        result['ok'] = True
    except Refused as error:
        result['message'] = error.words(args.language)
    except (OSError, ValueError, KeyError) as error:
        result['message'] = Refused('The files could not be copied: ', str(error)).words(args.language)
    print(json.dumps(result), flush=True)
    return 0 if result['ok'] else 1


if __name__ == '__main__':
    raise SystemExit(main())
