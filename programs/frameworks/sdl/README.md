# SDL2 demos

Window, sprite, sound and game experiments, many of them written over the years while the SDL2 library was taking shape. **Many no longer compile.** For code that works today, start with [docs/libraries/sdl.md](../../../docs/libraries/sdl.md) and the finished games under [`examples/`](../../examples/).

## Run one that compiles

```text
obc -src subtraction.obs -lib sdl2,sdl_game,json
obr subtraction.obe
```

Run from the file's own folder so it finds its pictures, fonts and sounds. Everything here opens a window.

| Folder or file | What it is for | Compiles with this release |
|---|---|---|
| [`flashcards/`](flashcards/) | `flashcards.obs`, a flashcard game; `subtraction.obs` and `multiplication.obs`, arithmetic drills; art in `media/` | `flashcards`, `subtraction`; not `multiplication` |
| [`test/`](test/) | `test0` to `test6`, `plot` and `figure_demo`: drawing and game-loop experiments | all but `test4` |
| [`engine/tests/`](engine/tests/) | `sdl_test_*.obs` platformer and engine experiments, with `test3/`, `test4/` and `test6/` as multi-file versions | only `sdl_test_5`, `sdl_test_8`, `sdl_test_10` |
| [`foo/`](foo/) | ports of the "SDL Tutorial" lessons, numbered `sdl_03` to `sdl_43`, plus breakout, paddle and sound | only `sdl_04`, `sdl_05`, `sdl_09`, `sdl_18`, `sdl_debug` (`-lib sdl2`) |
| [`proj/chapt_2/`](proj/chapt_2/) | a multi-file game skeleton: actors, sprites, a scrolling background | no |
| [`config/`](config/) | `sdl_game_config.obs` reads `config.json` to set up a game | no |

The failures are calls, types and bundle names that the library has since renamed or removed.

`engine/lib/` holds Windows DLLs from an older SDL2 setup; release packages ship their own. `build.cmd` files in this folder are the maintainer's scripts and point at paths on that machine.
