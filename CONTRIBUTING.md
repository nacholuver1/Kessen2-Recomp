# Contributing

Thank you for wanting to help. Bug fixes and new features are both welcome. For a large change, please open an
issue first so we can agree on it before you write it.

## Never include game files

No disc images, game executables or modules, textures, movies, audio, saves or memory dumps, or code translated from the game's executable, in a commit, an issue or a pull request.

## Making a change

- The README's "Building" section and [CLAUDE.md](CLAUDE.md) say how to build and list the hard rules.
- Changes to PS2Recomp go to [our fork](https://github.com/nacholuver1/PS2Recomp), branch `kessen2-next`, as their
  own pull request. Open the game pull request here against `main`.
- Install the content check with `sh tools/install-hooks.sh`: it blocks game data and generated code.
- New features are **off by default**, so players who change nothing see no difference.
- A new player option needs a settings key, a command-line flag, and its entry in the README and
  `recomplauncher.json`.
- Reuse only code whose license allows it in a GPL-3.0 project, and credit it. No unlicensed code.

## In your pull request, say

- what changes for the player;
- what you tested, and on what hardware and operating system;
- what you could not test.

The maintainer may not have your hardware. Such features are marked experimental or community supported.

## AI assistance

This project is built with AI help and says so. You may use it too; please say that you did, and only send what
you have checked yourself.

Contributions are released under the project's [GPL-3.0 license](LICENSE).
