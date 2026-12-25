# Importing the player's own game

The app comes without any file of Screamer Rally. When it is opened for the first time, it asks for the player's own copy and runs `import_game.py`. What it needs is copied into `~/Library/Application Support/Screamer Rally Metal/Content`: the archives with the courses and cars, and the image of the CD with the music. The programs of the game are not among them, and the originals stay where they are.

It takes the folder with the raw image of the CD (`.cue` and `.img`), a game that is installed or unpacked (a folder with `SR` and `cd`), and another app with the game inside. `disc.py` reads the files out of the image.

One version of the game is known. Every file is compared with its checksum. A copy appears only when it is complete, and an earlier one stays if a new one fails.

```sh
python3 import_game.py --source '/path/to/the/game' --destination '/path/to/Content'
```

prints `{"ok": true, "message": ""}`, or the reason for a refusal in English or German (`--language de`).

Then `library.py` makes the library of the app from it: scenes of the courses (`course_files.py`, `materials.py`, `world_motion.py`), the cars and what flies around them (`car_files.py`), and all that driving needs (`drive_files.py`). `original_3dfx.py` knows the archives and models of the game.

`icon.py` makes an icon for a private app from the logo in the setup program on the player's CD.

The tests use authored files: `python3 -B -m unittest discover -s NativeRenderer/Importer`.
