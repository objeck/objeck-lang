# Lifter One

A side-scrolling helicopter rescue game in OpenGL, written entirely in Objeck. Fly a
chopper into ten North American cities, shoot open the hostage compounds, land beside the
prisoners, and carry them home. Everything on screen and every sound is made from code (boxes,
spheres and lathed shapes for the models, flat paints, a small synthesizer); the only file it
reads is the install's bundled font.

```
play.cmd            Windows
./play.sh           Linux / macOS
play.cmd demo       an autopilot flies a game and prints a report (a smoke test)
play.cmd tour       it flies itself through every city, for watching
play.cmd 4          start in city 4
```

Needs `obc` and `obr` on the path and `OBJECK_LIB_PATH` set, as for the other OpenGL examples.

## How to play

1. Take off from the **base pad** at the left end of the city.
2. Fly to a **barracks** and shoot it open (a bomb works too). The hostages come out and wave.
3. **Land** beside them. They run to the helicopter and climb aboard (8 at a time).
4. Fly back and land on the **pad**: they climb out and are saved, and the helicopter refuels,
   repairs and rearms.

   Once people are waiting at only one or two places, each raises an orange **rescue flag**.

5. When every hostage is saved or dead, the base goes into **lockdown** (you are refitted,
   put outside if you are still there, and the gate stays shut until the fight is over) and
   the city's **boss** arrives: a rogue corporate AI, from
   Omnigov's Compliance Engine to the C.E.O. It lands down the street, fires fans, walls, rings or
   lobbed charges depending on its chassis, and calls in drones. Guns wear it down and bombs hit
   it much harder. In a boss fight the bomb button fires a homing missile, the boss fires homing
   missiles back (shoot them down), and it talks trash. Bring it down to free the city. If nobody
   was saved, the mission fails.

This is a modern fight: autonomous robot tanks track and shell you, jets launch AI-guided
missiles that steer themselves onto the helicopter, and drone swarms dive at you (bigger swarms in
later cities). From San Francisco on rogue cloud units weave overhead and fire
plasma; they take a lot of lead and are worth 300 points. A barracks that is shot open loses its roof in one of three ways. Shells and bombs that land
among the hostages kill them, so keep the fighting away from the landing zone.
The base is a safe zone, marked by green lights: two friendly tanks guard it, enemy tanks
stop short of it, no enemy fire gets in, and you cannot drop bombs there.
Buildings and tanks are solid: you bounce off them, or rest on their roofs, and a hard knock
dents the hull. They also stop enemy fire, so they make good cover. Hits shove the helicopter,
wrecks break into pieces that fly and bounce, and from the second city on the jets' homing
missiles trail flame and can be shot down.
A hard landing, an empty tank or a hit too many costs a life, and anyone aboard.

| Key | Action |
|---|---|
| Arrows / WASD | fly (left and right also turn the nose) |
| F | face the camera and hover; the gun then fires straight down |
| Space | machine gun |
| B | bomb (6 per sortie, rearmed on the pad) |
| P | pause |
| N | next music track |
| M | sound on / off |
| F11 | full screen on / off |
| Esc | back to the title / quit |
| 1 2 3 (title) | start in Washington, New York or Chicago |

An Xbox (or any SDL-known) controller works too, and can be plugged in at any time:

| Controller | Action |
|---|---|
| Left stick / D-pad | fly (the stick is analog: a small push flies gently) |
| Y, or right stick down | face the camera and hover |
| A or right trigger | machine gun (A also confirms on the menus) |
| B or left shoulder | bomb |
| X | next music track |
| Start | start from the title, pause |
| Back | back to the title (quit with Esc or by closing the window) |

## The route

Washington, New York, Montreal, Toronto, Chicago, Mexico City, Denver, San Francisco, Las Vegas
and Seattle. Canada brings Mount Royal, the stadium tower and the CN Tower; Mexico City its
volcanoes, the golden angel and a stepped pyramid.

## The background

Each stage is alive: crowds that bounce and go wild as you pass, traffic, flocks that scatter,
a blimp, balloons, and weather (snow in Canada, rain in Seattle, confetti in Las Vegas and
Mexico City, leaves in New York).

## The music

Four loops made from code: drift phonk, amapiano, metalcore and Jersey club. Each stop picks one in turn; press
**N** (or **X** on a controller) to cycle through them, off and back to automatic.

## Settings, the clock and the billboards

Pause has a menu: resume, restart the city, the settings, or quit to the title. Settings and the
high score are kept in `.lifter_one` in your home folder. A boss blinks its eye and shows
**INCOMING** just before every attack, and flashes when hit.

At either end of the street a gale rises and throws the helicopter back.

The title screen has settings for difficulty, controller vibration, music, sound and screen
(three window sizes, shrunk to fit your display, or full screen): up and down
pick one, left and right change it. Pick **Easy**, **Normal** or **Hard**. Easy and Normal
start gently and tighten toward the last city; Easy also has a tougher hull and no jets in the
first city. A clock runs on every level, and each drop-off pays more the fewer seconds each
person took. Land on someone and they are flattened, at a cost of 250 points. Behind the action, the faded skyline wavers in the heat and billboards carry the
local jokes.

## The neighbours

Every city has one local who steps outside to complain as you fly past, starting with the
President on the White House lawn. Each is dressed for the part. Further out are data centers, with blinking racks, roof
fans, a steaming cooling tower and a sysadmin, facilities manager or AI who also objects.
The street gets longer at every stop, and the later ones have two or three data centers.
Nothing can hurt any of them. They talk like the grown-ups in an old cartoon, in muted-trombone
wah-wahs made from code, with their words typed out in a bubble. The story and radio text type
out with typewriter clicks.

Who comes out, what they say, which jokes are on the billboards and what people in the crowd yell
are picked at random. Pausing stops the music and the rest of the sound.

## The story

Between the cities, a radio station breaks in with bulletins as corporate AI systems go rogue,
one company per city, until the last of them merges the rest into itself. Radio
chatter also cuts in at random while you fly. The wording is original to this game.

## The cities

Each level is a different city, with its own sky, light and landmarks:
Washington, D.C. (the Monument and the Capitol), New York City (a stepped tower and the
Statue of Liberty), Chicago (a stacked-tube tower and the Bean), Denver (the gold dome, the big blue bear and the airport tents), San Francisco (the Golden Gate),
Las Vegas (a glass pyramid and a needle tower) and Seattle (a Space Needle and Mount Rainier).

## How it is built

See [DESIGN.md](DESIGN.md). In short:

| File | What it holds |
|---|---|
| `lifter_one.obs` | the frame loop, input, screens, HUD and the demo autopilot |
| `kit.obs` | meshes from code, paints, helpers that add props |
| `city.obs`, `world.obs` | the city colours, sky, ground, skyline, landmarks, base, barracks |
| `life.obs` | the background animation: crowd, traffic, birds, blimp, weather |
| `music.obs` | the four music loops |
| `locals.obs` | the neighbour in each city and the data center staff: their clothes, houses and complaints |
| `chopper.obs` | the helicopter's model and flight |
| `actors.obs` | hostages, tanks, jets, drones and every round, in fixed pools |
| `collide.obs` | swept hit tests, so nothing fast passes through anything |
| `boss.obs` | the ten rogue corporate AI machines |
| `fx.obs` | fire, sparks and smoke particles |
| `sound.obs` | synthesized effects and the rotor thump |
