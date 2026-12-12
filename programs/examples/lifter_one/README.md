# Lifter One

A side-scrolling helicopter rescue game in OpenGL, written entirely in Objeck. Fly a
chopper into seven American cities, shoot open the hostage compounds, land beside the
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
5. When every hostage is saved or dead, the city is free. If nobody was saved, the mission fails.

This is a modern fight: autonomous robot tanks track and shell you, jets launch AI-guided
missiles that steer themselves onto the helicopter, and drone swarms dive at you (bigger swarms in
later cities). From San Francisco on an alien signal brings saucers that weave overhead and fire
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
| M | sound on / off |
| Esc | back to the title / quit |
| 1 2 3 (title) | start in Washington, New York or Chicago |

An Xbox (or any SDL-known) controller works too, and can be plugged in at any time:

| Controller | Action |
|---|---|
| Left stick / D-pad | fly (the stick is analog: a small push flies gently) |
| Y, or right stick down | face the camera and hover |
| A or right trigger | machine gun (A also confirms on the menus) |
| B or left shoulder | bomb |
| Start | start from the title, pause |
| Back | back to the title / quit |

## The neighbours

Every city has one local who steps outside to complain as you fly past, starting with the
President on the White House lawn. Nothing can hurt them.

## The story

Between the cities, a radio station breaks in with bulletins as the invasion escalates, a
dark cylinder on the Mall, machines turned against their makers, then saucers overhead. Radio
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
| `locals.obs` | the neighbour in each city, their house and their complaints |
| `chopper.obs` | the helicopter's model and flight |
| `actors.obs` | hostages, tanks, jets, drones and every round, in fixed pools |
| `fx.obs` | fire, sparks and smoke particles |
| `sound.obs` | synthesized effects and the rotor thump |
