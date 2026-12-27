# CLAUDE.md

A modern engine for Empire Earth (2001) that reads the user's own copy of the game. Windows is the primary target; it is
developed on Linux. The program is called Epochwright (defined once, at the top of `CMakeLists.txt`); within the code, it is just
the engine.

## Ground rules

- Nothing of the original game goes into git: no game files, no extracted assets, no decompiled code. `Spiele.7z` and
  `gamedata/` are ignored; keep it that way and check the staged files before every commit.
- What the original executable teaches us is written down in our own words, and the code is written from those notes, not
  translated from the disassembly.
- The original is a reference, not a specification. Improving behavior, physics or AI is welcome, as is designing our own
  solution where the original can't be worked out.
- The first game and its expansion, The Art of Conquest, come first, and the expansion stays optional: everything has to work without it.
  Empire Earth II and III are targets as well, but as a source of art and data for our own rules, not as a copy: mechanics that
  aren't fun are left out or replaced. The first game must keep working as it does.

## Committing

Claude commits here on its own: one self-contained, working change per commit. Pushing to `origin` is allowed, for this repo
(`master`) and for the vkte submodule (`ee_engine` only, below). Push the submodule first, so that its pinned commit exists.

## Structure

- `src/formats`: parsers for the game's files, without other engine dependencies. Bad data throws `FormatError`, nothing else.
  What a file format looks like is documented in `docs/formats/`.
- `src/script`: runs the missions of Empire Earth II, which are libraries of 32-bit x86 code in the user's copy: `Machine` interprets the code, which only sees its own memory,
  `Program` has their variables, rules and actions, and `functions.hpp` is the table of what they can ask of the game (`Host`). Nothing of the missions goes into git.
  `CampaignMission` is the game for them: a `sim::Mission`, which is a part of the world's state and acts on it through `MissionControl`. What only concerns the view is a `MissionEvent`. `--simulate` with `--map "mission:2,Korean,Korean1"` lists the events,
  the objectives, and what a mission asked for that isn't there.
- `src/sim`: the state of a game and its rules, without any dependencies. Fixed tick of 20 per second, fixed-point numbers, and
  every order is a command, so that a replay gives the same state on every machine. `statistics.cpp` counts what everybody does, which `statistics_window` shows after a game. `flight.cpp` is how planes move, which live in
  hangars; helicopters move like units on land. `gates.cpp` has the doors and locks of gates. A finished road is no entity but a property of its cell in `NavGrid`. `trade.cpp` sends traders back and forth between markets. `crowns.cpp` gives a crown to whoever first does all research of a kind in a new epoch. `bridges.cpp` turns water into land for those who walk; ships have a grid of their own then (`water_grid`). `orders.cpp` has what units do one after another (`Entity::orders`, whose first one is the current order once
  `has_started_orders` is set), patrols, guarding and scouting. `script.cpp` runs the triggers of missions; what
  only concerns the view goes out as a `ScriptEvent`, whose effect has the same number in the scenario's script. The expected hashes in
  `tests/sim/replay_tests.cpp` have to be updated whenever its rules change.
  What only some units and civilizations can do is in `Skills` (`rules.hpp`); what a player triggers of it is an `AbilityCommand`. What units do with
  their energy (calamities of prophets, battle cries, powers of cybers, leaders and spies) is a `Power`, see `powers.cpp`; `power_effects` in `src/app` draws it.
  Units that pass forests have a grid of their own, so ask `World::get_grid(type)` for where a unit can go.
- `src/ai`: the computer player; `air_force.cpp` is what it does with aircraft and against them. `town_walls.cpp` walls in its town. It only sees `sim::World` and only gives commands, so replays don't need it.
- `src/music`: puts the game's music together from its patterns and plays it with its instruments, without SDL. Only `src/app` knows the
  sound device (`music_box`).
- `src/net`: multiplayer over TCP, without SDL. The `Host` orders the commands of everybody and sends them out tick by tick; each `Client` only simulates
  what it gets. Computer players run on the host. `net::protocol_version` has to be raised when the messages change. What arrives is never trusted.
  A client that loses the connection during a game gets it back with its token (`Resume`) and then the ticks it missed; the host keeps its place for a minute, then the computer
  takes over. Who starts the program again joins as usual and gets the old place by the key of the player's settings (`Hello::key`, `Host::take_back`), with all ticks since the start; nobody waits meanwhile. `Pacer` decides how far a client stays behind the host, so that ticks that arrive unevenly are run evenly.
- `src/update`: how an installed program updates itself (Windows only): reads the newest release's signed manifest, loads the installer
  and starts it when the program ends. `src/app/updates` decides when. `cmake/installer.iss.in` is the installer's part of it.
- `src/tools`: `asset_tool` lists, unpacks and verifies archives, also the ZIP files of the second game. `asset_tool music` writes a piece of music as a WAV file.
- `tests`: Catch2 tests. They build their own data; none of the game's files go in here.
- `src/render`: owns the window and draws the frames. The sun's direction is in both `light_common.slang` and `shadow_map.cpp`. Only this and `src/app` may use vkte.
- `src/app`: the executable. Without options it shows the main menu, from which a skirmish on a random map starts (`main_menu`,
  `random_map`, `match`, `game_view`, `hud`). `--map <part of a scenario's name>` starts on a campaign's map, `--map
  skirmish:<numbers>` with a certain skirmish (the 9th number is 3 if teams start close together (`team_places`), the 12th is 1 for the expansion; the 13th is the last epoch, five more per player are difficulty, color, team, kind (computer, person, open) and civilization), `--map "mission:1,AOCRoman,crossing the rubicon"` with a
  mission of the expansion (0 for the first game). `mission` turns a scenario's script into one for the simulation,
  `mission_view` shows what it says (camera, dialogues, objectives; `mission_screen` is what it shares with `second_mission_view`), and `campaigns` finds the campaigns and keeps which missions are won. Missions need
  `GameRules` of their own, which have what only scenarios use. `--simulate` with a mission lists what of its script isn't supported, and its effects in order, `--model <name>` in a viewer for models, with `--second-game <directory>`
  for those of Empire Earth II (`second_game`, whose `nif_converter` turns bones into poses for the renderer), and with
  `--map <part of a name>` its maps (`second_map_viewer`).
  Empire Earth II is played with the same views: `second_rules` turns its tables into a `GameData` and `GameRules` of our kind, `second_match` its maps into scenarios,
  `second_terrain` makes the ground, `GameView::make_second_wall` puts its walls together from pillars and segments, and `second_pictures` knows which of its pictures replaces one of the first game's. Roads are drawn by the ground's shader (`GameView::find_roads`, `render::pack_roads`). In its maps, roads and walls are pieces at any angle, which `second_match` lays out in cells. `second_mission` finds its campaigns and makes a match from a mission. What only one of the games has is asked with
  `GameData::second_game`. `--second-game <directory>` alone shows its menu, `--map "second:<name of the map>:<numbers of a skirmish>"` starts a skirmish, also with `--simulate`.
  Empire Earth III is played in the same way, so most of what is called "second" is for both: `third_tables` reads its XML tables into the objects of the second game's, and `third_rules` makes the rules from them
  (`table_rules` is what both share). `SecondGameModels::is_third()` and `GameVersion::Third` tell them apart. Its options are `--third-game <directory>` and `--map "third:<name of the map>:<numbers of a skirmish>"`; the 11th number has to be 1,
  or everybody is western. It only has wood and gold (`Rules::is_unused`), and no campaigns. The Middle East has no walls.
  `start_menu` is our own menu before that of a game: which one to play, their folders, options and updates; scripts only get it with `--choose-game`. `--record`, `--replay` and `--check-replay`
  write, play and verify a game's commands. `game_setup` makes the simulation's rules from the game's tables, `research` what its
  technologies change. `civilizations` does the same for those of the game; what a player pays or can have
  has to be asked from `sim::World` (`get_costs`, `get_ticks`, `get_type`), not from the rules.
  What a player can do with a key is a `KeyAction` in `key_bindings`, never a key in the code, so that it can be remapped; texts get the
  key's name from there. The same key can do several things if its `KeySituation`s differ: orders of units, the building menu of citizens, and the buttons above
  the panel. `W`, `A`, `S` and `D` always move the camera. In `hud`, what can be trained or built is in a strip above the panel, with each unit's upgrade
  above it and buildings in groups (`find_building_group`), and research is at the right of the screen; in the panel are the behavior (first row) and what improves the selected thing itself (last row). Scripts with `--input` have the usual keys, unless they have `--user-data`.
  `net_game` is a game with other people from the lobby (in `main_menu`) to its end; `GameView` gets its ticks from there, and `chat_box` shows what they write.
  While Windows moves a window, only `Viewer::keep_going` is called, which keeps a game with others running.
  Saved games (`saved_games`) are replays that are run again, so they only work as long as the rules and the computer player don't change.
  A game that is left without saving is kept as "Autosave".
- `dependencies/vkTurboEngine`: vkte, the Vulkan layer.

Add a library (own directory, own CMake target) when its first code exists, not before. The simulation stays
deterministic: fixed tick, no floating point, no rendering, no wall clock.

## vkte

Gaps in vkte are fixed directly in the submodule, on its branch `ee_engine`, one commit per change. The user ports them to vkte's
`master` later; never push to that branch. Existing behavior stays the default, since other apps use vkte.

## Building and checking

```sh
cmake --preset debug && cmake --build --preset debug      # own code with ASan and UBSan
cmake --preset release && cmake --build --preset release
ctest --preset debug
```

The build downloads Slang's released compiler and makes SPIR-V of the shaders with it (`cmake/shaders.cmake`), which is all that the
program loads; vkte's own way, compiling them at runtime, is turned off (`VKTE_SLANG`). To check rendering without watching:

```sh
./build/debug/src/app/epochwright --validation --frames 60 --screenshot .claude/scratchpad/frame.ppm \
	--game <directory with Data/> --model bld_barracks_08
```

Validation messages appear on the console as `Vulkan: ...`; there must be none. Test on both GPUs of the machine: `--gpu NVIDIA`
and `--gpu Intel` on the laptop, `--gpu NVIDIA` and `--gpu AMD` on the Windows PC.

On Windows, run the CMake commands from a Visual Studio developer shell (x64), which provides `cl` and `ninja`. The debug preset has
no sanitizers with MSVC. Without the Vulkan SDK, `VK_ADD_LAYER_PATH` must point to a directory with the validation layer.

To see how the computer plays without watching, let it play against itself; the last number makes it a demo:

```sh
./build/release/src/app/epochwright --simulate 1800 --map skirmish:1,0,70,2,0,0,1,1
```

To look at a late game, record one with `--simulate <seconds> --record <file>` and go on with it in a window with `--continue <file>` and the same `--map`.

To try multiplayer out on one machine, start one with `--host --local --map skirmish:...` (with open places) and others with `--join 127.0.0.1`. With
`--simulate` they play without a window and print the hash of the game, which has to be the same for all. Without `--local`, Windows asks about the firewall.

F4 shows who plays, and gives resources to allies (`diplomacy_window`). F2 opens the cheats in a game (`cheat_window`): resources, epochs, and any unit or building for any player. They are commands, so replays
and saved games contain them.

`--window <width>,<height>` opens a window of another size, to check that everything still reads well.

`--input <file>` plays mouse and keyboard events and takes screenshots at given frames (see `input_script.hpp`), to check the
interface; add `--mute`, and `--user-data <directory>` to stay out of the user's saved games and settings. The user's graphics settings are only used without `--input` and `--frames`, those of such a directory always. Run only one window at a time then.

`cmake --workflow --preset package` tests and makes the installer and the zip in `build/release/package` (`cmake/packaging.cmake`). What
the program needs at runtime has to be installed there, licenses of new libraries included. An installed program finds its shaders
in `shaders` next to it, one that was only built uses those in its build directory. Never change `AppId`, by which updates are recognized.

Always run the app with a timeout (`timeout -k 5 40 ...`). On Wayland, a FIFO present blocks for as long as the window isn't visible, so Linux
presents with mailbox by default and Windows with FIFO (VSync). Presenting and waiting for the next image happen in a thread of their own (`BackgroundTask` in
`Renderer`), and nothing else may use the engine meanwhile: what is new in `Renderer` and uses the GPU calls `presenting.wait()` first. While it takes longer
than a tick, `Shell::show` only calls `Viewer::go_on_unseen`, which keeps the game running. Never present without a limit; vkte limits to 1000 per second at most.

A crash leaves a directory in `crashes` of the user's data (`crash_report`): a text, the log, a minidump and the game. When the graphics driver gives up,
`Renderer::draw_frame` throws `GraphicsLost` with what the driver tells and how far the GPU got (`FrameMarkers`, only on AMD). `--crash error|graphics|memory|abort` tries it out.
After `GraphicsLost`, `restart_graphics` in `main.cpp` makes a new window with everything in `Graphics`, and the match goes on in a new `GameView` with what `GameView::interrupt` keeps (missions are played again up to there). So what must survive belongs into `GameView::Kept`
or `Session`. The program only gives up at the fourth loss within five minutes; `--crash graphics` provokes one at the frames 60, 120, 240 and 480.
The names of functions for a released version are in the artifact `symbols-<version>` of its workflow run, for 90 days;
`scripts/read_crash.ps1 <directory of the report>` downloads them and shows the report with functions and lines.

## Releases

Every push to `master` that changes more than documentation becomes a release: `.github/workflows/release.yml` tests, packages, signs and
publishes it on GitHub, from where installed programs update themselves (`ENGINE_UPDATE_URL`). So only push what may reach players.
The repository is public. The first two parts of the version are in `CMakeLists.txt`, the last one is the number of the
workflow's run. The private key for signing is a secret of the repository and in `~/.epochwright`; it never goes into git.
`sim::replay_version` has to be raised whenever the rules or the computer player
change: an update that loses saved games asks first. To try an update out, serve `latest.txt` and the installer with a local web
server and start an installed, older version with `--update-url http://127.0.0.1:<port>/latest.txt`.
