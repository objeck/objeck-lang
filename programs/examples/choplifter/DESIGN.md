# Choplifter GL - design

A side-scrolling helicopter rescue game in OpenGL, written entirely in Objeck. Each level is a
different US city. Everything on screen and every sound is made from code: boxes, spheres and
lathed shapes for meshes, flat colours for paints, a small synthesizer for the audio. The only
file it reads is the install's bundled font.

## Gameplay loop

1. Take off from the **base pad** (left end of the city).
2. Fly to a **barracks** (a hostage compound) and shoot it open; the hostages come out waving.
3. **Land** next to them. They run to the helicopter and climb in (capacity 8).
4. Fly back and land on the base pad: they climb out and are *saved*. Landing on the pad also
   refuels, repairs and rearms.
5. Repeat until every hostage is saved or dead. If nobody was saved, the mission fails.
6. The next level is the next city, with more and tougher enemies.

Hazards: **robot tanks** (aimed shells), **jets** (AI-guided homing missiles on a fast pass),
**drone swarms** (homing, explode on contact; swarm size grows per level) and, from city 4,
**alien saucers** (hover and weave, fire plasma at a lead point). Friendly fire counts: a bomb or shell that lands among hostages kills them.
You have 3 lives; a crash (hard landing, fuel out, 0 hull) costs a life and anyone aboard.

## Controls

| Key | Action |
|---|---|
| Arrows / WASD | fly (left/right accelerate and face that way; up/down climb/descend) |
| F | face the camera (hover, the gun fires straight down) / turn back |
| Space | machine gun, in the facing direction |
| B | bomb |
| P | pause, Esc leaves, Enter starts |

## The cities

| # | City | Landmarks | Mood |
|---|---|---|---|
| 1 | Washington, D.C. | Washington Monument, Capitol dome | clear day, low white buildings |
| 2 | New York City | stepped Art Deco tower, Statue of Liberty | dusk, dense skyline |
| 3 | Chicago | stacked-tube tower, the Bean | overcast, grey |
| 4 | San Francisco | Golden Gate towers and deck | fog, red steel |
| 5 | Las Vegas | glass pyramid, needle tower | night, neon |
| 6 | Seattle | Space Needle, Mount Rainier | rain-grey, snowy peak |

## Rendering

- Scene/Prop/Material/LightRig from `Game.OpenGL`; one perspective camera looking down -Z, so
  the play plane is z = 0 and the camera follows the helicopter with look-ahead.
- Depth layers give parallax for free from the perspective: near skyline at z = -18, far
  skyline at z = -60, sky bands and sun at z = -150.
- Ground is a long box; barracks, base and buildings are boxes; the helicopter, tanks, jets and
  hostages are small trees of props parented to a root transform.
- Entities live in fixed pools (no allocation in the frame loop) and are hidden when idle.
- Explosions, smoke and sparks use `Particles`; HUD and banners use `Overlay`.
- Tilt is a roll on a world-space pivot, facing is a yaw on a child, so the lean is right
  whichever way the nose points.

## Audio

`AudioDevice` with all effects synthesized at start-up into float buffers (gun, bomb, explosion,
pickup, deliver, crash, alarm, fanfare) mixed by a small voice pool, plus a looping rotor thump.

## Phases

1. Window, sky, ground, a flying helicopter with inertia, tilt and facing.
2. City backdrops, barracks, hostages, landing, boarding, delivery.
3. Tanks, jets, drones, gun and bombs, damage, fuel and lives.
4. Score, title / clear / game over / win screens, six levels.
5. Particles, sound, README, a `demo` autopilot argument for smoke testing.

## Files

`choplifter.obs` main loop, input and screens; `world.obs` cities, ground, barracks, base;
`craft.obs` the helicopter and enemy models; `actors.obs` pools and rules; `sound.obs`; `hud.obs`.
