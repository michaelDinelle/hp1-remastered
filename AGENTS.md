# For agents

This project turns the player's own disc of Harry Potter and the Philosopher's Stone (PC, 2001) into a native app. Nothing of the game is, or may ever be, in the repository.

## Someone hands you the game

```bash
./remaster "/path/to/disc.iso"   # a drive or an installed folder will do as well; less than a minute
./remaster --for simulator       # or ipad: needs Xcode, and an Apple Account in it
./remaster --check               # afterwards the finished game opens every level, unseen
```

- If a tool is missing it stops and says how to install it. Ask before you install anything.
- It accepts one edition of the engine's libraries. Do not work around that: names and offsets in `src` belong to it.
- `HP.exe` is copy-protected. It is not read, and must not be.
- For an iPad: ask first, and never while they are playing.

## Someone wants a change

Read [docs/how-it-works.md](docs/how-it-works.md), then the file it names. All of `src`, `tools`, `tests` and `remaster.py` is shared with [hp2-remastered](https://github.com/michaelDinelle/hp2-remastered): what is particular to this game is in `game.py`, `src/game.h` and `src/first.cpp`.

- `./remaster --program` builds only `build/mac/stone`; `./run.sh SECONDS MAP.unr` runs it unseen and silent.
- `python3 tools/uc.py build/game/System build/uc Core Engine UWindow HPBase HPMenu HProps HarryPotter` writes out the game's scripts, to read. Most answers are there.
- `COS_SCRIPT=file` gives a run its input: `milliseconds command`, all of them in `script()` in `src/user.cpp`. `exec open Lev_Tut3.unr` goes to a level, `key 13` skips a scene, `shot FILE.bmp` takes a picture.
- `tests/levels.py` opens all levels, `tests/story.py` plays roughly through every chapter, `tests/saves.py` saves and continues, `tests/menus.py` wanders through the menus and must find its way back. At most two games at a time, never with a window or sound.
- The player's saved games lie in `~/Library/Application Support/Philosopher's Stone`. Test with `COS_HOME` elsewhere.
- A hook on a script function must call `go()`, or the script never moves on.
