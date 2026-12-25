#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
"""Add small pictures of the tests to the log, for readers who cannot open the archive. Needs a Mac."""
import base64
from pathlib import Path
import subprocess
import sys
import tempfile


def main(folder):
    pictures = sorted(folder.glob('**/picture.png')) + sorted(folder.glob('**/shot-*.png'))[1::3] + sorted(folder.glob('first-start.png'))
    with tempfile.TemporaryDirectory() as temporary:
        small = Path(temporary) / 'small.jpg'
        for picture in pictures:
            subprocess.run(['sips', '-Z', '900', '-s', 'format', 'jpeg', '-s', 'formatOptions', '75', str(picture), '--out', str(small)],
                           check=True, stdout=subprocess.DEVNULL)
            text = base64.b64encode(small.read_bytes()).decode()
            for start in range(0, len(text), 4000):
                print('PICTURE', picture.relative_to(folder), text[start:start + 4000])


if __name__ == '__main__':
    main(Path(sys.argv[1]).resolve())
