#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Copy the player's own Screamer Rally to where the app can use it.

It takes the folder with the image of the CD (.cue and .img), or a game that is
installed or unpacked, also inside another app. The app needs the courses, the
cars and the music, and none of the programs. The player's files stay as they are.
A copy appears only when it is complete.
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

# The one version that is known, and everything that the app needs of it.
KNOWN = {
    'SR/DATA/GAME.DAT': '750fce438ceae61210f4963eebe0b822f0e195bed056a98eef929be98e33f750',
    'SR/DATA/MAP1.DAT': 'f903a5bbc49e98c584328975f23cb169dba832099d44786eadaa18bc58461fa7',
    'SR/DATA/MAP2.DAT': 'b6a9f9456acbcdbad926c18f07bdf6d0b6e452365bb7a14a7df04d526e113c20',
    'SR/DATA/MAP3.DAT': '104f2d136693404f1249f37a982e83758f8985762f319067355ad8feed69870d',
    'SR/DATA/MAP4.DAT': '8198a964f6b3bf597e13d896e798914cf3cd6ae461e4ed093e1eefb2828db52c',
    'SR/DATA/MAP5.DAT': 'f8e1b5625c8770052b8b410967aa32d40c0d7d922fdf69451a0e9116137023fb',
    'SR/DATA/MAP6.DAT': '5d3a80a22e1ad6d43ff38767a1d57fbc36b837d01d68da5bbe5ebe5bc2fd9295',
    'SR/DATA/MAP7.DAT': '1b4969189bd47e9bc2a95f06c3b8a25abcbde86462b91765696a538caf41fed4',
    'SR/GFX/CARS102.DAT': '4b9a8f94be230176b1a8ff783be62eca47d68ca1ae0fd7d17fe58075d82f0b3f',
    'SR/GFX/CARS112.DAT': 'd99d15977d02878eb487f38514de2dc9eae90e9548e10b117bf434eadababf0b',
    'SR/GFX/MAP12.DAT': 'a3aca5dfb7f7722bb9e04b734731fdb1c61968cc866a008bfb5fc7a0c86367e8',
    'SR/GFX/MAP22.DAT': 'b0edcd601cb5ceff124f2ca3c274fdd6c193dca91f56f01ee87b2fda39a5deea',
    'SR/GFX/MAP32.DAT': 'e26fbf0ddfa59e965e6113b90afa471b96229670dd0fd487cd7a17042a6d68e2',
    'SR/GFX/MAP42.DAT': '4acb6c952e81abb69d8795228f9da2e798f738a96954e9421c021dc5e311ad49',
    'SR/GFX/MAP52.DAT': '6d8ecf2d0e7828ae3c2a8279a06854caace338b2f453287478e23bd49c9cb64d',
    'SR/GFX/MAP62.DAT': 'ee4b9897928e403be3e3bcb38e98ccf55ea66d3dba8f4555bfeb733d00888a29',
    'SR/GFX/MAP72.DAT': 'dbd3db656b437a379b1c5529a91c6f2840d88594bd5ef5514e51bbc9b688ae08',
    'SR/GFX/ENVP102.DAT': '572c2305ab89007f7bc83f7434fad02efd76ad85abed7a55c838ef169d971806',
    'SR/GFX/ENVP112.DAT': '45731fcf8e73db44d29593efee5850016b9c64429e98f44b1c5f14c1f75190a8',
    'SR/GFX/ENVP202.DAT': 'a04b1f4ad2f7c3ecb8993f09e2b04702fe277f8a1d260426de17c0461167bc38',
    'SR/GFX/ENVP212.DAT': 'cf97aae0b8ba1db2bdc5cf914baa272dcc8cb126a3e7f9ef56d265cfc7ccf8b1',
    'SR/GFX/ENVP302.DAT': '52a2d97e90550da5dbce42b023fa95461620eff1e1f1e747b0289cd2393e1df9',
    'SR/GFX/ENVP312.DAT': '072757858fc8c36cf86a5cbdf5cd313238be4ac2909718b49743e1f2639e348c',
    'SR/GFX/ENVP402.DAT': 'daddac5541858ad8048dca56162cc580e57ddaba12e12ca804f472fe84f25dd9',
    'SR/GFX/ENVP412.DAT': '32f7c07bb3190d96e35821dde967573db141535178f987b5ea5bc0fda541561e',
    'SR/GFX/ENVP502.DAT': '52a2d97e90550da5dbce42b023fa95461620eff1e1f1e747b0289cd2393e1df9',
    'SR/GFX/ENVP512.DAT': '45731fcf8e73db44d29593efee5850016b9c64429e98f44b1c5f14c1f75190a8',
    'SR/GFX/ENVP602.DAT': 'ac756da6ee209ea7ddad200e314d1c9b069378836e01442bafc72712e7d9ae5f',
    'SR/GFX/ENVP612.DAT': '3930356602b909c9bdb8132fd869cfd578bd11f390a92aaa6cd3f4e89fa2b064',
    'SR/GFX/ENVP702.DAT': 'b21ea517ce9c09eee59703f0753c334a2ac9467eddc1c868769cc8035c44dcbf',
    'SR/GFX/ENVP712.DAT': 'b21ea517ce9c09eee59703f0753c334a2ac9467eddc1c868769cc8035c44dcbf',
    'cd/srally.img': 'd27bc54aee4627087fb06b631a80f96460b0f42ea04e1831423a3b9b340488d1',
}
CUE, IMAGE, SIGN = 'cd/srally.cue', 'cd/srally.img', 'SR/DATA/GAME.DAT'
MOST_FOLDERS = 1200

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
        return inside(folder, SIGN).is_file()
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


def copy(root, game):
    """Under the names that the app uses, whatever the case of the letters was before."""
    if image_of(inside(root, CUE)) != inside(root, IMAGE):
        raise Refused('The .cue file does not belong to an image beside it.')
    for name in (*KNOWN, CUE):
        target = game / name
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(inside(root, name), target)
    # The sheet has to name the image as it is called now.
    sheet = (game / CUE).read_text(encoding='utf-8-sig', errors='replace')
    (game / CUE).write_text(re.sub(r'(?im)^(\s*FILE\s+)"[^"]+"', lambda found: f'{found[1]}"{Path(IMAGE).name}"', sheet), encoding='utf-8')


def check(root):
    """The version that is known, and all of it."""
    for name, expected in KNOWN.items():
        if digest(root / name) != expected:
            raise Refused('This is another version of the game, or it is damaged: ', name)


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
                disc.unpack(*found, root, KNOWN)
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
