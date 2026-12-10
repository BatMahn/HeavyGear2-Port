# Heavy Gear II - native port

https://github.com/BatMahn/HeavyGear2-Port - by [BatMahn](https://github.com/BatMahn)

A native port of **Heavy Gear II** (Activision, 1999) for modern macOS, Linux and Windows, rebuilt from the original
`hg2sim.dll` / `shell.dll` by reverse engineering. C++17 with SDL3 (GPU API: Metal, Vulkan, Direct3D 12).

No game data is included. You need your own copy of Heavy Gear II (see "Setting up the game folder": no
installation needed).

See [CHANGELOG.md](CHANGELOG.md) for what each release changed.

## Status (v0.32.1)

This release fixes single-player mission triggers, squad and patrol behavior, projectile guidance, dialog timing,
and save reliability. Graphics Options also restores the trilinear filtering switch for terrain and models.

The game now starts in the original shell, drawn from the game's own layouts and artwork:

- **Main menu**, single-player menu, **game options** (sound volumes, special effects / window mode, controls and
  mouse settings) and the **credits** roll.
- **Campaign**: register a pilot (name and one of the Black Talon chassis), new game / continue / load game, mission
  briefings with the SATCOM video (press play), **squad detail** (pick your squad mates
  from the pilots the mission allows, with their bios; pilots killed in action stay dead), **modify gear** (your
  chassis' variants, and refit any hardpoint with a weapon stock gears carry there), launch, **debriefing** (the mission's success / failure / alternate texts,
  kills, accuracy, casualties, time) and on to the next mission by the briefings' own mission order. Autosaves at
  every launch and return, as the original did.
- **Historical** missions and **training** missions, each with their briefings; historical missions let you choose any
  chassis and variant and a squad of four.
- **Instant action**: your gear and up to four squad mates against up to five enemy gears, 1–10 waves, any of the
  15 arenas. The setup saves the arena, roster, waves and gear choices between sessions.
- Squad mates fly in formation behind you and fight what comes close; scripts address them as the mission's squad.
- `Esc` in a mission pauses: resume, abort (back to the debriefing) or quit.
- Settings and pilots are saved in your user folder (`~/.local/share/BatMahn/HG2Port` on Linux,
  `~/Library/Application Support/BatMahn/HG2Port` on macOS, `%APPDATA%\BatMahn\HG2Port` on Windows).

- **Movies**: the title movie at start-up, the campaign's cut-scenes (intro, gate, flight, leaving, asteroid, outro)
  where the missions call for them, and the briefing videos — all Indeo 5, decoded by a copy of FFmpeg's Indeo 5
  decoder (`third_party/indeo5`, LGPL 2.1 or later). Any key or click skips; `--no-movies` turns them off. The
  full-screen movies are looked for in a `movies` folder next to the data folder (the CD's `Setup\movies`).

- **Threat values**: the gear lab shows each gear's threat (total, offence, defence, miscellaneous) computed the way
  `shell.dll` does it from the game's construction tables, and launch is refused when a gear or the squad goes over
  the mission's limits. Variants carry their own armour and fire control into the mission; the notes list each
  variant's perks and flaws.

- **Gear lab structure and perks & flaws**: armour, sensors, fire control and manoeuvre can be stepped up or down,
  and any perk or flaw switched on, off or to another level; the threat value follows, and so does the fight, using
  the original's rules (0.29): manoeuvre sets the turn rate (0.6 + 0.05 × rating); the sensor rating decides which
  sensors the gear carries (visual, ultrasonic, motion, magnetic, radar) and how strong they are; Reinforced Armor
  adds 20 per level to the facing it covers and Weak Facing halves it; Amphibious gears don't drown; Zero-G Movement
  lets a gear survive vacuum; criticals knock out sensors, ECM and other systems.
- **Squad commands** (the original's six, Ctrl+T / D / S / R / A / G): attack my target, defend my target, hold
  ground, regroup, fire at will, go to the selected nav point. "My target" is your current target (T / Y cycle, R at
  the reticle, E nearest enemy), bracketed on the HUD.
- **Sensors and ECM** (0.29, the original's model): each sensor tests a contact's concealment (standing 0.15,
  kneeling 0.25, prone 0.4, plus Stealth, halved while the contact's own sensors are active) and raises its signal;
  near misses and hits give a shooter away. The radar scope shows detected contacts within its current range. In
  single-player, `R` can also select a visible target directly under the crosshair. `A` switches your sensors between
  active and passive. `Ctrl+E` switches on
  ECM, which jams radars inside its field (150–750 m by level) unless their ECCM holds. A jammed radar loses its
  target and guided missiles stop homing.
- **AI**: there is no random scatter; each unit's fire control caps the share of its shots that hit, and past that
  it shoots high, as the original. The campaign pilot's difficulty never reached the original's simulation, so it
  doesn't in the port either.
- **Original AI tactics** (0.19): units now run the original tactic objects' state machines, decoded from
  `hg2sim.dll` — GearCombat1/2/3, the flank family, hand-to-hand, stand-and-shoot, turret and tank attacks,
  run-away, HuntUser/HuntTarget re-planning, patrol / free-range wandering round home, pursue and hold-ground —
  with the tactic table's per-class choice when a script doesn't name one, and the original order kinds (MOVETO,
  TURNTO, STAND, FIREWPN volleys) executed by the gear.
- **AI, 0.20**: squad mates use the original SquadMateFollow / Defend / Guard rules, `AssignPath` paths are walked
  the way PathFollow1/2 do (up and down the path at random, or round it in turn), and units plan a route round
  buildings, cliffs and lava when the straight line is blocked or they get stuck.
- **AI, 0.21**: PathFollow2 units keep to their path in a fight (shooting on the move, closing node by node);
  `ActivateFreeRange` radii are used; Hold / Go To use the original guard rule; moves give up after 5 s without
  progress like the original's path follower; patrolling units no longer doze off out of sight; braked units
  don't re-plan.
- **AI, 0.22**: route planning now follows the original pathfinder: a 4 m grid, squared step costs with height and
  water penalties, a 2048-node budget with partial paths to the nearest reachable point, 2 m straight-line checks.
  The build workflow has a "Run workflow" button.
- **0.27**: weapon trails, explosions, sparks and muzzle flashes from the original's effect tables (by ammo class and
  surface); lava and other surfaces parsed fully again (D01's lava burns); the user's gear walks its scripted path in
  intros (S1J); dropships, VTOLs, maglev trains and elevators follow their routes; a sweep of all 84 missions with
  missing names fixed; the CRT movie filter has screen curvature, beam-width scanlines, glow, an aperture grille and a
  bezel, and the interlaced filter shows fields at twice the movie rate.
- **0.26**: scripted cameras send the right end signal, so cut-scene mode (letterbox, hidden reticle) ends as in the
  original (S1J); the AI stands down for the whole cut-scene mode; turret weapon arcs with the original's sign and gun
  pitch limits; gear locomotion from the original (moved by the cycle's root motion at speed / stride, walk / run by
  speed with sync points), decoded ground physics (drive, resistance, traction cap, slope force) and per-cell terrain
  diagonals; artillery strikes as the original (MEMOG shells from 150 m, 200 damage within 30 m); editor markers and
  light icons hidden; jeeps / hovers don't block movement; SetSmoking, wind on particles and the idle torso sweep.
- **0.25**: every builtin the mission scripts call is bound (Kill, FullStop, GetUnitDistance, Position, Teleport onto
  a unit, ArtilleryStrike, Persistent, cinematic control, AutoIgnore / AutoAbort, AutoAim, SetWeaponConstraints);
  collision built from the drawn geometry (column boxes that follow overhangs, arches and dropships, trunk-only trees,
  no walls for no-collision objects and editor markers); the decoded slope rules (pathfinder 30°, Jeeps 20°, water
  depth = the unit's radius; gears slide off faces past ~37°); terrain tile edges no longer bleed.
- **0.24.3**: the system pointer is hidden (the game draws its own); reversed-Z depth and ground under the water
  lowered a little, so shorelines no longer shimmer; trees collide with their trunk and crown instead of one 19 m wide
  box (the invisible walls); foot dust is a small puff at the foot and fades near the camera.
- **0.24.2**: walk / run cycles loop over their real length (the sets end with a padding key that held the pose for
  ten frames, a stop in every stride); cracks between fine (5x5) and coarse (3x3) terrain tiles closed.
- **0.24.1**: the walk / run cycles' root motion (the body travels ~7 m through each cycle and snapped back) is now
  taken out of the pose, and the cycles play at the speed their stride gives, so feet plant instead of sliding; gears
  stand on the highest ground under their feet (and the ground follows the drawn terrain triangles), so they no
  longer sink into hillsides; the start-of-mission title uses the briefing's title (no more "none").
- **0.24**: rain drawn as thin motion-blurred streaks (denser, fainter, fading at the tail); video options in
  Options → Graphics: anti-aliasing (off / 2x / 4x / 8x MSAA), a movie filter (CRT scanlines and tube edges, or
  interlaced fields) and the movie screen (the original 4:3 frame, or filling the window); the game folder is picked
  with a folder dialog at first start.
- **0.23**: MOVETO's request flags decoded (gears wade anywhere; path nodes sit on the water surface); Life Support
  confirmed to have no effect in the original simulation (it only counts toward the threat value). The Windows build
  was cross-compiled again and runs a D01 skirmish under Wine.
- **Multiplayer** supports Deathmatch, Duelist, Steal the Beacon, Capture the Flag, and Strategic over the port's
  UDP protocol. From the Multiplayer screen, one pilot hosts on UDP port 47250. Other pilots use **Find LAN Games**
  or join by address. The host can name the game and set its player limit. The lobby lists the disc arenas
  available for the chosen mode. Players choose their own loadouts in **Modify Gear** and can chat in the lobby
  and during a match. Duelist supports Death, First Critical, and Time Limit
  for two pilots. Team modes offer automatic or manual assignments, team chat, and friendly fire. Strategic bases control
  resupply, repair, turret activity, tactical map access, and respawns. Use the same game data on both ends.
  From the command line, use `hg2 --host 2 --mission D01` and `hg2 --join <address> --gear "Black Mamba"`.
  The host can select `--duel death`, `--duel critical`, `--duel time`, `--beacon`, `--ctf`, or `--strategic`.
  Each pilot's machine simulates damage to its own gear. The host keeps score and decides match outcomes.

Engine fixes that came with the campaign: the script VM evaluated non-commutative operators (`-`, `/`, `<`, `>`, …)
with their operands swapped, which flipped countdowns and checks such as `UserAlive() > 0`; teams now start relaxed
(defcon 0) and grow alert from what they see and suffer, hold fire until then, units off-screen and over 300 m away
doze (`AutoSleep`), `FullBrake` holds a unit until it's ordered or attacked, and `HuntUser` units go for you.

What works in the missions:

- Reads the original data directly: `simpack.prj`/`hg2shell.prj` archives, LZB-compressed
  `Terrain\*.MR~` terrains (so a CD's `Setup\data` folder works without installing), `.M` models,
  `.XB` animation libraries, BMP/TGA textures and compiled `.ANN` missions.
- Renders any mission: terrain with its textures, sky dome, lava/water plane, fog and lighting
  from the mission, and every placed object. Gears are posed and animated from their `.XB` sets.
- SDL3 GPU renderer: Vulkan (Linux, Windows) and Metal (macOS).
- Your gear: the mission's player gear (from its definition: models, `.ECY`/`.XB` animations, walk/run speeds)
  is driven through the original `.ECY` animation state machine: walk, run, sidestep, kneel, go prone, crawl,
  jump (take-off / airborne / landing) and SMS skates. Cockpit (internal) and chase (external) views.
- Gears stand on top of objects (blocks, platforms) as well as terrain; the chase camera stays out of hills.
- Collision with buildings and other static objects (per-part boxes from the models).
- Weapons: all 200 entries of `MstrWpns.bin` decoded (fire rate, velocity, range, damage, ammo, sounds,
  models). Your loadout comes from the gear's hardpoints; projectiles and hitscan beams hit terrain,
  objects and units; impacts flash; units and vehicles can be destroyed.
- Unit AI driven by the mission scripts' brain settings: enemy / friendly / focus notify ranges, visibility,
  team alert level (defcon 0–5), `HuntUser` and other tactics, `CanTarget`, posture (`SetStandingMode`), skates,
  `Forward`/`Backward`, `PausePath`, `LookAt`, `Teleport`, `InstantDeath`, `AutoPilot`. Escort vehicles keep to their
  path and shoot on the move. Fighting follows the original tactic objects (0.19): see `docs/FORMATS.md`.
- The engine's unit events reach the scripts: damaged (2), destroyed (5), hit (11), hit by you (12), path end (13),
  enemy in/out of range (15/17), friend in/out (19/21), focus in/out (23/25), combat start/end (29/30).
  Every builtin any mission calls is now bound (weather, lights and fountains are accepted but not drawn yet).
- Particle effects from the game's own `Particle System` definitions (`.ped`/`.emt`/`.ptl`): weapon impacts,
  muzzle flashes, unit and turret explosions, foot dust.
- Screen fades (`BeginFade`), `SetWaterLevel`.
- Per-part damage from each gear's `Damage_Hierarchy`: hits land on the nearest part (head/sensors, torso, arms, legs)
  at the current pose. Arms come off with the weapons mounted on them, leg damage slows the gear, losing the sensor
  head blinds the radar (and halves an AI's detection range), and breaking the torso structure brings the gear down.
  Damaged gears smoke. Your HUD shows a damage diagram and warnings.
- Weapons fire from their hardpoint frames (`frm-hpN`) and the cockpit camera sits on the model's `frm-POV` eye frame.
- The original damage model (`FUN_10058fd0`/`FUN_10059240`): armour (Armor ×10) wears down 5/10/20 per light /
  medium / heavy hit, judged against the hit's damage (weapon Damages ×10 × the shooter's fire-control multiplier);
  medium and heavy hits roll criticals (drive, gyro, a weapon knocked out, or the gear destroyed), and a hit of six
  times the remaining armour destroys it. Buildings use their structure points; blast weapons hurt everything in their
  Collateral_Radius. Scripts get the original damage events 2/3/4. Damaged parts show the gear's damaged skin.
- Destroyed gears fall (the `.ECY` fall animations) and stay as wrecks; gears step when turning on the spot and the
  torso twists toward your aim.
- Unit generators (mission `FountainSystem` blocks) send reinforcements, `ActivateFountain` switches them;
  mission lights glow and `ActivateLight` switches them; `SetWeatherType`/`SetWeather` bring rain or snow.
- AI combat tactics: stand-and-shoot, drone rushes, hand-to-hand closing, gears circling at range, retreat when
  badly hurt, aim with lead and fire-control scatter.
- Sound objects from `Sounds.lst` (volumes, ranges, loops); buildings with looping sounds hum when you're near.
- Music: put your ripped CD tracks (`.mp3` or `.wav`) in a `music` folder inside the data folder (or pass
  `--music <folder>`); they play shuffled. `M` toggles music.
- Mission scripts now command units: `FollowPath`/`AssignPath` (mission paths, incl. Bezier segments, are decoded),
  `AutoSleep`, `ActivateUnit`, `SetSpeed`, `Attack`, `FullBrake`, `SetEnemyNotifyRange`, `SetUserControl`, `AutoBreak`.
- Sound: weapon fire, hits and explosions (positional), mission sounds and queued dialog from the game's WAVs.
- Mission UI from the scripts: objectives (`SetUserObjective`, with the mission's message file), nav checkpoints
  (`SetUserCheckpoint`, Select/Next/Prev/Kill) on the HUD and radar, centre-screen instructions (`RegisterString`),
  scripted camera flights (`ControlCamera`, letterboxed, `Space` skips), focus range triggers (`SetUnitFocus`),
  `GetUnitStatus` posture/view queries, `LockForwardStick`, `FlushDialog`, `SetHitpoints`, `Invincible`.
- The training mission T01 (Movement Systems Training) plays through its lessons: views, camera, postures, nav points.
- HUD: armour bar, weapon/ammo, speed, posture, view, aim reticle, 300 m radar with contacts and the selected nav point,
  objectives list, mission title.
- Footsteps from the gears' step sounds and a looping engine sound for your gear.
- Free-fly camera (F1 toggles).
- Mission script VM: the original compiled scripts (`Scripting/*.o`) load and run every tick — full instruction set,
  cross-script calls, events, timers, signals, and the math/vector/state/timer/unit-query builtins.
  `--verbose-scripts` logs each builtin a mission calls that isn't implemented yet.

Missions run start to finish where they rely on what's above; combat missions still use the provisional AI.
See the roadmap below.

## Building

### CMake (macOS, Linux, Windows)

```sh
cmake -B out -DCMAKE_BUILD_TYPE=Release -DHG2_FETCH_DEPS=ON   # downloads and builds SDL3 + zlib
cmake --build out --config Release
```

macOS builds a `Heavy Gear II.app`. Windows uses Direct3D 12 (DXIL shaders are built in) or Vulkan; macOS uses
Metal; Linux uses Vulkan. `.github/workflows/release.yml` builds all three on GitHub and attaches zips to a release
when you push a `v*` tag.

### Makefile (quick local builds)

Needs a C++17 compiler, SDL3 (3.2+), zlib and pkg-config.

```sh
# macOS
brew install sdl3 pkg-config
# Fedora
sudo dnf install SDL3-devel zlib-devel pkgconf
# Debian/Ubuntu (24.10+)
sudo apt install libsdl3-dev zlib1g-dev pkg-config

make hg2      # the game
make tools    # hg2extract (asset inspection)
```

Shaders are pre-compiled into `shaders/gen/` (SPIR-V, MSL and DXIL). To rebuild them after editing
`shaders/*.vert|frag`, install `glslangValidator` and `spirv-cross` (plus `dxc` for DXIL, `DXC=/path/to/dxc`) and run
`make shaders`.

## Setting up the game folder

The port needs the original game's files in one folder (called `HeavyGear2` below; any name and place will do).
**You don't need to install the game.** Heavy Gear II's installer is a 1999 InstallShield setup for Windows 95/98 that
expects DirectX 6; you can skip it. Everything the port reads is on the CD as plain files, and you copy them over by
hand.

    HeavyGear2/
      simpack.prj     REQUIRED  (CD: Setup\data\, 208 MB) the simulation archive: models, terrain, gears, sounds
      simpack.map     REQUIRED  (CD: Setup\data\) its index
      hg2shell.prj    REQUIRED  (CD: Setup\data\) the shell's databases (pilots, missions, weapons, perks)
      hg2shell.map    REQUIRED  (CD: Setup\data\)
      Mission\        REQUIRED  (CD: Setup\data\Mission\) the mission files
      Scripting\      REQUIRED  (CD: Setup\data\Scripting\) the compiled mission scripts
      Shell\          optional  (CD: Setup\data\Shell\movies\) the briefings' SATCOM movies
      Terrain\  Objects\  Textures\  Audio\  Particle System\
                      REQUIRED  (CD: Setup\data\) loose terrain, objects and effects
      MstrGear.bin  MstrWpns.bin  Sounds.lst  where
                      REQUIRED  (CD: Setup\data\) gear and weapon tables, sound list, search paths
      EUM_____.TTF  EUB_____.TTF  s017016d.ttf
                      REQUIRED  (CD: Setup\data\) the shell's fonts
      zip\zfs.zip     REQUIRED  (CD: Setup\zip\zfs.zip, 12 MB) the shell artwork the installer would have unpacked
      movies\         optional  (CD: Setup\movies\, 61 MB) the title movie and the campaign's cut-scenes
      music\          optional  the soundtrack as .mp3 or .wav (see "The music")

The simplest way: copy **all of `Setup\data\`** (293 MB) into `HeavyGear2`, then add `Setup\zip\` and
`Setup\movies\` as the `zip` and `movies` folders beside it. The programs and DLLs that come along (`Heavy Gear
2.exe`, `hg2sim.dll`, `shell.dll`, `anet2.dll` ...) aren't used, but they're harmless. File names are matched without
regard to case.

The port keeps its settings, pilots and saved games in your user folder (`~/Library/Application Support/BatMahn/HG2Port`
on macOS, `~/.local/share/BatMahn/HG2Port` on Linux, `%APPDATA%\BatMahn\HG2Port` on Windows), so the game folder
can be read-only.

### What's on the CD

The Heavy Gear II CD has `Setup\` (the installer and the game), `DIRECTX\` and `HELP\`. Inside
`Setup\`:

- `data\` is the game exactly as the installer lays it out on your hard drive. `data_e`, `data_f95` ... `data_s98`
  are the installer's language and Windows-version extras: not needed.
- `zip\zfs.zip` holds the shell's artwork (`Shell\shellart\*.zfs` in an installed game). The port reads it
  straight out of the zip; you don't need to unpack it.
- `movies\` holds the full-screen movies (`title`, `intro`, `gate`, `flight`, `leaving`, `asteroid`, `outro`).
  The mission briefings' SATCOM movies are in `data\Shell\movies\` and come along with `data`.
- Everything else (`setup.exe`, `*.ldl`, `DXMEDIA.exe`, `DIRECTX\`, `HELP\`) can be ignored.

### Copying the files (no installer)

Put the CD in the drive (or mount an image of it) and copy:

- **Windows:** with the CD in drive D:, in a Command Prompt:

      xcopy "D:\Setup\data\*.*" C:\Games\HeavyGear2\ /E /I
      xcopy "D:\Setup\zip\*.*" C:\Games\HeavyGear2\zip\ /E /I
      xcopy "D:\Setup\movies\*.*" C:\Games\HeavyGear2\movies\ /E /I

  (or do the same in File Explorer: the contents of `Setup\data` into `C:\Games\HeavyGear2`, then `Setup\zip` and
  `Setup\movies` into it as folders).
- **macOS:** the CD mounts under `/Volumes` (check its name with `ls /Volumes`; `HG2` below). In Terminal:

      mkdir -p ~/HeavyGear2
      cp -R /Volumes/HG2/Setup/data/ ~/HeavyGear2/
      cp -R /Volumes/HG2/Setup/zip ~/HeavyGear2/
      cp -R /Volumes/HG2/Setup/movies ~/HeavyGear2/

- **Linux:** mount the CD (or `sudo mount -o loop hg2.iso /mnt`) and

      mkdir -p ~/HeavyGear2
      cp -r /mnt/Setup/data/. ~/HeavyGear2/
      cp -r /mnt/Setup/zip /mnt/Setup/movies ~/HeavyGear2/

  (a real disc mounts under `/run/media/$USER/` or `/media/$USER/` with the disc's name).

If you only have an image (`.iso`, `.cue` + `.bin`, `.mds` + `.mdf`), mount it (Windows Explorer and macOS mount
`.iso` files with a double-click; other formats need a tool such as WinCDEmu, or `bchunk` to convert them) and copy
from it the same way.

**An existing installation works too:** point the port at the installed game's folder (the one with
`simpack.prj`; usually `C:\Program Files\Activision\Heavy Gear II`). It has the shell art already unpacked in
`Shell\shellart\`; its `movies` folder is found next to it. **Running straight from the CD** also works:
`--data D:\Setup\data` finds `Setup\zip` and `Setup\movies` beside it.

### The music

Heavy Gear II's soundtrack is CD audio: tracks 2-19 on the game CD, after the data track. The mission scripts cue
them by number (`redbk002` ... `redbk019`: mission start, combat, mission over). A disc image made as `.iso` holds only
the data, so rip the audio tracks from the CD (Music app with the MP3 encoder, XLD, Exact Audio Copy,
`cdparanoia -B 2-19`) and put them in a `music` folder inside the game folder, keeping the CD's track numbers in the
names:

    HeavyGear2/music/track02.mp3
    HeavyGear2/music/track03.mp3
    ...
    HeavyGear2/music/track19.mp3

Any name with the track number works (`02 - Title.mp3`, `Track 2.wav`). `.mp3` and `.wav` (16-bit PCM) are read;
`--music <folder>` points elsewhere. The cued track loops until the script cues another. A folder of files without
numbers plays shuffled instead. `M` toggles the music.

### The movies

The movies are Indeo 5 AVIs. The port has its own copy of FFmpeg's Indeo 5 decoder built in (`third_party/indeo5`),
so nothing else needs installing. Any key or click skips a movie; `--no-movies` turns them off.

### A finished folder

    HeavyGear2/
      simpack.prj  simpack.map  hg2shell.prj  hg2shell.map  MstrGear.bin  MstrWpns.bin  Sounds.lst  where
      EUM_____.TTF  EUB_____.TTF  s017016d.ttf
      Mission/  Scripting/  Shell/  Terrain/  Objects/  Textures/  Audio/  Particle System/
      zip/        zfs.zip
      movies/     title.avi  intro.avi  gate.avi  flight.avi  leaving.avi  asteroid.avi  outro.avi
      music/      your soundtrack rip (optional)
      (plus whatever else came along from Setup\data\: Heavy Gear 2.exe, the DLLs, Anet\ ... - harmless)

Then start the game. The first time, it asks for the game folder with your system's folder picker (pick
`HeavyGear2`, or the CD itself) and remembers it; to change it later, start with `--data <folder>` once. `--data`
and `HG2_DATA` still work and take precedence.

## Running

```sh
./build/hg2 --data ~/HeavyGear2
```

Without `--data` (or `HG2_DATA`) it looks for a `data` folder next to the program.

- `--mission NAME` — start any file in `Mission/` (D01…D13, M01…, H01…, S…, T…) directly, skipping the menus
- `--window 1600x1200`, `--fullscreen` (Alt-Enter toggles in the menus)
- `--shell SCREEN --screenshot out.png [--mouse x,y]` — render a shell screen offscreen (main, single, options,
  sound, graphics, controls, credits, pilots, load, missions:training, briefing:S01, squad:S01, gear:S01,
  debrief:S01:1, instant)
- `--squad N`, `--waves N` — squad mates / instant-action waves on a `--mission` run
- `--screenshot out.png [--cam x,y,z,yaw,pitch] [--size 1280x720] [--nofog]` — render one frame offscreen
- `--external` — start in the chase view (the default is the cockpit view, as in the original)
- Test helpers for offscreen runs: `--drive N` frames, `--nav-drive` (steer to the selected nav point),
  `--input 600:down,700:jump` (posture/jump/skates/view actions at given frames), `--side` (camera beside your gear);
  environment: `HG2_GOD=1` (invincible), `HG2_AIDBG=1` (unit dump), `HG2_FX="EXP_HG"` (effect ahead of you),
  `HG2_OBJY=1` (object-vs-terrain height check), `HG2_PATH=name` (path heights)
- `HG2_DATA` can be set instead of `--data`

Controls are the original's defaults (the shell's Reset Default set, `Shell\Bindings\Defaults.dft`), so the
training messages match; Options → Controls rebinds them (saved in `settings.cfg`). Movement is on the numeric pad as
in the original, so on a laptop without one, rebind movement there first:

Options → Controls accepts joystick axes, hats and buttons alongside keyboard and mouse input. Use Load to import
a disc profile from `Shell/Bindings` or load a custom profile. Save exports the current bindings and Accept applies them.
Vintage DirectInput controllers and modern SDL devices may order axes and buttons differently. Use Change Key
to rebind any control that your hardware reports differently.

| Action | Keys |
|---|---|
| Forward / back, turn | pad `8` `2` `4` `6` (held: full forward; turning alone drives at a crawl) |
| Sidestep | pad `7` / `9` |
| Roll while airborne in space | pad `1` / `3` |
| Throttle setting | `[` 1/3, `]` 2/3, `\` full, pad `+` / `-` up / down, `=` full stop, `Backspace` reverse |
| Crouch (stand → kneel → prone) / stand up | pad `/` / pad `*` |
| Jump, jump jets (gears with the perk) | pad `Enter` (or `Space`), pad `.` |
| SMS skates on/off (when stopped) | pad `0` (`Ins`) |
| Aim (the reticle, 30° left/right, 20° up/down), centre it | mouse, pad `5` |
| Fire, next weapon | left mouse button, right mouse button (`1`–`8` select a weapon) |
| Change hand weapon, pick up or drop weapon | Right Shift, `/` for pickup or drop in single-player |
| Select grenade, throw grenade | `B`, `G` |
| Aim targeting laser, update the ALPHA nav point | Hold `L`, then press `S` in single-player |
| Target under the reticle, next / previous, nearest enemy, nearest friendly | `R`, `T` / `Y`, `E`, `F` |
| Sensors active / passive, ECM on | `A`, `Ctrl`+`E` |
| Internal / external view | `Ctrl`+`C` |
| Rotate / tilt external camera, zoom | arrow keys, `Home` / `End` or mouse wheel |
| Cockpit imaging, sniper zoom in / out (Sniper Systems) | `I`, `Home` / `End` |
| Next nav point | `N` |
| Tactical map, mission objectives, quick squad orders | `Tab`, `O`, `C` in single-player |
| Squad commands | `Ctrl`+`T` attack my target, `Ctrl`+`D` defend my target, `Ctrl`+`S` hold ground, `Ctrl`+`R` regroup, `Ctrl`+`A` fire at will, `Ctrl`+`G` go to nav point |
| Radar zoom | `Z` |
| HUD display mode, HUD colour | `Ctrl`+`H`, `Alt`+`H` |
| Multiplayer scoreboard, public chat, team chat | `F1`, `F2`, `F3` |
| Skip camera flight | `Space` (or pad `Enter`) |
| Music on/off, toggle 4× sniper zoom | `M`, `V` |
| Simulation console | Backtick in single-player |
| Pause menu (resume / abort / quit) | `Esc` |

On the tactical map, click a checkpoint or a contact to select it. The squad panel can address the whole squad,
either fire team, or one squadmate. Set Nav Point lets you place a checkpoint. Right-click a checkpoint you placed
to remove it. Use Combat Settings to choose how the recipients engage and move in formation. In the cockpit, press
`C` and use the displayed number keys to choose a recipient and give an order.

In the simulation console, type `help` to list the available commands. Use `set all`, `set sfx`, `set voice`, or
`set audioTrack` followed by a number from 0 to 100 to adjust mission audio. `set mission 0`, `set mission 1`,
and `set mission 2` force success, partial success, and failure respectively. `self destruct engage` destroys
the player's gear.

`HG2_FREECAM=1`
starts a mission in a free camera for looking around (mouse look, `WASD`, `Space` / `Ctrl` up / down, `Shift` fast;
`F1` back to the gear and again).

`./build/hg2extract <datadir> scripts T01 60` runs a mission's scripts headless for 60 seconds and lists the
builtins it needed that aren't implemented yet.

`./build/hg2extract <datadir> check` parses every model, image, mission and terrain and reports failures.

## Roadmap

1. ~~Data layer: archives, terrain, models, animations, missions~~ (0.7 fixes the terrain axes: the `.MRM` grid's
   first axis is world Z — every mission's objects now sit on the ground, and Bezier mission paths are continuous)
2. ~~Renderer bring-up: terrain, sky, water, objects, posed gears~~
3. Definition files: ~~gear definitions (models, stats, hardpoints, sounds)~~; weapons, objects, `MstrGear.bin` / `MstrWpns.bin`
4. ~~`.ECY` animation state machine: locomotion, posture, jump, falls, turning on the spot, hit reactions~~
5. ~~Player gear: walk/run on terrain, chase camera, collision with objects, cockpit camera, HUD, torso twist~~
   (the original cockpit is the vector HUD; there is no cockpit bitmap art in the data)
6. ~~Weapons, projectiles, hits, particle effects, damage hierarchy, the original damage model and criticals,
   damaged skins, collateral damage, emitter rate / speed curves~~
7. ~~Mission script VM (`Scripting/*.o`), every builtin, unit events, brain settings, weather, lights, unit
   generators, terrain surfaces (lava damage), the tactic table and the original tactics' state machines~~
   (the MOVETO pathfinder's A* decoded in 0.22; the gears' slope / depth limits are estimates)
8. ~~Audio: WAV effects, dialog, footsteps, engine loop, EAR sound objects, music (your CD rips)~~
9. ~~Shell: menus, briefings, squad and gear selection, debriefings, campaign flow and saves, historical, training,
   instant action (`shell.dll`, `hg2shell.prj`, `*.zfs`), movies (Indeo 5), gear lab weapon refits, threat values and
   mission threat limits, structure and perks & flaws editing, multiplayer (the port's own protocol)~~
10. ~~Windows Direct3D 12 shaders (DXIL), release builds~~ (CI builds; the Windows build has been cross-compiled with
    MinGW and run under Wine with Vulkan — shell, missions and a network match against the Linux build — but not yet
    on real Windows or Mac hardware)

## Layout

- `src/core` — file system (archives, `where` search paths, LZB), binary readers, math
- `src/assets` — decoders for models, terrain, images, animations, missions
- `src/render` — SDL_GPU renderer
- `src/script` — mission script VM and builtins
- `src/game` — scene / game code; `session.cpp` runs one mission with the shell's choices
- `src/shell` — the shell: LDL layouts, UI, shell databases, screens and the campaign
- `docs/FORMATS.md` — reverse-engineering notes for every format, with the engine functions they come from
- `tools/` — `hg2extract`, plus Python reference decoders in `tools/re/`

## Third-party code

- `third_party/stb_truetype.h` — public domain / MIT (Sean Barrett).
- `third_party/indeo5/` — the Indeo 5 video decoder from FFmpeg n6.1, LGPL 2.1 or later
  (`third_party/indeo5/COPYING.LGPLv2.1`); it is built as its own static library (`indeo5`) and can be replaced.

## Legal

Heavy Gear is a trademark of Dream Pod 9; Heavy Gear II is (c) 1999 Activision. The game's data is theirs: this
repository ships none of it, and you need your own copy of the game.

## Credits

Port by BatMahn (https://github.com/BatMahn).
