# Iron Arsenal

A 3D WW2 factory-defence game in C++17 / OpenGL.
Factory-builder production (belts, inserters, trains) + HOI4-style economy (money, workers,
production efficiency) + tactical battles against enemy waves, with AT guns, half-tracks and
tanks that **you design**.

Play as **Germany** or the **Soviet Union**. Intel tells you what the next wave brings and
when it attacks. Survive 12 waves to break the offensive (endless after that).

**Multiplayer: play against another person** (main menu, *Multiplayer*). Both factories stand on one
battlefield, facing each other; destroy the enemy headquarters. The two games connect directly, with no
server and no ports to open: you swap two codes over any chat. See [Multiplayer](#multiplayer-versus).

**Languages: English and Polish (Polski).** The game starts in your computer's language. You can switch at
any time with the buttons on the main menu or in Options, and the choice is saved in `iron_arsenal.cfg`.

**Realistic graphics (this branch, `realistic`).** On top of the classic look below, the game can draw the
battlefield with a modern renderer (OpenGL 3.3). It is on by default; *Options → Graphics* turns it off or sets
its quality.
- **Photo-scanned materials**: grass, dirt, mud, gravel, concrete, brick, corrugated iron, roofing, planks, steel,
  paint, hessian and canvas, each with colour, normal and roughness maps. The game's own colours and patterns
  (camouflage, windows, field types) still show through, so everything stays readable.
- **Light from a real sky**: the sky is a photographed HDR panorama of farmland. It lights the scene (image-based
  light) and shows in reflections, and its sun is turned to match the game's sun.
- **Sun shadows** from a shadow map, so every building, tree, vehicle and soldier casts a crisp shadow onto
  the ground and onto each other.
- **Ambient occlusion** (darkening in corners and under things), physically based shading (rough
  and metal surfaces), smooth shading on round parts (wheels, barrels, turrets, trees), and haze in the distance.
- **HDR**: fire, muzzle flashes and tracers glow with bloom; a filmic tone curve and a slight colour grade.
- **Quality**: *High* has 4× anti-aliasing, a 4096 shadow map and ambient occlusion. *Medium* has 2× and 2048.
  *Low* has no anti-aliasing or ambient occlusion, and a 1536 shadow map.
- It changes only how the game looks: the simulation is untouched, so this build plays versus against the
  normal build.
- The photos and the sky are in `assets/` (CC0, see `assets/CREDITS.md`). Without that folder, or on a driver
  without OpenGL 3.3, the game falls back to the classic look.

**Graphics (classic).** Everything is drawn as lit, textured 3D meshes over a 112×52 map, seen through a free
perspective camera you can rotate, tilt and zoom. A depth buffer handles the sorting. The classic textures
are generated at startup and need no asset files.
- **Every game has its own battlefield** (everything east of the factory, 63 tiles deep), drawn from a
  random seed. The scouts' report at the start sums it up ("thick woods, heavily shelled; the road runs
  through 2 villages ...").
  - The dirt road winds differently each time, with wheel ruts and a telegraph line.
  - The country can be open fields, copses or thick woods, from lightly to heavily shelled.
  - 1 to 3 villages of ruined houses straddle the road, with farm lanes and lone farms off it.
  - There are one or two belts of barbed wire with gaps, 1 to 5 hedgerows, anti-tank hedgehogs (in
    front of the wire or along the road), rocks, stumps and shell-shattered trees.
  - The countryside around the map changes with the seed too.
- **The ground is high resolution**: 1024 px textures (about 2 cm a pixel) with anisotropic filtering.
  - The grass is painted blade by blade, with clover, small flowers and patches of bare soil.
  - The factory yard is trodden dirt with pebbles, cracks and tufts of grass.
  - The road is wet mud with puddles, clods, stones and boot prints.
  - Close up, single blades of grass stand out of the turf, green and dry ones, and sway in the wind
    (they fade in as you zoom in).
- Around the map lies open countryside out to the horizon: a patchwork of meadows, wheat with haystacks,
  ploughed fields and woods, with farms, hedges and a sky that fades into haze.
- Vehicles are modelled from their real layouts: sloped or boxy hulls, tracks that scroll as they
  drive, road wheels by suspension type (leaf bogies, Christie, torsion bar, interleaved) or rubber
  tyres, machine guns where you mounted them, turrets
  shaped like the real ones (Panzer III/IV, Tiger, T-26, T-34 "hex nut", T-34-85/KV), skirts,
  muzzle brakes and camouflage.
- Soldiers have legs, arms, heads, faction helmets and uniforms, and walk, aim, kneel or go prone
  (MG and AT-rifle gunners).
- A squad is not drawn as one blob: every man has his own place in a loose wedge about a tile apart and
  walks there on his own. In a trench they spread along it. Shots come from individual men, and a man
  who is hit falls where he stood and stays on the field for a while.
- The steam train has turning wheels and moving rods. It slows into the station and then pulls
  away, with smoke and steam.
- There are smoke, muzzle flashes, burning wrecks, craters and trees.
- **Shadows** (Options window, classic graphics): *Real-time* projects every building, tree, vehicle and soldier onto the
  ground along the sun. A stencil buffer darkens each pixel only once, so overlapping shadows don't stack.
  *Soft blobs* is the cheap fallback, and *Off* turns shadows off. The setting is saved in `iron_arsenal.cfg`.

## Build

Requirements: CMake 3.18+, a C++17 compiler, git (CMake downloads GLFW 3.4, Dear ImGui 1.91.5,
libjuice 1.7.6, the small ICE library behind multiplayer, MPL-2.0, and stb_image, which loads the photos;
all are built into the one exe).

The build copies `assets/` next to the exe. To give the game to someone, send the exe **with** its
`assets` folder beside it (the game also looks in the current folder, and in the source folder it was
built from).

### Windows (Visual Studio 2022/2026)
```powershell
cmake -S . -B build
cmake --build build --config Release
.\build\Release\iron_arsenal.exe
```
Tip: if the folder path is very long, MSBuild can fail with `FTK1011`. Put the build folder
on a short path, for example `cmake -S . -B C:\b\ironarsenal`.

The exe is self-contained: the C++ runtime is linked in (`/MT`), so it runs on any 64-bit
Windows 10/11 PC without the Visual C++ Redistributable. To play versus with a friend, send them
the same exe you play with. The simulation must give exactly the same results on both computers:
games of different versions refuse to connect, and two builds made with different compilers
could drift apart (the game then stops with "Out of step").

### Linux (Debian/Ubuntu)
```bash
sudo apt install build-essential cmake git libgl1-mesa-dev xorg-dev
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
./build/iron_arsenal
```
If GLFW 3.3+ is already installed (`libglfw3-dev`), CMake uses it. GLFW is built for X11 only
by default, which also works under XWayland. Add `-DGLFW_BUILD_WAYLAND=ON` for native Wayland.

## How to play

| Input | Action |
|---|---|
| WASD / arrows / middle-drag | pan |
| Mouse wheel | zoom (towards the cursor) |
| Q / E, or Shift + middle-drag | rotate the camera |
| PageUp / PageDown, or Shift + middle-drag up/down | tilt the camera |
| Home | reset the view |
| Left click / drag | select building or unit / box-select units |
| Right click | move selected units (cancels the build tool). Infantry clicked next to cover takes cover there |
| Right drag | move and face the way you drag (the arrow and everyone's places are shown while you drag) |
| Ctrl + right click | just move, even next to cover |
| G / V | selected infantry: dig foxholes / take cover |
| R | rotate placement (or the selected belt) |
| X / C / T / Esc | bulldoze / empty belts / set rally point / cancel |
| Space, 1, 2, 3 | pause, 1x, 2x, 4x speed |
| F1 | help |

**Production chain**

```
Train ─► Unloading platform ─► belts
Iron ore + Coal ─► Blast furnace ─► Steel
Steel ─► Rolling mill ─► Plate ─► Bending press ─► Hull sections
Steel (+coal) ─► Foundry ─► Turret castings / Track links
Steel ─► Machine shop ─► Mechanical parts / Rifle barrels
Timber ─► Woodshop ─► Rifle stocks
Barrel + stock ─► Small arms workshop ─► Carbines (1+1) / AT rifles (3 barrels + 1 stock)
                                          MGs (2 barrels + mech parts + stock) ─► HQ armory ─► recruit
Steel + Rubber ─► Wheel shop ─► Road wheels
Mech parts + Steel ─► Engine works ─► Engines
Steel + Mech parts ─► Gun works ─► Gun barrels (tier I-V, unlocked by surviving waves)
All parts ─► Assembly hall (selected design) ─► vehicle drives to the rally point
```

- Belts pointing **into** a machine feed it. Belts leading **away** take its output.
- **Belts have two lanes**, like Factorio, so one belt can carry two products, one on each side:
  - Straight on and round a corner, an item keeps its lane.
  - A belt joining another **from the side** puts everything on the **near lane**. So feed coal in from
    one side and ore from the other, and the main belt carries coal on one lane and ore on the other.
    (A belt meeting the *end* of another, with nothing behind it, is just a corner.)
  - An inserter beside a belt drops onto the **far lane**. Inserters pick from either lane.
  - A machine putting out onto a belt fills both lanes.
- **Emptying belts**: the *Clear belts* tool (C) empties every belt you click or drag over, and
  Shift+click empties the whole connected line. The inspector of a selected belt shows both lanes and has
  *Empty belt* and *Empty whole line* buttons. *Empty ALL belts* is under Tools. The items go back to the
  HQ warehouse, nothing is lost.
- Inserters move only items the target can use, so a mixed main belt works.
- Machines need **workers** (Labour window). Too few workers slow every machine down.
- Each line gains **production efficiency** with practice (60% up to 100%). Changing the recipe resets it.
- The HQ is also your **warehouse**: anything belted in is stocked, and inserters next to it can feed
  machines from that stock. Each machine has an **HQ stock limit** (inspector slider) and pauses when the
  HQ already holds that many of its product, so lines don't overproduce.
- **Trains window**: order wagons of ore, coal, timber, rubber, or imported engines and gun barrels.
  A *standing order* resupplies only the cargo whose platforms are down to a third full. Cargo the
  platforms can't take is sent back and refunded.
- **Armory**: recruit any squad you designed (each line shows its men, weapons and cost, and whether the
  weapons are in stock), buy trucks (they tow AT guns), sell surplus (at a loss, so it isn't a money
  machine). New squads each take their own place around the rally point.
- **Orders you can see**: a right-click drops a marker at each unit's destination (a ring closing in, and
  chevrons pointing along the heading). Selected units show a dashed path, and selected squads show
  where every man will stand. Selection rings change colour: yellow normal, blue in cover, orange dug in.
- **Dig foxholes (G)**: each man digs a foxhole where he stands, which takes about 20 s (faster with
  every man at his hole). A finished foxhole stops about 60% of the hits on its man and keeps him hidden
  like a trench until he fires. The holes stay when the squad moves on, and another squad can reuse them.
- **Take cover (V)**, as in Call to Arms: each man runs to the nearest rock, ruined wall, hedge, tree,
  stump, crater, wreck or empty foxhole within about 4 tiles. He gets down on the side away from the
  enemy, and the squad faces the threat. Cover works against fire from the far side (a wall 65%,
  a wreck 75%, a hedge 35%). From the flank the men are only lying low (30%). With no cover nearby
  they go prone. Right-clicking next to cover (blue shields appear under the cursor) sends the squad
  straight into it. Squads in foxholes or cover hold their position and don't wander after targets.
- **Split and merge squads**: select one rifle squad and press *Split squad* in the inspector, and half the
  men form a second squad that moves out to the flank. Select several rifle squads and press *Merge squads*
  to join them (at most 10 men in a squad).

**Economy.** State funding is 220/min plus 20 for every wave survived. Each repelled wave pays a bonus
(250 + 100 × wave). Upkeep per minute: workers 2, soldiers 1 per man, trucks 2, AT guns 5, vehicles 8.
At zero funds unpaid workers slow to half speed, so an army can't outgrow its economy.

**Waves.** Intel shows the next wave's composition and countdown (first at 7:00, then every 5:30).
The enemy keeps to its schedule: a wave you haven't finished off is still fighting when the next
arrives. Armour enters from wave 3 (armoured car), rifles can't hurt it, so have AT rifle teams
ready, then AT guns. Each repelled wave unlocks tech (bigger guns, half-tracks, medium/heavy hulls,
torsion bars, cast turrets, wide tracks).
- **Design Bureau: build anything, by drag and drop.** Every tank, armoured car, half-track and AT gun
  is a blueprint drawn in three orthographic views (side, front, top) beside a live 3D view (x-ray shows
  the parts inside). You don't pick from lists: everything you fit comes from the **palette** on the left
  and is dragged onto the drawings.
  - **Start from nothing.** *+ Vehicle* gives a bare 4 m box hull with 10 mm plates and nothing else: no
    wheels, engine, crew or gun. *+ AT gun* gives a bare gun carriage. *+ Example* adds an early tank that
    is already built (a **Panzer II** for Germany, a **T-26** for the Soviet Union) to study or take apart.
    *Duplicate* copies a design. A new game starts with an AT gun and the example tank.
  - **The palette** has Crew, Weapons (machine gun, guns I–V, no gun), Engine and modules, Wheels and
    tracks, Turret and roof, and Armour plate. While you drag, a ghost shows where the item lands and a
    yellow label says what it will do ("mount it for the gunner", "-> front plate"). Clicking an item fits
    it in the first free spot. Locked items are greyed out (their tooltip says what unlocks them) and
    fitted ones are green. Right-click a part or wheel on the drawing to take it off. A drop that can't work
    changes nothing, and the status line says why.
  - **A machine gun needs a man.** The MG 34 / DT is a part like any other, and it only fires with a
    crewman within 30 cm of it. Drop it on a crewman and it mounts in front of him (a ball mount), beside
    him, or on a pintle on the roof. Drop a crewman on an unmanned MG and he takes it over. One man serves
    one gun. The Stats tab says "1 of 2 machine guns manned", unmanned guns get a red outline, and in
    battle a gun falls silent when its man is killed. *Mount a machine gun for him* in the Selected tab
    does the same for a selected crewman. Each MG fitted takes one MG from the armory.
  - **Wheels, tyres and tracks, in any mix.** There are five wheel types: small bogie pairs, big Christie
    wheels, plain road wheels, interleaved wheels and **rubber tyres**. Drop them anywhere along the bottom
    of the hull, and drop one on another to swap it.
    - Tracks are a palette item too. *No tracks* makes a wheeled vehicle, so a gun on four car wheels is
      allowed if the wheels can carry it.
    - Put tyres in front of tracked road wheels and you have a half-track: the track wraps only the road
      wheels.
    - On the same engine, wheels are 30% faster than tracks, but they aim worse on the move and sink when
      overloaded (the ground pressure limit for tyres is 2.5 kg/cm²).
    - A tyre that is shot off slows the vehicle. Tyres add only 6 mm in front of the lower hull, against
      14–30 mm for steel road wheels.
    - Return rollers need tracks. Suspension (leaf springs, Christie, torsion bars) is dragged on as well.
  - **Armour thickness.** The *Armour plate* group has thickness chips from 5 to 150 mm.
    - Drop a chip on a plate to set that plate. Drop it inside the hull or turret outline to set every
      plate of that body (roof and floor plates stop at 60 mm).
    - Clicking a plate opens the **Selected** tab with sliders for its thickness and slope.
    - For an AT gun, the chips (0–20 mm) set the shield.
  - **The hull and turret are free-form.** The SIDE view edits their side outline, the FRONT view their
    cross-section (mirrored left and right; a step in it makes sponsons over the tracks, a bevel a
    chamfered edge). The solid is everything inside the outline, as wide as the cross-section at that height.
    - Drag a white corner to move it. A move that would make plates cross is refused (the status line says why).
    - Drag the small dot in the middle of a plate to add a corner there (or double-click the plate),
      as many as you like: stepped noses, notches, bustles, undercuts, any number of facets.
    - Right-click a corner to remove it.
    - Mouse wheel zooms the drawings at the cursor, the middle button pans them, *Fit* resets them.
      Tick *Snap* for 5 cm steps. The Vehicle tab also has sliders that scale the hull and turret.
  - **Every plate is separate**: click a coloured edge (or its dot) to select it, then set its thickness
    and its slope (from upright). The colour shows the thickness (thin = red, thick = green) and each plate
    is labelled `mm/angle`. *Same thickness for every …* copies it to the plates doing the same job.
  - **Running gear**: up to 16 wheels a side, plus 0 to 6 return rollers on tracked vehicles. Drag a wheel
    along the hull to move it. *Space the wheels evenly* is in the Vehicle tab. The diamond sets the height of
    the tracks or wheel arches, and the round knob sets the gun height (or tick *Automatic gun height*).
  - **What things cost.** Upright and flat plates are plain rolled plate. A sloped plate needs bevelled
    edges and angled welds: up to 3× the hull-section work per tonne, plus build time and money that grow
    with its size. Every plate past a simple box adds welding too, but a cast turret costs the same
    whatever its shape. The bottom line of the Design Bureau shows the resources one vehicle needs,
    with build time and money, on the right next to *Ready for production* (hover it for HQ stock).
  - **Road wheels are worth more than the minimum.** Each wheel carries part of the weight: more wheels mean
    a smoother ride (faster over ground, much steadier aim on the move, 50–70% of standing accuracy),
    and more of the lower hull hidden behind steel wheels (shells that hit a wheel meet +14 to +30 mm).
    A wheel can be shot off; lose 40% of one side's wheels and the track comes off. But every wheel adds
    weight and parts, so past 6–8 a side the extra weight starts to slow the tank down.
  - **Seats and modules**: drag driver, gunner, loader, commander, radio operator, passenger
    seats, engine, transmission, fuel tanks, ammo racks and the radio set from the palette into any view.
    Drag to move, right-click to remove, Ctrl+Z undoes.
    A part with a red outline doesn't fit: it is outside the armour, overlaps another part or the gun
    breech, or is in the wrong place (the gunner and loader belong in the turret, the driver in the hull).
  - Welded or cast turret, casemate (no turret: the gun goes through the glacis), open-top hulls.
    The turret ring has to be big enough for the gun and the breech has to fit inside.
  - AT guns: place the crew around the gun, and choose the carriage (2 or 4 wheels, split or single trail) and the
    shield. Crew behind the shield are protected.
  - Half-tracks carry passenger seats: the squad dismounts at the rally point.
  - **Layout matters in battle.** A shell that penetrates travels on through the vehicle (APHE and
    APCBC burst inside) and hits what is on its path: dead crew are replaced by the others (a short
    stun, slower reload without a loader, worse spotting without a commander); an ammo rack can
    detonate; fuel tanks and the engine can catch fire; an engine or transmission hit immobilises.
    With fewer than two crew left the vehicle is knocked out. Open-top crews can be shot by rifles.
  - *Auto-arrange interior* re-places every seat and module sensibly, and machine guns go back beside a
    crewman. The Stats tab shows weight, speed, ground pressure, suspension load, the bill of materials
    and any reason the design can't be built yet.
- **Squad designer** (the *Infantry squads* page of the Design Bureau, or *Design squads...* in the
  Armory).
  - Drag soldiers (rifleman, machine gunner, anti-tank rifleman) onto a formation grid with 25 cm steps,
    then drag weapons onto the men to swap what they carry. Forward is up, and the first man is the leader.
  - A squad has up to 10 men. Drag a man to move him, right-click him to take him out.
  - The men keep those places when the squad moves, and shots come from the men who carry each weapon.
  - If an MG gunner or AT rifleman falls, a rifleman picks up his weapon.
  - Cost: 10 + 10 per man, +40 per MG and +30 per AT rifle. Each man takes his weapon from the armory.
  - A new game comes with three squad designs: a rifle squad, an MG team and an AT rifle team.
- **Armour model (War Thunder style).** Every hull and turret face has a thickness *and* a slope.
  A shell hitting a face meets a compound angle (plate slope combined with the angle of attack),
  so the armour it must go through is thicker than the plate.
  - Shell types change this: APCBC normalises (turns into the plate) a few degrees.
  - A shell much wider than the plate overmatches it and ignores the slope.
  - At steep angles shells ricochet.
  - Penetration drops with range, except for HEAT.
  - So a 30 mm plate at 60° (60 mm along the shot, and many bounces) beats a flat 40 mm plate.
  - Which face gets hit depends on how the target is angled, and turret hits are rolled
    separately. Floating text reports *Penetrated / Ricochet / No pen* with the numbers.

  In the Design Bureau each selected plate shows its line-of-sight thickness and a table of what each
  enemy gun does to it head-on and angled 30°. Sloped plates weigh more
  per mm, but buy far more protection per tonne. Flanking still matters.
  Trenches protect infantry and gun crews. AT guns, and infantry in trenches, stay **concealed**
  (spotted only at about half range) until they move or fire. Idle defenders hold their post and only
  step a few tiles out to engage; dug-in troops never leave their trench.

**Interface.** The UI uses Roboto (embedded in the exe) and scales with the window: 100% at 1600×900,
bigger when the window is bigger (maximised on a 1440p screen it is 160%), down to 75% for small windows.

## Multiplayer (versus)

**Connecting.** One player hosts, the other joins. Nothing goes through a server of ours:
1. **Host:** *Multiplayer* → choose your side → *Host a game*. After a moment an invitation code appears
   (`IA1-...`, about 65 characters). Click *Copy code* and send it to the other player by any chat.
2. **Guest:** *Multiplayer* → *Join a game* → paste the invitation code → *Join*. A reply code appears;
   copy it and send it back.
3. **Host:** paste the reply code → *Connect*. The battle starts as soon as the two games reach each other
   (usually within a second or two). The guest plays the other side.

Codes ignore spaces, line breaks and case, so it doesn't matter how the chat wraps them, and a mistyped code
is refused with a clear message. If Windows asks whether Iron Arsenal may use the network, allow it.

**How it works.** The codes carry each computer's addresses (its home network address and its public
internet address). To learn its public address, the game asks a public STUN server (Google's
`stun.l.google.com:19302`) once; that server sees only the request, never the game. Then both games send
packets to each other at the same time, which opens a path through both home routers (UDP hole punching,
the ICE standard, via libjuice). No port forwarding is needed. On top of that runs a reliable, ordered
message channel that resends lost packets.

Both computers run the whole battle. Every order you give (build, rotate, recruit, move, research, a new
design...) is sent to the other game and carried out on both at the same simulation step, a fraction of a
second after you give it (the delay is set from the ping when the battle starts and shown in the top bar's
tooltip). Every second the two games compare a fingerprint of the whole battle, so if they ever drifted
apart you would see an *Out of step* message (and a `desync_side*.log` to send in) instead of two
different battles.

**What is different from single player.**
- The map is 160 tiles wide: your factory on one side, theirs on the other, turned round so both start with
  the same ground. You may only build on your own half. The road runs between the two front lines.
- There are no enemy waves. The ministry still sends money on the waves' timetable (first after 7 minutes,
  then every 5½), to both players, and the state funding grows a little each time.
- New weapons come from **research** (the *Research* window): half-tracks, medium and heavy hulls and four
  bigger guns, each paid with money and taking a minute or two. One project at a time.
- Space or the *Pause* button pauses for both players; either can resume. There is no 2x/4x speed.
- *Give up* ends the battle and the other player wins.

**Limits.**
- Both players need the same version of the game, built for the same system (Windows with Windows,
  Linux with Linux). The game checks this when it connects. Different systems round some calculations
  differently, which would split the battle.
- If **both** players are behind strict routers (some mobile networks, carrier-grade NAT, office firewalls),
  a direct connection may be impossible; the lobby then says it could not connect. One player on a normal
  home connection is usually enough. Players on the same home network always connect.
- If the other computer stops answering for 15 seconds, the game reports the connection lost.

## Source layout

| File | Contents |
|---|---|
| `src/defs.*` | items, buildings, recipes, weapons, blueprint data model, enemy roster |
| `src/blueprint.cpp` | blueprint geometry, part placement rules, design stats, presets |
| `src/designer.cpp` | the Design Bureau editor (views, handles, the drag-and-drop palette) |
| `src/squads.cpp` | infantry squad designs and the squad designer page |
| `src/game.*` | factory simulation, trains, economy, waves |
| `src/battle.cpp` | units, targeting, ballistics, shell paths through crew and modules |
| `src/render.*` | batched OpenGL 1.1 renderer (depth buffer, per-texture batches), perspective camera, mesh helpers; with realistic graphics it hands the world's triangles (with their world positions) to `realistic.cpp` and keeps only the screen overlays |
| `src/realistic.*` | realistic graphics: shadow map, ambient occlusion, HDR scene with photo materials and sky light, bloom and tone mapping (OpenGL 3.3 shaders) |
| `src/gl3.h` | the OpenGL 3.3 functions the realistic renderer loads at startup |
| `assets/` | the photo textures and the HDR sky of the realistic graphics (CC0, `assets/CREDITS.md`) |
| `src/tex.cpp` | procedural textures (grass, brick, camouflage, tracks, smoke...) |
| `src/models.*` | 3D models: tanks, half-tracks, armoured cars, AT guns, trucks, soldiers, the train |
| `src/draw.cpp` | world drawing: sky, ground, countryside, battlefield props, buildings, units, effects, 3D design preview |
| `src/ui.cpp` | Dear ImGui interface |
| `src/main.cpp` | window, input, main loop |
| `src/lang.*` | languages: `tr()` looks up the Polish text of an English one (`trf` formats, `trn` counts with Polish plurals) |
| `src/lang/pl_*.inc` | the Polish texts, one table per part of the game |
| `tools/lang_check.py` | checks the tables: every translated text has an entry, the same `%d`/`%s`, three plural forms |
| `src/cmd.*` | a player's orders as small messages (everything a player does goes through `Game::exec`), the state fingerprint |
| `src/lockstep.h` | multiplayer: both games run the same orders at the same simulation step |
| `src/versus.cpp` | multiplayer: the session, the lobby, the research window, the Design Bureau's drafts |
| `src/net.*` | the direct link between two games: codes, UDP hole punching (libjuice), reliable messages |
| `src/autotest.cpp` | test modes, see below |

## Test modes

All of these write a log (and some screenshots) into `<dir>`. They use realistic graphics at *High*; add
`--classic` for the classic look or `--quality low|medium|high`. They always run in English; add `--lang pl` (for
example `iron_arsenal --gallery <dir> --lang pl`) to run them in Polish, which also writes
`lang_missing.log`, listing every text that was shown with no Polish translation.

- `iron_arsenal --uitour <dir>`: one screenshot of every window in turn:
  - the main menu, the help, intel, options, armory, trains and labour windows;
  - the building and squad inspectors;
  - the Design Bureau (vehicle, AT gun and squad pages);
  - a battle, the pause line, and the victory and defeat screens.

  It is mostly for checking a translation.

- `iron_arsenal --autotest <dir>`: scripted self-test of building, belts, trains, assembly, a first battle,
  splitting and merging a squad, and screenshots from several camera angles, close-ups of the ground, and four
  random battlefields seen from above (their scouts' reports and contents go into `autotest.log`). The tests
  all play on one fixed battlefield seed so their results can be compared run to run.
- `iron_arsenal --bench <dir>`: frame times from three camera views (the factory, a village, the whole
  map from far away), with the classic graphics and each realistic quality, into `bench.log`. On a PC with a
  Ryzen 5 5500 and a Radeon RX 6600 at 1600×900:

  | View | Classic | Low | Medium | High |
  |---|---|---|---|---|
  | factory | 66 fps | 110 fps | 110 fps | 111 fps |
  | village | 43 fps | 70 fps | 70 fps | 70 fps |
  | whole map | 20 fps | 33 fps | 33 fps | 33 fps |

  The realistic graphics are faster than the classic ones, because the graphics card draws the shadows that
  the classic renderer builds on the processor. Building the scene's triangles on the processor is what
  limits both, mostly when zoomed far out.
- `iron_arsenal --duel <dir> [su]`: 13 combat scenarios × 12 trials each, reporting win rates and how many
  hits on armour penetrated, ricocheted or failed to penetrate (combat balance; `su` plays the Soviet side).
- `iron_arsenal --gallery <dir>`: close-up screenshots of every vehicle, gun, soldier pose, the train and the
  Design Bureau, plus a check of every preset design (weight, speed, errors) in `gallery.log`, a cost
  comparison of upright and sloped plates and of every wheel type and count, and a scripted editing session
  in the Design Bureau with a made-up mouse (drag, add and remove corners, wheels, zoom).
  - It also runs a **build-by-hand test** that uses only palette drops on blank designs:
    - a car on four tyres with a manned MG, and a half-track with tyres in front;
    - an MG left unmanned, then a radio operator dropped onto it;
    - an AT gun built from scratch;
    - drops that must be refused;
    - the new vehicles spawned in battle;
    - a designed squad recruited, which checks its weapons, cost and stock.
- `iron_arsenal --playtest <dir> [su]`: a bot plays a whole game as Germany (or the Soviet Union with `su`)
  with a sensible build order and logs economy, production and every wave. Both factions currently
  survive 14 waves or more: riflemen in trenches hold waves 1–2, AT rifles waves 3–4, and AT guns arrive around
  wave 5. With the armour model about a quarter of AT-rifle hits on a light tank ricochet, so the AT rifle
  has 40 mm penetration and 20 damage per penetrating hit (3 AT rifle teams beat a light tank ~7/12).

- `iron_arsenal --mptest <dir>`: multiplayer in one process. Two versus games are joined by a pretend
  network that delays packets by 30–70 ms (sometimes 300 ms) and freezes each game now and then; a bot on
  each side builds the playtest factory, researches, recruits, attacks, digs in, splits and merges squads and
  edits designs, all through orders. The test compares the two games after **every** tick (a whole battle, about
  17,000 ticks), checks the game keeps pace with the clock, and checks that a deliberate one-coin difference
  is caught within a second. It also checks that designs and orders survive the trip through the wire, and
  that the two halves of the map mirror each other. Screenshots: both players' home views and the middle.
- `iron_arsenal --mpnet host <dir>` and `iron_arsenal --mpnet join <dir>` (start both at once, same `<dir>`):
  the real thing between two processes: the codes (swapped through files), the direct link, the version check,
  and three minutes of bot play over the network, with the games' own fingerprint check. Each writes `PASS` or
  `FAIL` to `mpnet_host.log` / `mpnet_join.log`.
- `iron_arsenal --nettest host|join <dir> [--loss N]` (both at once) and `--nettest codes <dir>`: the network
  link alone: 3000 messages each way with N% of packets dropped, and every kind of bad code refused.

**Adding or changing a text.**
1. Wrap it in `tr("...")`, or `trf` / `trn` (window titles: `trw`, table literals: `N_`).
2. Add `{"English", "Polski"},` to the matching `src/lang/pl_*.inc` table.
3. Run `python tools/lang_check.py`. It lists texts with no translation, entries whose `%` placeholders don't
   match the English, and English text still shown without `tr()`.
