# Let Cord - design

A tennis game written entirely in Objeck: the 1990s and 2000s, invented players, rackets and
venues, and every mesh and sound made from code. This describes what is built and what is not.

## Decisions

| Topic | Choice |
|---|---|
| Name | Let Cord |
| Swing | press early, hold for power, contact is automatic |
| Rackets | frames first; strings and tension later |
| Look | solid 3D with a broadcast camera |
| First playable | four surfaces and three rackets |
| Renderer | `Game.OpenGL` |

## Layers

```
 keyboard / pad / joystick        computer player        test script
                    \                    |                   /
                     +------------ LcInput, one per tick ---+
                                         |
   simulation (no Game.* imports)     LcMatch -> players, ball, court, score
                                         |
                          state, LcSnapshot and LcEvents
                                         |
   presentation                   LcView, LcHud, LcSound
```

1. The simulation imports no `Game.*` bundle. `tests.obs` compiles without `sdl2` and `sdl_gl`, so
   breaking this breaks the build.
2. The view reads the match and never changes it.
3. A person and the computer both play through `LcInput`. The computer gets no private shortcuts.

The view uses its own shaders: the court's lines and wear are worked out per pixel, the net is cut
from one strip, and the crowd is merged into one mesh per colour. SDL2 or another view could
replace the presentation files without touching the simulation.

| Part | Files |
|---|---|
| Simulation | `math`, `court`, `data` (surfaces, rackets, players), `ball`, `input`, `player`, `score`, `shot`, `match`, `computer`, `tour` |
| Presentation | `view`, `motion`, `figure`, `lifelike`, `stadium`, `shapes`, `shaders`, `hud`, `sound` |
| Program | `let_cord` (menus and loop), `controls`, `play.cmd`, `play.sh` |
| Tests | `tests` |

## The loop

The simulation steps at a fixed 240 Hz. A frame adds the time that passed to a bank, runs as many
steps as fit, and draws between the last two states. A stall slows the game instead of skipping it.
A button press is kept until a step takes it, because a frame may run no step at all.

## Court, ball and surfaces

Metres and seconds; `y` up, the net at `z = 0`. Each player keeps the same end in the simulation:
changing ends is only a pause.

Flight is gravity, drag and Magnus lift from a spin vector. Drag is 0.507 whatever the speed or
spin. The lift curve is the one attributed to Stepanek, written from memory; it runs through the
measured 0.1 to 0.3. A bounce returns vertical speed times the surface's restitution, and friction
either slides for the whole impact or grips, and a gripping ball springs back a little past
rolling. Racket contact is Cross's formula: the ball leaves at e times its own speed plus (1 + e)
times the head speed.

The net is checked along the path of each step, so a fast ball cannot pass through it. A ball that
clips the cord can dribble over, and a serve that does so into the box is a let.

| Venue | Surface | Play |
|---|---|---|
| Terracotta Cup | red clay | slow and high, marks stay, long slides |
| Harbor Open | hard | true bounce, sharp stops |
| Hedgerow Lawns | grass | low and quick, small bad bounces, slips on turns |
| Neon Dome | indoor carpet | very quick |

The era changes the courts (the 2000s play slower and closer together). The opponent is chosen
separately.

## Physics against measurements

| Quantity | Measured | In the game |
|---|---|---|
| Drag coefficient, new ball | 0.507 +/- 0.024, any speed or spin | 0.507 |
| Lift coefficient, spin ratio 0.14 to 0.53 | 0.1 to 0.3 | 0.11 to 0.26 |
| 193 km/h serve: before bounce, after, at the receiver | 140, 100, 87 km/h | 140, 105, 90 (hard) |
| Court pace rating: clay, hard, grass, carpet | slow is 29 or less, medium 35-39, fast 45 up | 22, 37, 53, 50 |
| Spin: flat, slice, kick serve | 1,200, 2,200, 3,200 rpm | the same |
| Spin: topspin, slice groundstroke | about 1,700-2,400, about 2,400 rpm | by player and frame |
| Spin: volley | about 600-900 rpm | about 700 rpm |

Sources: [Cross and Lindsey](https://twu.tennis-warehouse.com/learning_center/aerodynamics2.php)
(drag and lift, the only page read directly);
[Yandell on ball speed](https://old.tennisplayer.net/members/mystheavyball/john_yandell/ball_speed_pro_tennis/ball_speed_pro_tennis_page1.html)
and [on spin](https://old.tennisplayer.net/members/mystheavyball/john_yandell/spintest_part2/spintest_part2.html)
(one coach's high-speed film, small samples);
[ITF pace categories](https://itf.uberflip.com/i/770058-2017-rules-of-tennis-english/22). Apart from
the first, these figures come from search summaries: the pages could not be fetched. The pace
rating formula, 100(1 - friction) + 150(0.81 - restitution), is from memory and was not confirmed.
Not modelled: ball wear, temperature, altitude, wind, or restitution falling with impact speed. The
net cord is judgment, with no data found.

## Players and rackets

| Player | Style | Serve | Power | Control | Spin | Speed | Net | Stamina |
|---|---|---|---|---|---|---|---|---|
| Kit Larkin (you) | all-courter | 7 | 7 | 8 | 7 | 7 | 7 | 7 |
| Dee Ashcombe (1990s) | serve and volley | 8 | 6 | 7 | 5 | 8 | 10 | 6 |
| Tess Okada (1990s) | counterpuncher | 5 | 4 | 8 | 6 | 9 | 5 | 9 |
| Mateo Arrieta (2000s) | heavy topspin | 6 | 7 | 7 | 9 | 8 | 4 | 9 |
| Nico Verhoeven | big server | 10 | 9 | 5 | 5 | 5 | 7 | 6 |
| Amara Diallo | all-out attacker | 7 | 9 | 6 | 7 | 7 | 6 | 8 |
| Jun Sato | quick-footed retriever | 5 | 5 | 8 | 7 | 10 | 5 | 10 |
| Lucia Serrano | clay-court spinner | 6 | 7 | 8 | 10 | 8 | 4 | 9 |

| Frame | Power | Spin | Scatter | Forgiveness | Wind-up |
|---|---|---|---|---|---|
| Scalpel 85 | low | mid | tight | low | slow |
| Longbow 110 | high | mid | wide | high | mid |
| Comet 100 | mid | high | mid | mid | fast |

## Hitting

- **Arm, then contact.** A shot button pressed before the ball arrives winds up the swing. Holding
  adds pace and slows the player. A late press is a rushed, weaker shot.
- **Aim.** The direction held at contact picks the target.
- **What each shot is for** (from the user, a former college player). Topspin attacks: with no
  direction it goes away from the opponent, it makes sharper angles than the other shots, and
  against a net player it flies lower and passes them. Slice is slow and is for position. Flat goes
  for the winner: about 30% faster than topspin, deeper, lower over the net, and with 1.3 times the
  scatter. The computer follows the same rules and keeps its flat ball for short high balls and
  for an opponent pulled wide.
- **Solving.** The engine searches for the launch angle that sends this speed and spin to the
  target, then adds scatter, so misses go long, wide or into the net for a physical reason.
- **Scatter** grows with a rushed or late swing, running, stretching, a fast incoming ball, fatigue
  and the racket. Those contacts also sag toward the net.
- **Serve.** Space or A tosses; holding it tosses higher. A shot button strikes. The best strike is
  near 2.75 m. Flat is fast and risky, slice curves, topspin and lob give the kick serve. The
  computer serves wide, at the body or down the middle.
- **Return.** A blocking swing: being hurried costs less than half as much.
- **Jam.** A ball at the body comes off weaker and less accurately.
- **Drop shot.** Slice with the stick right back: short, heavily cut, harder from deep.
- **Timing bonus.** The time from the opponent's hit to the first press of the shot button gives a
  chance of a winner attempt (`LcTiming`): none under 0.12 s, 0.3 up to 0.25 s, fading to none at
  0.6 s, halved when stretched and cut when running. The attempt is 22% faster (not for lobs and
  drop shots), has 35% of the scatter and goes into the open court. It is still a real ball, so it
  can miss or be reached. The computer is under the same rule; its slower reading means it
  seldom earns it.

## Stroke motions

`motion` holds each stroke as a few key poses in time (serve toss, trophy, racket drop, contact and
follow-through, ground strokes by spin and wing, volleys and the smash) and blends between them.
It has no `Game.*` imports, so the tests can run it; `figure` hangs the meshes on the result and
adds the legs. It follows the match and never changes it.

The serve was retimed after watching slow-motion video of professional serves: side-on stance,
arms dropping and rising together, a deep trophy position, and a finish folded at the waist on the
front foot with the back leg kicked up.

## OpenGL 4.1

`lifelike` holds two tessellation shaders. The players' triangles are split more finely the nearer
they are and bowed out along their normals (Phong tessellation), so limbs and heads are round to
the outline. The net is split finely enough to bulge and settle where the ball hits it; this is
drawing only, and the ball's own path off the net comes from the simulation. A context without
tessellation draws both the plain way; that path was run by switching tessellation off, not on an
older graphics card.

## Tournament

`tour` is a knockout of eight with the person at the top of the draw. Matches the person does not
play are decided by one random draw weighted by the two players' ratings, with more weight on the
ratings that matter on that surface, and given a made-up score. It is part of the simulation, so
the tests cover it.

## Net play

A ball met before it bounces is a volley, or a smash above 2.1 m. From more than 9 m behind the
net a low ball is left to bounce.

- **Volley:** a punch that borrows the incoming pace, with no wind-up. The wider the aim, the
  shorter the target, which opens the angle.
- **Drop volley:** pull back while volleying. Backspin, just over the net.
- **First volley:** hit from further back than 5.5 m, it goes deeper to set up the next.
- **Smash:** most of a serve's power. **Half-volley:** picked up off the bounce, harder to control.
- The net rating sets the volley's pace and scatter. A ball below the tape must be lifted.

## Research applied

| Finding | Source | In the game |
|---|---|---|
| Rallies 1997-99: French 7.7 s, Australian 6.3 s, US 5.8 s, Wimbledon 4.3 s | [O'Donoghue and Ingram 2001](https://pubmed.ncbi.nlm.nih.gov/11217009/) | tuning target for each surface |
| Volley reaction 205 to 226 ms | [Chow and Carlton 1999](https://pubmed.ncbi.nlm.nih.gov/10378913/) | the computer reads a shot in about 150 ms at the net, 220 ms at the back |
| The split step speeds the response by about 13% | [Nieminen and others 2014](https://onlinelibrary.wiley.com/doi/10.1080/17461391.2013.785598) | hop on the opponent's hit, which also checks a run to the net |
| Stand on the line that halves the opponent's angle | [Cochet's theory of angles](https://www.ncbi.nlm.nih.gov/pmc/articles/PMC10858201/) | where the computer closes to |
| Net approaches win about 65% on grass | [Tennis Abstract](https://www.tennisabstract.com/blog/category/net-play/), a blog | check on passing shots and volleys |

The journal sites blocked automated reading, so these figures come from search summaries of them.
No study of volley angles turned up: the angle rule is geometry and judgment.

Computer against computer, the latest run:

| | Clay | Hard | Grass | Carpet |
|---|---|---|---|---|
| Seconds a point | 5.9 to 6.7 | 6.4 to 6.7 | 4.8 to 4.9 | 5.5 to 6.3 |
| Published, 1997-99 | 7.7 | 5.8 to 6.3 | 4.3 | none found |
| Net approaches won | 51 to 65% | 69% | 70 to 71% | 69 to 72% |
| First serves in | 52 to 55% | 52 to 57% | 50 to 58% | 52% |

## Footwork and fatigue

Players accelerate and brake according to the surface. They split-step as the opponent hits, which
gives a faster first step, and reversing direction costs distance on clay and grass. Energy drains
with distance run and with each swing, more for a fully wound one, and recovers between points,
more at changes of ends and sets. Tired players are slower, serve slower and scatter more.

## The computer player

It waits out a reaction delay (about 220 ms, less at the net), predicts the flight with the same ball code the match uses (plus some
error), runs to a contact point, winds up, and aims to one of five places according to its control.
It comes in behind its serve or a short ball, more on fast courts and with a high net rating, then
closes to the bisector and volleys into the space. Against a player at the net it dips the ball at
their feet, chips, passes, or lobs. It drop-shots an opponent who is far back, more on clay, hits
through a short high ball, and throws up a lob when stretched deep. It has one difficulty.

## Controls

Keyboard, any SDL game controller (hot-plugged by `GLWindow`), and a fallback for joysticks SDL does
not recognise as controllers, which reads their events directly. **No controller or joystick has
been tried on real hardware.**

## Tests

`programs/tests/let_cord/tests.obs` covers scoring, line calls, ball flight and bounce, the shot solver, serving, the
speeds and pace ratings above, drop shots and jamming, the timing bonus, the stroke motions (no
joint jumps between frames, racket up at the serve), what each shot does, the tournament draw and computer-against-
computer matches on each surface. A long mode (any argument) plays more games.

## Not built yet

| Stage | Contents |
|---|---|
| Looks | replays, a close camera for serves, real textures |
| Tour | more frames, strings and tension, difficulty levels, a saved or longer tournament |
| Ship | a regression test, `games.txt`, deploy |

## Known limits

- Feel has not been judged by a person, and volleying by hand has not been tried at all.
- Aces are rarer than in real tennis, and first serves go in less often (about half).
- Clay points tend to be shorter than published ones, hard and grass points longer.
- Only Windows x64 has been run.
- Depth is hard to judge from behind; the shadow, trail and landing marker are there to help.
