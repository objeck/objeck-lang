# SDL2 (2D graphics, input and sound)

**In plain words:** The tools for a 2D game: a window, pictures, the keyboard and mouse, and sound. New to Objeck? [Start here](../GETTING_STARTED.md).

Open a window and make 2D games and visual programs: draw shapes, pictures and text, read the keyboard, mouse and joystick, and play sounds and music. `Game.SDL2` is the SDL2 binding and `Game.Framework` is a smaller game loop on top of it.

| | |
|---|---|
| `use` | `Game.SDL2`, `Game.Framework` |
| Compile with | `-lib sdl2,sdl_game,json,gen_collect` (or the group `-lib "@game"`, in quotes for PowerShell) |
| Needs | a display; nothing to install on Windows and macOS; on Linux the SDL2 packages (`tools/install_deps.sh`) |

For 3D, see [OpenGL](../opengl.md).

## Example

A line of text that follows the mouse. The program is [`sdl.obs`](../../programs/examples/libraries/sdl.obs):

```ruby
use Game.SDL2;
use Game.Framework;

class SdlExample {
  function : Main(args : String[]) ~ Nil {
    # opens the window and starts SDL; 640 by 480 pixels
    framework := GameFramework->New(640, 480, "Objeck SDL2");
    if(<>framework->IsOk()) {
      "Unable to start SDL2"->ErrorLine();
      return;
    };

    # text is drawn into a picture once, then moved around like any sprite
    text := framework->AddTextSprite();
    text->RenderedText("Move the mouse");

    event := framework->GetEvent();
    x := 240;
    y := 220;
    quit := false;
    # the game loop: read input, then draw, once per frame
    while(<>quit) {
      framework->FrameStart();

      # handle everything that happened since the last frame
      while(event->Poll() <> 0) {
        if(event->GetType() = EventType->SDL_QUIT) {
          quit := true;
        }
        else if(event->GetType() = EventType->SDL_MOUSEMOTION) {
          x := event->GetMouseMotion()->GetX();
          y := event->GetMouseMotion()->GetY();
        }
        else if(event->GetType() = EventType->SDL_KEYDOWN) {
          if(event->GetKey()->GetKeysym()->GetScancode() = Scancode->SDL_SCANCODE_ESCAPE) {
            quit := true;
          };
        };
      };

      # draw off screen, then show the finished frame at once
      framework->Clear();
      text->Render(x, y);
      framework->Show();

      # wait out the rest of the frame, so the loop does not spin
      framework->FrameEnd();
    };

    framework->Quit();
  }
}
```

```text
$ obc -src sdl.obs -lib sdl2,sdl_game,json,gen_collect
$ obr sdl.obe
```

It compiles with this release. It opens a window, so no output is shown here; move the mouse, and press Escape to quit.

How it works:

- `GameFramework` starts SDL and creates the window and the renderer.
- Each pass of the loop handles the waiting events, clears the screen, draws and shows the frame.
- `FrameStart` and `FrameEnd` hold the loop to a steady frame rate.

## Draw shapes, pictures and play sounds

Put a `ball.png` and a `bounce.wav` of your own beside this program:

```ruby
use Game.SDL2, Game.Framework;

class Draw {
  function : Main(args : String[]) ~ Nil {
    framework := GameFramework->New(640, 480, "Shapes and sprites");
    if(<>framework->IsOk()) {
      "Unable to start SDL2"->ErrorLine();
      return;
    };
    leaving { framework->Quit(); };

    # your own files: a picture and a short sound
    ball := framework->AddImageSprite("ball.png");
    bounce := framework->AddMixChunk("bounce.wav");

    renderer := framework->GetRenderer();
    event := framework->GetEvent();
    x := 0;
    step := 4;
    quit := false;
    while(<>quit) {
      framework->FrameStart();
      while(event->Poll() <> 0) {
        if(event->GetType() = EventType->SDL_QUIT) {
          quit := true;
        };
      };

      # turn round, with a sound, at either edge
      x += step;
      if(x < 0 | x > 576) {
        step *= -1;
        bounce->PlayChannel(-1, 0);
      };

      framework->Clear();
      # red, green, blue, opacity
      renderer->SetDrawColor(40, 120, 60, 255);
      renderer->FillRect(Rect->New(0, 400, 640, 80));
      ball->Render(x, 336);
      framework->Show();
      framework->FrameEnd();
    };
  }
}
```

```text
$ obc -src draw.obs -lib sdl2,sdl_game,json,gen_collect
```

It compiles with this release; it needs your two files and a display to run.

## Main classes

| Class | What you do with it |
|---|---|
| `GameFramework` | open the window; `FrameStart`, `Clear`, `Show`, `FrameEnd`, `Quit`; add sprites, sounds and fonts |
| `ImageSprite`, `AnimatedImageSprite`, `TextSprite` | `Render` pictures, animations and text |
| `Renderer` | `SetDrawColor`, `FillRect`, `DrawRect`, `DrawLine`, `DrawPoint` |
| `Event` | `Poll`, `GetType`, `GetKey`, `GetMouseMotion` |
| `MixChunk`, `MixMusic` | play effects and music |

## More

- Programs to read and run: [`vib_recs.obs`](../../programs/examples/vib_recs.obs) (small), [`boing_ball.obs`](../../programs/examples/boing_ball.obs), [`space_shooter.obs`](../../programs/examples/space_shooter.obs), the [tamagotchi](../../programs/examples/tamagotchi/) pet game, and [`game_31.obs`](../../programs/deploy/game_31.obs), which ships with a release
- [Flashcards](../../programs/frameworks/sdl/flashcards/): `flashcards.obs`, subtraction flashcards, and `subtraction.obs`, long subtraction on a chalkboard
- [OpenGL (3D)](../opengl.md)
- [API reference: `GameFramework`](https://www.objeck.org/api/latest/game.framework-gameframework.html)
- Source: [`sdl2.obs`](../../core/compiler/lib_src/sdl2.obs), [`sdl_game.obs`](../../core/compiler/lib_src/sdl_game.obs)
