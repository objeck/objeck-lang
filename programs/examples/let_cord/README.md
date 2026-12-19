# Let Cord

Tennis from the 1990s and 2000s, written in Objeck, with invented players, rackets and venues.
The simulation is the point: ball flight, spin and bounce are checked against published figures.

## Play

```
play.cmd            (Windows)
./play.sh           (Linux, macOS)
```

`play.cmd demo` lets the computer play both ends. `clay`, `hard`, `grass` or `carpet` picks the
venue the menu starts on.

## Controls

| | Keyboard | Game controller |
|---|---|---|
| Move and aim | arrows or WASD | left stick or d-pad |
| Topspin / slice / flat / lob | J / K / L / I | A / B / X / Y |
| Toss | Space (hold for higher) | A |
| Pause | P or Esc | Start |
| Landing marker, sound | H, M | |

During a rally a guide in the bottom right shows the four shot buttons, what each one's spin does
and the spin and speed of the ball in the air. The shot you have wound up is lit.

One direction does both jobs: while you wait for the ball it moves you, and at contact it aims
(left or right, and forward for deep, back for short).

- **Press early and hold.** A longer wind-up hits harder and slows your feet. Contact is automatic.
  The bar at the bottom shows the wind-up; it is red while the swing is not ready.
- **Good timing.** Press within about a quarter of a second of the other player's hit and there is
  up to a 3 in 10 chance the shot goes for a winner: harder, cleaner and into the open court, or
  where you point. The chance fades to nothing by 0.6 seconds, and is smaller if you are running
  or stretching. Pressing before you could have seen the ball (under 0.12 s) earns nothing.
  "GREAT TIMING" shows when it happens.
- **Serve.** Toss, then press a shot button. Strike with the ball in the green band. J is the kick
  serve (safest), K the slice, L the flat (fastest).
- **Net play.** Walk in and press a button before the ball arrives: a volley is a punch and needs
  no wind-up. A high ball near the net is smashed. Aim wide for a sharp angle. Hold back (down)
  as you volley for a drop volley. To serve and volley, serve and then hold forward. L is the
  firmest volley, K the softer one, I lifts it deep. The first volley, on the way in, goes deep.
- **Drop shot.** Slice (K) with the stick held right back. It is harder from well behind the
  baseline.
- **Short balls.** A high ball inside the court can be put away with L.
- **At the body.** A ball, or a serve, straight at you jams the swing. A return of serve is a short
  block, so being hurried costs less.
- **Passing shots.** Against a player at the net, topspin pulled back dips at their feet, flat goes
  past them, and I lobs.
- **Footwork.** Get there and stop before contact: running, stretching and late swings miss more,
  and tend to find the net.
- **Fatigue.** The bar beside each name is that player's legs. Long rallies drain it.

A joystick that SDL does not recognise as a controller is read directly (buttons 1 to 4 are the
four shots). A `gamecontrollerdb.txt` beside the game can give it a full mapping.

## Choices in the menu

- **Mode:** an exhibition match, or a tournament.
- **Venue:** Terracotta Cup (clay), Harbor Open (hard), Hedgerow Lawns (grass), Neon Dome (carpet).
- **Era:** 1990s or 2000s courts. The 2000s courts play slower and closer to one another.
- **Opponent** (exhibition): Dee Ashcombe (serve and volley, the default), Tess Okada
  (counterpuncher), Mateo Arrieta (heavy topspin), Nico Verhoeven (big server), Amara Diallo
  (attacker), Jun Sato (retriever) or Lucia Serrano (clay-court spinner).
- **Racket:** Scalpel 85 (control), Longbow 110 (power and forgiveness), Comet 100 (spin).
- **Length:** one set, best of three, or a short set to four.

## Tournament

Eight players in a knockout: quarter-final, semi-final and final, at the venue, era and match
length you picked. The draw is shown before each of your matches; Enter or A plays it and Esc
leaves. The other matches are decided from the players' ratings and the surface. After a defeat
the draw is played out so you can see who won. A tournament is not saved when you quit.

## Tests

The simulation runs without a window. The compile line is at the top of `tests.obs`.
