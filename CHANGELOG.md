# Changelog

Heavy Gear II native port - https://github.com/BatMahn/HeavyGear2-Port

Each release's source and the macOS / Linux / Windows builds are on the GitHub releases page. No game data is ever
included: you need your own copy of Heavy Gear II (see the README's "Setting up the game folder").

## 0.33.0 - 2026-12-12

- Restored the disc's mission loading emblem. Its blue lightning bolt fills from left to right during a
  2.5-second loading screen for single-player missions.
- Instant Action puts the player and opposition on their original teams and uses each team's spawn points.
  Enemy gears can pursue low-signal contacts and prioritize exposed targets.
- Squadmates stop shooting on Hold Fire even when they already have an Attack order.
- Multiplayer arena starts and respawns use the arena's placed headings.
- Multiplayer preserves a refit that removes every mounted weapon through the lobby, launch, and respawn.
- Reinforcements discard old script focus references when a unit is recycled. The tanks in Rendezvous with
  Colesto now activate when approached at the original distance.
- Pseudo Gommorrah detects the selected target and advances its targeting lesson. Scripted observers can
  report seeing or losing their focus target again.
- Selecting the mission target triggers the original discovery dialogue in S01 and unlocks the APC objectives in S17.
- Reaching a scripted checkpoint advances the original patrol sequence in S07 and sends the arrival signals in S08.
- Wingmen can trigger the authored proximity events that watch for any member of the player's squad.
- Escorts can fire while following scripted routes when the mission orders them to.
- Recycled Frames count toward the final objective in S30, so it can complete after the replacements are destroyed.
- Scripted teleports use the authored facing, including the asteroid bomb's tilt in S37, and clear prior momentum.
- Scripted cameras use the authored path speeds and honor explicit time limits.
- Fire Support Tactical and Terrain Tactical alert nearby guards when their communications buildings take damage.
- Fire Support Tactical starts with the original ammunition in the LPA and both medium mortars.
  Terrain Tactical starts with the original ammunition in the MAAC and MBZK.
- Mortars arc toward the original aim point under gravity and keep their authored range in space.
- Light autocannon bursts keep their authored firing interval at both 30 and 60 simulation updates per second.
- Pseudo Gommorrah's training gear starts with its built-in HAND and no mounted weapons.
- Mission-authored infantry, vehicles, and turrets use their local weapons and ammunition. Shots now travel
  through the final movement step that crosses the range limit, as in the Windows game. Destroyed gears
  stay on platforms and elevators that support them.
- Mounted turrets aim from their authored elevation, and elevated infantry start on their support surfaces.
- Combat walkers use the original forward movement pattern when firing on the move.
- In Space training, magnetic boots stay released for two seconds after a jump and only pull the gear toward
  surfaces its feet can contact. Free flight coasts without atmospheric drag and keeps its 20 m/s speed limit
  in every direction. Gears can walk and turn along hull walls and ceilings after attaching to them, and recoil
  when they hit a hull surface nose-first.
- Detected Frames can be selected from the radar target list.
- Scripted guard notifications use the original contact distances, including diagonal approaches.
- Changing a chassis or variant clears the previous refit. Launches preserve an empty refit and retain stock
  starting ammunition for unchanged weapons. The Gear Lab keeps the chassis' built-in manipulator arms.
- Empty hardpoints remain available for individual refits in the Gear Lab.
- The Gear Lab lets players set ammunition per mount and preserves the selected counts when a match starts.
- Load Game restores the saved gear and squad. Cancelling Squad Detail or the Gear Lab discards changes made there.
- Training missions launch from the mission list with their authored squad. Continuing after a training debrief
  returns to the list.
- Inactive Instant Action slots can be configured before being activated. Dropdown clicks stay with the open menu.
- Aborting Instant Action returns to the existing setup. Its cockpit shows the arena name after leaving another briefing.
- The shell volume slider applies one gain, updates the menu hum as it changes, and restores the previous gain on Cancel.
- Closing the game from Options discards unaccepted edits. Interrupted profile writes preserve the previous save.
- Pause menu buttons respond to a click at the pointer's position even when the pointer hasn't moved.
- New joystick bindings distinguish between identical controllers that lack serial numbers. Imported disc profiles
  retain their hat-switch controls.
- Reusing the active graphics pipeline reduces memory retained by Vulkan across repeated mission loads.

### Verification

- The Linux release build completed a 360-frame launch and screenshot check for all 84 disc missions.
- The disc asset checker passed all 2,512 checks. The controller importer loaded all 38 disc profiles and 82 hat commands.
- All 14 multiplayer loopback regression checks passed, including lost-packet recovery and match results.

## 0.32.1 - 2026-12-10

### Single-player missions

- Mission checkpoints use their authored arrival radii, mark completed waypoints, and send the arrival event to the
  appropriate script. A squad member can reach a checkpoint when the mission allows it. Artillery designation records
  the ALPHA waypoint while preserving the selected NAV.
- Scripted ground units approach the appropriate route entry and keep following the route until it ends, a new order
  replaces it, or movement is blocked. Path completion and failure notify the mission scripts.
- Scripted teleports update the position, orientation, and collision model immediately. Elevators and maglevs use
  the original speed limits and complete their rail events at the end of the requested path.
- Restore the scripts' separate notifications for visual contacts, proximity, near misses, damage, reticle selection,
  and recycled reinforcements. Structures can block the visual sensor. Integer script timers count simulation updates.
- Squad references use the deployed pilots and their actual slot order. Active and passive radar commands apply to the
  player's squad.
- In Instant Action, enemies return where they fell when every respawn point is occupied.

### Combat, HUD, and dialog

- Guided missiles and their radar locks use the authored weapon definitions. Unguided rockets retain their trajectory.
  Mortars and grenade launchers use authored launch velocity and gravity on the ground. Guided mortars have a separate
  terminal guidance phase.
- Target cycling follows the last selected friendly or enemy list within the current radar radius. The cockpit shows
  off-screen directions for the selected target and NAV, and gates range, closing speed, lead, and armour readouts by
  fire-control rating.
- Play local mission sound cues at their source, respect dialog pauses and queue capacity, and queue pilot dialog for
  deployed squad members. Resolve shell cues through the disc's DOS-style filenames.

### Saves and graphics

- Replace pilot, instant-action, settings, and binding profile files atomically. Malformed numeric settings no longer
  cause invalid conversions, and preference paths support Unicode on Windows.
- Restore trilinear filtering for mission textures in Graphics Options.
- Import numeric joystick buttons and hat directions from the retail controller profiles.

### Verification

- Ran all 84 disc scenarios on Linux and on Windows under Wine. The Linux build also passed all 84 sanitizer
  checks. Decoded all 29 disc videos and compared their frames and audio with FFmpeg.
- Verified the save and debrief flow through all 21 main campaign stages using controlled outcomes, including a
  restart midway. Resumed campaign saves in both directions between Linux and Windows under Wine.
- Verified objectives and outcomes in assisted runs of the weapons and stealth tutorials, Assassination, the APC
  mission, Paladin Lots, the space airlock, and the campaign finale.
- Checked win and loss outcomes in all 15 Instant Action arenas. Exercised all 85 named weapons in ground and
  space scenarios and checked import and export for all 51 nonempty retail controller profiles.

### Remaining single-player parity gaps

- Vehicle shadows and detail textures are still missing. The data-only ISO limited the comparison with the original
  game and its CD soundtrack.

## 0.32.0 - 2026-12-02

### Single-player missions

- The Training menu uses the seven missions listed on the retail disc. Historical missions show their original titles
  and start with the Commander in a Hunter and the stock service-gear squad.
- New campaign pilots start with the Dark Warrior selected in registration.
- Campaign and Historical briefings show the selected gear and squad threat alongside the mission limits. Campaign
  debriefings display accuracy to two decimal places and count the user as a casualty if their gear is destroyed.
- Ground missions use the first clear team spawn and its authored heading. Movement Systems opens 471 m from NAV1
  with passive radar set to 300 m. Space uses the pilot position authored for the level.
- Scenery and collisions use the disc's placed orientations. The walls in Offensive Systems now form the open
  approach to NAV1 instead of crossing it.
- The Offensive Systems drones keep their authored unarmed loadout. Its radar lesson reads the player's actual
  sensor mode and advances after the player activates radar.
- Stock loadouts use the measured variant ammunition for nine weapon categories. Defection's Dark Warrior starts
  with 640 gatling-laser rounds and 193 medium rockets. Instant Action's standard Dark Cheetah starts with 800
  light-autocannon rounds, 332 light rockets, and three heavy hand grenades.
- Wheeled vehicles now move along their scripted paths even if their animations have no stride. An unarmed Jeep with
  no authored movement rating uses the original default. The St. Vincent's War convoy can reach the wreck, load the
  medical supplies, and return to the drop ship.
- Scripted brake orders cancel active orders and hold AI fire. Calesto now waits in Defection, preventing the
  alternate ending from firing before the player reaches the objectives.
- Scripted cameras broadcast their completion and skip signals to the mission and all units. The compound cutscene
  in Defection can hand control back to the pilot.
- Training and Historical debriefings show the mission narrative. Continue takes the player to the mission list,
  with the first mission selected in Historical.
- Instant Action starts in Old Carlsbad with a Dark Cheetah on each side and one wave. The setup shows gear and
  squad threat, displays full arena names, and saves the arena, waves, roster, and gear choices between sessions.
  Spawn points vary between launches and use their authored heading. A defeat returns directly to the setup screen.

### Cockpit, navigation, and movement

- Single-player cockpit view follows the aim while the chassis holds its heading. It shows the equipped handheld
  weapon and a heading strip. Chase view hides the cockpit instruments. The Goals overlay stays visible during
  movement and combat, with objective statuses clear of the radar.
- The tactical map places west on the left and uses the same coordinates when panning or placing waypoints. On the
  ground in single-player, it draws the terrain and static obstacles directly from the mission.
- Jump takeoff completes if the gear steps off a platform during its wind-up. Ground contact and the jump timer now
  preserve thrust across the last physics step. All six Movement Systems jumps were cleared in the live port.
- Free flight supports pitch as well as roll. Thrusters apply force along the gear's current axes, and turning
  preserves its existing momentum. Space scenes omit the ground water plane.

### Verification

- Compared the port with the Windows disc build under Proton. Both completed St. Vincent's War and reached the
  same defeat debrief in Baja City. Both crossed six platform gaps in Movement Systems, advanced through the
  guided-weapon lesson in Offensive Systems, and destroyed Defection's first structure.
- The port reached Defection's compound cutscene in live play. A regression using the disc scripts verified that
  finishing or skipping the cutscene restores control. The port also reached the entry port in Space training
  and restored an edited Instant Action setup after restarting.
- Parsed 2,512 disc assets, rendered all 84 missions after a short simulation, and swept the mission scripts for
  30 simulated minutes each with zero unbound calls. All 14 multiplayer loopback regressions passed.

Full single-player parity remains unverified. Coverage is partial for the campaign, the later training exercises,
and Instant Action combat balance.

## 0.31.0 - 2026-12-02

### Multiplayer rules and lobbies

- The arena picker follows the retail disc's mode flags for Deathmatch, Duelist, Steal the Beacon, Capture the Flag,
  and Strategic. Duelist supports Death, Time Limit, and First Critical. In First Critical, a hostile medium or heavy
  hit can decide the round while the targeted gear is still alive.
- Steal the Beacon awards points for holding the beacon and for carrier kills. Capture the Flag requires the team's
  own flag to be home for a capture, scores friendly returns, and drops airborne flags onto the terrain.
- In Strategic, friendly ammo dumps and repair bays service gears at the marked approach point. Destroying HQ disables
  its turrets, losing communications removes tactical map access, and losing the base prevents respawns.
- The host can name a game, set a limit of up to ten players, and advertise it in the LAN browser. Direct join reports
  full lobbies and matches in progress. Team modes support automatic or manual assignment and keep teams fixed once
  play starts. Public and team chat work in the lobby and in matches.
- The lobby synchronizes custom loadouts and gear systems. A pilot can finish joining while the Gear Lab is open.
  Starting positions use the disc's authored spawn points, and respawns avoid occupied and hazardous spots.

### Combat, timing, and stability

- Lost start and end messages are retried. Recent shot data lets clients recover dropped fire packets without replaying
  a shot twice. Death reports and score snapshots recover independently. Match limits follow elapsed time during a
  stalled frame, and pilots who leave the results screen early stay on the final scoreboard.
- Multiplayer now supports radar zoom and contacts, cockpit imaging, sniper zoom, HUD controls, grenade selection and
  throws, ECM, and airborne roll. Remote pilots see gear orientation, jamming, and the weapon that actually fired.
- Arm loss keeps the surviving weapon and grenade selections valid. A repair bay restores the lost mount. The renderer
  releases both overlay pipelines on shutdown.
- S21 riders follow the elevator through its full travel and detach when contact ends. S22 VTOL reinforcements retain
  their authored altitude and fly the rooftop patrol path.

### Verification

- Parsed 2,512 disc assets and read 223 stock variants across 70 chassis. Ran all 84 disc missions for 54,000 frames each
  (30 simulated minutes per mission) and completed 84 script sweeps with zero calls to unbound functions on those runs.
- Ran all 84 supported multiplayer mode and arena combinations. Live tests covered flag pickup, drop, return and capture,
  Strategic repair, resupply and base loss, and the First Critical damage threshold.
- Completed a five-minute, ten-pilot Deathmatch with identical final scoreboards and 2,185 shots sent. Both hour-long
  duels ended with matching results. Deathmatch also exchanged movement and fire with v0.30.3 in both host roles.
- Completed 442 packet-loss regression rounds and 133 rendered matches. A separate test dropped every direct fire packet
  in both directions and recovered all 190 shots through state updates. Verified weapon IDs across all 200 named records
  and bare hands, team-only chat delivery, and 40 gear updates over two seconds with the host's pause menu open.
- Passed 88 AddressSanitizer and UndefinedBehaviorSanitizer checks, the UDP suite under ThreadSanitizer, and renderer
  shutdown tests under LeakSanitizer. Verified pilot registration, launch, debrief, and campaign advancement from S2J to S1J.

The port uses its own UDP protocol. Original matchmaking interoperability and lobby passwords, threat limits, and
weapon restrictions remain open. A side-by-side playthrough of the retail Windows executable remains unverified.

## 0.30.3 - 2026-11-30

- Restored cockpit imaging, sniper zoom up to 16×, and the single-player simulation console.
- Reticle targeting and weapon traces now follow actual sightlines. Narrow ridges block shots and lasers. The targeting
  laser updates the original ALPHA checkpoint.
- Space missions preserve altitude for scripted teleports and support airborne roll. Gears can drift below zero
  altitude in empty space.
- Scripted aircraft use assigned speeds, resume after timed pauses, and signal path completion. This restores the
  S1J dropship's speed, S30 and S37 patrol loops, and the movement and removal of the S35 blast doors.
- Scripted movement honors speed, pause, and posture commands. Cutscenes ignore throttle and weapon inputs until
  player control returns. Camera skip remains available.

## 0.30.2 - 2026-11-30

- Single-player missions read the weapon definitions assigned to each hardpoint on the disc. Weapons Training now
  mounts the AGM referred to in its instructions. Right Shift changes the hand weapon and slash picks it up or drops it.
- Grenades have separate selection and ammunition. Laser targeting can mark a navigation point from the cockpit.
- The tactical map shows contacts and checkpoints and accepts squad orders, including scouting and defending a point.
  The radio menu accepts the original number-key sequences for selecting recipients and giving orders. Combat settings
  include engagement rules, tactics, formation patterns and spacing. The objectives screen lists live mission goals.
- Joystick axes, buttons and hats can be bound alongside keyboard and mouse controls. The Controls screen can import disc
  profiles and save custom settings. Some vintage controller labels need to be rebound to their SDL equivalents.
- Radar zoom wraps through the original ranges. The HUD supports the original display modes and colours.

## 0.30.1 - 2026-11-30

- Campaign progress is saved when a mission succeeds, including its alternate destination. Leaving the debrief
  preserves the next mission, and existing save records still load.
- Multiplayer stays active while a player opens the pause menu. Respawn restores the configured loadout and
  ammunition, prefers dry ground away from damaging terrain, and moves the gear before damage is checked.
- Soundtrack cues play in the requested order even when an earlier track is still decoding. Cued tracks loop
  without gaps, and single-player mission audio resumes after unpausing.
- Modifier bindings work with mouse buttons and Right Shift. Clearing all bindings survives a restart, and a
  rebound pause key also resumes the mission.
- First-run folder selection handles mixed-case archive names and checks for both archive files. Missions report
  missing or unreadable terrain before play, and the asset checker includes suffixed mission IDs like `S2J`.
- Direct mission launch uses the title from its matching briefing.

## 0.30.0 - 2026-11-21

A third review pass, mostly finishing what the last one left open. Addresses are in docs/FORMATS.md.

### Controls and aiming
- **The original's default key bindings.** They come from the game's own `Defaults.dft`, so the training prompts
  now match. Movement is on the numeric pad. Mouse button 1 fires and button 2 cycles weapons. `Ctrl+C` switches to
  the external view and the arrows move the camera. `A` switches active/passive sensors, `Ctrl+E` turns on ECM, and
  the squad commands are `Ctrl+T/D/S/R/A/G`.
- **Your old keys have moved.** WASD, Q/E, Z/X, J, R, C, B, K, U, Tab and F5–F10 are no longer bound. Laptops without
  a numeric pad need to rebind movement under Options → Controls.
- **The original controls screen works.** You can change keys and use undo, clear, Reset Default, Invert Mouse Y,
  reversed and sensitivity. Bindings are saved in settings.cfg.
- **Aiming is the original reticle.** The mouse moves it 30° left/right and 20° up/down, and pad 5 centres it.
  There is no mouse look or torso twist for the player.
- **Targeting changes only on the targeting keys.** These are R (at the reticle), T/Y (next/previous), E (nearest
  enemy) and F (nearest friendly).
- **The free camera is now a debug option** (`HG2_FREECAM=1`).

### World and AI
- **Vehicles sit on terrain and tilt with it.** Tanks and trucks use wheel springs from their model frames, hover
  tanks float about 2 m up, and walkers stand on legs. Ramming damages the smaller body.
- **Space ship hulls have walkable graphs (S06, S30, S35),** used by the space tactics and the unit generators.
- **Near misses alert the AI** and give the shooter away. Blast damage counts toward AI fire control.
- **Each unit class looks out from its own view point,** and the sensor cone test is now in 3D.
- **The frame clock matches the original:** at most 60 frames per second, with timed effects stepping at 60 Hz.
- **Instant action:** only enemies respawn, on the original's whole-second clock.

### Damage
- **Ejection drops the gear's weapon on the ground,** as in the original (no pilot unit is created).
- **Only squad mates can eject;** your own pilot never does. The script command IsPilotAlive works.
- **Crippling hits during a jump or on skates are lost,** as in the original.
- **Corrected gear constants:** drive is 20 + Maneuver and turn torque is 25 + 2·Maneuver.
- **Space missions are recognised without the shell** (missions with no terrain). Thrust works as in the original.

### Sound
- **Sounds glide to their new pan and volume** in two 50 ms steps.
- **The original per-channel limits:** ambient sounds are capped at 4, and the music and dialogue channels queue.

### Fixes
- **Builds with older Apple clang again** (removed a C++20-only construct).

## 0.29.0 - 2026-11-21

The second review pass: more of what the port had invented is replaced with the original game's behaviour, decoded
from `hg2sim.dll` and `earpds.dll` (addresses in docs/FORMATS.md). Several of the original's rules are harsher than
the port's guesses were.

### Collision and pathfinding
- Units collide with objects through the models' own polygons, probed the way the original does (a centre probe, two
  side probes and a forward probe), with contact forces. The invented column boxes are gone.
- Units only collide with each other when one of them is the player, as in the original.
- Trees have no collision (the original never gives them any), so you walk and shoot through them.
- Bridges: you walk on the deck, and the route planner crosses them end to end.
- The route planner checks walkability the original's way (surface flags, objects on the tile, water depth, slope).
  This fixes D01 enemies stalling below the cliff with no route.

### Spawning, instant action and squads
- Unit generators use the original's unit pools and scored spawn queue: groups spawn out of view, far from and behind
  the player, and units that wander out of range are recycled. Two swapped generator fields are fixed.
- Instant action works like the original: you and the enemies start on the map's spawn points and destroyed enemies
  come back at another spawn point until their lives run out. "Enemy waves" is the number of lives per enemy. The
  invented waves, banner and forced alert level are gone.
- Squad mates take their places from the original's formation tables and re-form as the leader moves or turns.

### Sensors, ECM and fire
- The original sensor model: visual, ultrasonic, motion, magnetic and radar sensors set by the Sensors rating,
  detection against concealment, signals that fade, active / passive sensors, sensor damage.
- The radar scope shows only detected contacts within 300 m, with static when jammed. Targeting is limited to
  detected contacts.
- ECM (player only, `K`) jams radars within its field unless ECCM holds; a jammed shooter's guided missiles stop
  homing. `U` toggles active / passive sensors. These two keys are the port's own; the original defaults weren't found.
- AI fire control: no random scatter; a unit whose hit share exceeds its fire-control cap aims high.
- Removed: the invented detection factor, the concealment halving after firing, the random ECM lock roll and the
  radar range bonuses.
- The pilot difficulty setting: the original never passes it to the simulation, so it has no effect (documented).

### Damage
- Lava damages only the player's gear, at the original's rate (fatal in a few frames on D01). No perk reduces it.
- Hard landings above 20 m/s do damage, up to 2000.
- Ejection follows the original: squad gears (the player's included) have an 80 % chance on a fatal critical;
  knock-down criticals now always finish a gear.
- Water: drag slows wading by depth; gears without Amphibious drown in deep water. In space, gears without Zero-G
  Movement take vacuum damage.
- Space missions: no gravity in the air, a 1 g pull towards a surface you touch, and thrusters.
- Crippled gears switch to the original's crippled animation set.
- Reinforced Armor adds +20 per level (not +2), the side-facing bits are fixed, Weak Facing halves armour.
- The invented 600-damage kill for vehicles without a definition is gone.

### Cameras, movement, weather and sound
- External camera: distance is a multiple of the gear's size (zoom 2–8), pitch −30°…80°, no smoothing, ground
  clearance from 16 samples. Cockpit view turns with the torso. When you die the camera pulls back.
- Sidestep swings the legs 90° while the torso keeps facing ahead, as the original; the invented sideways speed is
  gone.
- Footsteps fire at each gear's own foot contact points.
- Lightning strikes are placed as in the original and the bolt is drawn, with branches.
- Rain draws the nearest tiles first, in the original's order.
- Sound: the original's direction-based panning tables, and its rules for which sound gives way when a channel is
  full.

## 0.28.0 - 2026-11-21

A review pass replacing behaviour the port had invented or estimated with the original game's, decoded from
`hg2sim.dll` (addresses in docs/FORMATS.md).

### AI
- **Firing:**
  - The gunner fires through the original's fire gate: Auto_Burst rounds, then a rest set by the team's alert level.
  - Units fire on the move only when their move order carries the fire flag. Volleys last the order's time.
  - The port's spread, its difficulty scaling and the "blocked line of fire" repositioning are gone.
  - Leading uses the original's formula.
  - Fire needs line of sight, range, the target on the gun line, and no friend in the way.
- **Brain:**
  - Non-combat, combat and post-combat modes, with six alert-level records setting sight, reaction and throttle.
  - Alert points and decay.
  - Target choice by recent attacker, then distance / firepower / armour every 5 s.
  - Visibility 250 m, notify ranges 180 / 64 m.
- **Tactics:**
  - Default tactics are picked from the per-class tactic table (least-used first) instead of invented percentages.
  - GearCombat1/2/3, the flanks and the other tactics are rewritten from their decoded think functions and order
    flags.
  - Movement speed comes from the alert record's throttle; the 3/4/5 order value is a timer, not a speed.
- **Removed (no original counterpart):**
  - retreat below 25 % health
  - stuck back-off
  - lava escape and lava route cost
  - squad mates' auto-skate and auto-kneel
  - squad leash ranges
  - the pilot difficulty's effect on AI (the sim has no difficulty setting)
- `CanTarget(unit, 0)` makes the unit untargetable, as in the original. It used to stop the unit itself from
  targeting.
- Squad Go To uses each mate's formation offset round the nav point. Fire At Will clears hold fire.

### Your gear
- **Speed:**
  - Top speed = Movement × 6 km/h; skates use the second Movement stat.
  - Walk/run switch at MaxWalkSpeed (or 0.35 × top speed).
- **Throttle:** the original's controls. The forward/back axis plus throttle settings (`,` 1/3, `.` 2/3, `/` full,
  `=` / `-` step, `0` stop, `Backspace` reverse). Shift-to-run is gone; the throttle sets the pace.
- **Turning:** the torque model with Maneuverability and critical-hit losses.
- **Jumps:** jump and jump jets as the original (separate triggers, thrust for 0.225 / 0.45 s, gravity 20). `J` fires
  jump jets on gears with the perk.
- **Skates:** deploy and retract with their animations, and switch only at low speed.
- **Ground:** the gear stands on the ground under its centre. The slope force applies to the user's gear only.
- **Animation:** the walk/run cross-fade is gone; one-shot animations play at their scripted rate.

### Damage
- Critical hits use the original's system-group tables, with perks, flaws and each weapon's system mask:
  - armour −3 / −8 / −25 for gears
  - knock-downs
  - vehicles use their own table
- Haywire, collateral damage (full damage in the radius, delayed by distance) and Reinforced Armour follow the original.
- The port's speed penalties for lost legs, wading and low gravity are gone.

### World and sound
- **Rain:** the original's weather field. Thin, faint 5 m drops drawn over the visible terrain tiles, with rings on
  water.
- **Weather levels:**
  - 20 levels, with lightning and thunder from level 5.
  - The particle setting caps the level.
  - Snow draws nothing, as in the original.
- **Particles:**
  - Sizes, drag, gravity, wind, gusts, animation cells and draw modes are as decoded.
  - The detail slider picks the Low / Med / Hi particle folders.
  - No near-camera fade or random spin.
- **Footsteps:** the surface's step sound and FOOT_DUST0/1 (FOOT_RAIN / FOOT_SNOW in weather), scaled by the unit's
  size.
- **Sound:**
  - Sounds.lst ranges are centimetres, with a linear fade from the inner to the outer range and a decibel volume
    curve.
  - Looping sounds share 16 voices, and every source plays its own.
- **Water:** the surface bobs ±0.09 m. The lowered-ground hack is gone.
- **Mission lights:** they're lights, not glow sprites.

### Still the port's own, not yet decoded
- **Collision and spawns:**
  - collision boxes built from model geometry
  - fountain spawn placement
  - instant-action waves
  - squad formation slots
- **Sensors and the camera:** the sensor/stealth detection formula, and chase camera limits.
- **Damage details:** lava damage rate, hard-landing damage, and the ejection rules.
- **Animation and sound timing:** sidestep leg swing and footstep contact timing.
- **Not in the port at all:**
  - water buoyancy
  - the crippled-gear animation set
  - the lightning bolt shape

## 0.27.3 - 2026-11-21

- AI fire discipline: gunners fire one trigger pull of their weapon's Auto_Burst rounds per volley order, as the
  original's FIREWPN does, and on the move only in bursts with a 1.5-3 s pause; autocannons no longer hose a
  continuous stream from every enemy.
- Hostile units no longer auto-skate; only squad mates skate to keep up with you (enemies were closing at skating
  speed, ~90 km/h).

## 0.27.2 - 2026-11-21

- Ambient loops play once, from their nearest source: the marsh maps put the same cricket loop on dozens of props
  (31 in S2J) and they all played together, many times too loud.

## 0.27.1 - 2026-11-20

- Music follows the original's CD audio cues: mission scripts cue CD tracks 2-19 (`redbkNNN`) at mission start, in
  combat and at mission end; files in `music/` named with the CD track number play when cued and loop. A folder
  without numbered files still plays shuffled.
- The menu pointer's black box is gone (the pointer art is colour-keyed, as the original drew it).
- Application icons: the macOS app (`.icns`), the Windows `.exe` (`.ico`) and the window icon while running.

## 0.27.0 - 2026-11-20

### Weapons
- Trails, explosions and sparks come from the original game's effect tables (`FUN_100e4ca0`), picked by each
  weapon's ammo class:
  - Rockets, bazookas, panzerfausts, mortars, grenade launchers, incendiaries and guided missiles each get their own
    trail, trail colour, ground explosion and object explosion.
  - Every explosion plays the original's explosion sound.
- Bullets, lasers and rail guns spark by the ground surface they hit (its dust type and colour), with separate sparks
  for objects and under water.
- Muzzle flashes are picked per weapon.
- Spark-type particles that drew as large white blobs are now the right size.

### Missions
- The map's list of ground surfaces is read in full again: it stopped partway, so D01's lava did no damage.
- The user's gear walks its scripted path during intros (S1J's opening camera).
- FollowPath's six forms match the original.
- Scripted vehicles follow their routes:
  - dropships and aircraft (S1J, S01, S27, H09, S30)
  - maglev trains and elevators (M10, M20, S21, S22)
  - the H07 escort gear
- Building models whose names are too long now load (BPG20005 and others).
- The part-destroyed sound uses a file that exists.
- All 84 missions were run with full logging. What's left is missing from the game's own data: T05's and S27's
  missing paths, and one missing flare effect.

### Movies
- CRT filter:
  - curved screen, rounded tube corners and a thin bezel
  - scanlines that thicken with brightness, and a soft glow on bright areas
  - a faint aperture-grille stripe
- Interlaced filter: shows fields at twice the movie's frame rate, with combing on motion.

### Fixes
- Foot positions are measured at the sole, so footstep dust lands under the foot.

## 0.26.0 - 2026-11-12

### Cut-scenes
- Scripted cameras send the right "finished" and "interrupted" signals. The two were swapped, so S1J ran its skip
  branch and never left cut-scene mode; the letterbox and hidden crosshair now clear when the intro ends.
- A finished camera holds the view until the script or the view key switches away.
- Cut-scene mode ends only on ControlCamera(), SetCinematicControl(0) or a view switch, as in the original.
- The AI holds fire for the whole cut-scene unless the mission allows combat.

### Turrets
- SetWeaponConstraints sets both pitch and yaw limits, with the original's sign. Left and right were mirrored before.
- Turrets default to a ±30° gun pitch.
- Turret guns tilt toward their target and won't fire outside their arc.

### Movement
- Gears move by their walk/run cycle's own travel, played at speed ÷ stride, as the original does (`FUN_10064d20`).
- Walk or run is chosen by speed and switches at the animation's sync points, with a short blend.
- Ground physics use the original's numbers:
  - drive force and forward/sideways resistance from the gear's Maneuverability
  - a traction cap
  - a slope force: gears can't climb past about 30° and slide off faces steeper than about 37°
- Each terrain cell is split along its own diagonal (a bit in the terrain data), for height, slope and the drawn
  ground. This removes the sideways shove on the H01 dunes.

### Scripts and effects
- Artillery strikes as in the original: shells fall from 150 m and burst for 200 damage within 30 m, one every half
  second.
- SetSmoking puts light or heavy smoke on a unit.
- Wind blows particles, with gusts. The original starts every mission with a light wind.
- Idle gears sweep their torso while they have no target (AutoScan).

### Objects
- Spawn markers and light icons aren't drawn, as in the original.
- Jeeps and hovertanks no longer block movement. Shots still hit them.

## 0.25.0 - 2026-11-12

### Scripts
- Every scripted command that any mission calls is now bound. New ones:
  - Kill, FullStop, GetUnitDistance and Position
  - Teleport onto another unit
  - ArtilleryStrike
  - Persistent: scripts on dead units stop, unless marked Persistent
  - cut-scene control and AllowCinematicCombat
  - AutoIgnore / AutoAbort, AutoAim and SetWeaponConstraints

### Collision
- Collision is built from where the drawn geometry actually is: columns of boxes that follow overhangs, arches,
  bridge decks and the S2J dropship.
- Trees block only at the trunk.
- Objects the original marks as non-solid, editor markers and light icons don't block. This removes the invisible
  walls.

### Slopes
- Route planning uses the original's limits: 30° for most units, 20° for jeeps.
- Units avoid water deeper than their own size, unless amphibious.
- Thin seam lines along terrain tile edges are gone.

### Tools
- `hg2extract collaudit` reports suspicious collision across all missions.
- `HG2_COLLVIEW=1` draws the collision boxes in red.

## 0.24.3 - 2026-11-11
- The system mouse pointer is hidden; the game draws its own.
- Depth sorting is accurate out to the horizon, and ground under the water is drawn a little lower, so shorelines no
  longer shimmer.
- Trees collide with their trunk and crown instead of one 19 m-wide box.
- Footstep dust is a small puff at each foot and fades near the camera.

## 0.24.2 - 2026-11-11
- Walk and run cycles loop over their real length. A padding frame held the pose for ten frames, a stop in every
  stride.
- Cracks between fine (5×5) and coarse (3×3) terrain tiles are closed.

## 0.24.1 - 2026-11-11
- The walk cycle's built-in forward travel is taken out of the pose, and cycles play at the speed their stride gives,
  so feet plant instead of sliding.
- Gears stand on the highest ground under their feet; the ground height follows the drawn terrain.
- The mission-start title comes from the briefing (no more "none").

## 0.24.0 - 2026-11-11
- Rain falls as thin, faint, motion-blurred streaks.
- Options → Graphics:
  - anti-aliasing (off / 2× / 4× / 8× MSAA)
  - movie filter (off / CRT / interlaced)
  - movie screen (the original 4:3 frame, or fill the window)
- At first start the game asks for its folder with a folder picker and remembers it.

## 0.23.0 - 2026-11-11
- Route-request flags decoded for the pathfinder.
- Life Support is confirmed to do nothing in combat in the original; it only counts toward the threat value.

## 0.22.0 - 2026-11-11
- Route planning follows the original pathfinder:
  - a 4 m grid
  - squared step costs with height and water penalties
  - a 2048-node budget, with a partial path when there's no full route
- The build workflow has a "Run workflow" button.

## 0.21.1 - 2026-11-11
- The README covers setting up the game folder from the CD, with no installer.
- New repository: HeavyGear2-Port.
- CI: macOS builds on macos-15, and packaging no longer tries to install the bundled libraries.

## 0.21.0 - 2026-11-11
- Path patrols in combat.
- The free-range radius is used.
- Hold and Go To use the original's guard rule.
- Moves give up after 5 s without progress.
- Patrolling units stay awake out of sight.

## 0.20.0 - 2026-11-11
- Squad mates use the original's follow and defend rules.
- AssignPath paths are patrolled the original's way (PathFollow1/2).
- Units plan routes around obstacles.

## 0.19.0 - 2026-11-11
- The original AI tactics, decoded from the game:
  - the combat tactics, flanks, hand-to-hand, turret and tank attacks
  - run away, hunt, patrol, pursue and hold ground

## 0.18.0 - 2026-11-11
- Concealment from posture (decoded): kneeling, going prone and holding fire make you harder to spot.
- HEP, backup life support and backup comms perks.

## 0.17.0 - 2026-11-11
- AI difficulty follows the campaign pilot's setting.
- Gears skate on long runs and kneel to shoot.
- Ejection, zero-G movement and the Easy to Modify perk.
- Low gravity in space.

## 0.16.0 - 2026-11-11
- Squad commands (F5–F10) and a target bracket on screen.
- Guided missiles, with ECM / ECCM locks.
- Sniper, designator, uplink, amphibious and backup-system perks.

## 0.15.0 - 2026-11-11
- Gear systems in combat:
  - manoeuvre turn rate
  - sensors, stealth, ECM and ECCM
  - jump jets
  - armour perks and flaws, and critical-hit backups
- AI: chooses a weapon by range, checks its line of fire, gets unstuck and avoids lava.

## 0.14.0 - 2026-11-11
- Network keep-alive thread, so a stalled frame doesn't drop players.
- Windows build checked: cross-compiled with MinGW and run under Wine.

## 0.13.0 - 2026-11-11
- Multiplayer over the port's own UDP protocol.
- Gear lab: structure ratings, and perks & flaws editing.

## 0.12.0 - 2026-11-11
- Threat values and mission threat limits.
- Variant stats, perks and flaws.
- Flank and circle tactics.

## 0.11.0 - 2026-11-11
- Movies through a bundled Indeo 5 decoder (from FFmpeg, LGPL).
- Gear lab weapon refits.
- Terrain surfaces, with lava damage.
- Hit reactions.
- Particle emitter curves.

## 0.10.0 - 2026-11-11
- The original front end (shell) and the single-player campaign:
  - briefings, squad and gear choice, debriefings
  - historical and training missions, instant action

## 0.9.0 - 2026-11-10
- The original damage model, unit generators, weather, lights and music.
- Direct3D 12 shaders, and release builds for all three platforms.

## 0.8.0 - 2026-11-10
- Per-part damage.
- Weapons fire from the hardpoints' muzzles.
- Pilot's-eye cockpit view.

## 0.7.0 - 2026-11-10
- Unit brains and events.
- Every scripted command bound.
- Particles.
- Terrain axis fix: objects sit on the ground.

## 0.6.0 - 2026-11-10
- Objectives, nav points, postures, the cockpit view and camera flights.

## 0.5.0 - 2026-11-10
- Scripted unit orders and mission paths.
- Audio and the HUD.

## 0.4.0 - 2026-11-10
- Object collision.
- Weapons from MstrWpns.bin, projectiles and damage.
- A first, provisional AI.

## 0.3.0 - 2026-11-10
- A drivable player gear.
- Gear definitions and the animation state machine (ECY format).

## 0.2.0 - 2026-11-10
- Mission scripts run live in the game loop.

## 0.1.0 - 2026-11-10
- Mission viewer: archives, terrain, models and animated gears on an SDL_GPU renderer.
