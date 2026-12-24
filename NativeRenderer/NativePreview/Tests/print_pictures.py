#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Add small pictures of the tests to the log, for readers who cannot open the archive. Needs a Mac."""
import base64
from pathlib import Path
import subprocess
import sys
import tempfile

LAYERS = ('*/full-*', '*/hidden-*', '*/wall-*', 'packs/*', 'backdrop/*', 'instruments/*', 'duel/*', 'scaled/*', 'wheels/*')


def main(folder):
    find = lambda pattern: sorted(folder.glob(pattern))
    pictures = [picture for kind in LAYERS for picture in find(f'layers/{kind}/wide.png')]
    pictures += find('start/screamerrally/*.png') + find('import/screamerrally-first-launch.png')
    # These are taken every two seconds.
    pictures += find('strict/menus/*.png')[1::2] + find('strict/hd-duel/*.png')[1::2]
    pictures += [found[-1] for case in find('strict/*/') if (found := sorted(case.glob('*native.png')))]
    with tempfile.TemporaryDirectory() as temporary:
        small = Path(temporary) / 'small.jpg'
        for picture in dict.fromkeys(pictures):
            subprocess.run(['sips', '-Z', '800', '-s', 'format', 'jpeg', '-s', 'formatOptions', '75', str(picture), '--out', str(small)],
                           check=True, stdout=subprocess.DEVNULL)
            text = base64.b64encode(small.read_bytes()).decode()
            for start in range(0, len(text), 4000):
                print('PICTURE', picture.relative_to(folder), text[start:start + 4000])


if __name__ == '__main__':
    main(Path(sys.argv[1]).resolve())
