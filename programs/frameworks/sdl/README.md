# SDL2 demos

Two flashcard programs that draw text and pictures in a window, play sounds and keep score. To learn the library, start with [docs/libraries/sdl.md](../../../docs/libraries/sdl.md); for finished games, see the ones under [`examples/`](../../examples/).

## Run one

From the `flashcards` folder, so that the program finds its pictures, fonts and sounds in `media/`:

```text
obc -src subtraction.obs -lib sdl2,sdl_game,json
obr subtraction.obe
```

| File | What it is |
|---|---|
| [`flashcards/flashcards.obs`](flashcards/flashcards.obs) | subtraction flashcards |
| [`flashcards/subtraction.obs`](flashcards/subtraction.obs) | long subtraction, worked on a chalkboard |
