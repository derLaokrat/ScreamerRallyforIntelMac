# Importing the player's own game

The app comes without any file of Screamer Rally. When it is opened for the first time, it asks for the player's own copy and runs `import_game.py`. The files are copied into `~/Library/Application Support/Screamer Rally Metal/Content`. Nothing of them is run, and the originals stay where they are.

It takes the folder with the raw image of the CD (`.cue` and `.img`), a game that is installed or unpacked (a folder with `SR` and `cd`), and another app with the game inside. Of a CD image, `disc.py` makes the full installation from the list that the disc itself carries, with the settings that the original setup writes for the emulated sound and graphics cards.

One version of the game is known. Its programs, its largest archive and the image of its CD are compared with their checksums. A copy appears only when it is complete, and an earlier one stays if a new one fails.

```sh
python3 import_game.py --source '/path/to/the/game' --destination '/path/to/Content'
```

prints `{"ok": true, "message": ""}`, or the reason for a refusal in English or German (`--language de`).

`icon.py` makes an icon for a private app from the logo in the setup program on the player's CD.

The tests use authored files: `python3 -B -m unittest discover -s NativeRenderer/Importer`.
