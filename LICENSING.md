# Source and bundled component licenses

The default license for this project's own source, tools and documentation is **GPL-3.0-only**, in [LICENSE](LICENSE). Component licenses and notices in single files take precedence over that default. Original game content is excluded from these grants.

| Component | License and attribution |
| --- | --- |
| `NativeRenderer/` app, connection to the original, importer and tests | GPL-3.0-only; [license](NativeRenderer/LICENSE) and [third-party notices](NativeRenderer/THIRD_PARTY_NOTICES.md). Contributions from Rick Barber's ScreamerRally-Recomp are credited there. |
| `NativeRenderer/Tools/Engine/` changes to DOSBox Staging and the recipe that builds it | GPL-2.0-or-later; [license](NativeRenderer/Tools/Engine/LICENSE-DOSBOX). The recipe pins the upstream archive and every patch. The engine runs as a separate process. |
| Artwork in `NativeRenderer/RallyArtwork/Art` | The project's GPL-3.0-only terms, to the extent applicable. [Notes on its origin](NativeRenderer/RallyArtwork/PROMPTS.md). It contains no artwork of the original game. |
| Sounds in `NativeRenderer/Rally/Sounds` | Free recordings by others, each under its own license: CC BY-SA 3.0, CC BY 4.0, CC0 or GPL. [Sources, makers and changes](NativeRenderer/Rally/Sounds/CREDITS.md). None is from the original game. |
| Manrope in `NativeRenderer/NativePreview/Fonts` | SIL Open Font License 1.1, beside the font. |
| Python and other libraries in a built app | Their respective licenses, which the app contains in `Resources/Licenses` and `Resources/Python`. These binaries are not in this repository. |

The GPL applies to our tools and adaptations; it grants no rights to the original game. The program of Screamer Rally, disc images, music, sounds, pictures, models and logos belong to their rights holders. Players must bring their own copy. That a file appears in another public repository is no permission to pass it on.

## Built apps

A public app contains only the app itself, the engine, Python, and support files that may be passed on. The player's own game is imported on the player's Mac, into the private folder of the app. An app that has a game inside, and everything that is made from the files of a game, is private and not for publication.

Whoever passes on binaries that the GPL covers has to provide their complete corresponding source: this repository, the pinned DOSBox archive with the patches and the recipe here, and the libraries that this archive pins. Signing or notarizing an app gives no right to pass on game content.
