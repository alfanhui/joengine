# SKILLS: what Claude has learned working on CircuitBreaker

Read **Start here** at the start of a session (CLAUDE.md points here); the rest when a task touches
it (the map at the end of Start here). Add to it whenever something costs time to find out: a
hardware fact, a tool quirk, a mistake not to repeat. Keep each entry short and say *why*. Put a
new graphics lesson in the triage table too, not only further down. The game lives in
`Projects/circuit-breaker` (its own git repo); this file and CLAUDE.md sit in the jo-engine
checkout around it.

# Start here

## Two guides: jo's and ours

- **jo's own** (since 2026-11-18, merged from upstream): `AGENTS.md` (loaded by CLAUDE.md) and the
  skill `.claude/skills/jo-engine/` (`SKILL.md`; `references/performance.md`, `3d.md`,
  `diagnose.md`, `assets.md`, `porting.md`). The engine's general rules and its API: search
  `Documentation/api_index.md` before writing a helper.
- **This file**: what's particular to CircuitBreaker (a city of 256 towers drawn by hand, not jo's
  models; two CPUs; films), and what we measured. Where they disagree, the table below says which
  holds here and why.

## Where jo's skill and ours meet

| Topic | jo says | Here | So |
|---|---|---|---|
| float, division, variable shifts | none in a frame | the same rule (CLAUDE.md) | agree. jo adds two we broke: **a signed `>>` by a constant other than 1, 2, 8 or 16 is a routine call** (`__ashiftrt_r4_N`, a bit at a time), and **`x << n` with n variable** is one too. `python tools/slow_calls.py Projects/circuit-breaker/game.elf` lists every function that calls one: on 2026-11-18 `grey_boxes_add`, `grey_side_add`, `frustum_now`, the walker and `drone_draw` all did (`>> 10`, `>> 8`, variable shifts, `__sdivsi3`). Run it after touching a per-frame path |
| The divider unit | `jo_fixed_div_start()` + `jo_fixed_div_result()`: divides while the CPU works | not used yet | where a division must stay per object (the landmarks, the frustum), use it |
| One mesh per object | `jo_3d_mesh_draw()`, not quads one by one | the same: `level_mesh` | agree |
| VDP1 time is pixels walked, off-screen too | small polygons, cut big near faces | the same (guard band, trims, floor_hides) | agree; ours measured ~350k px a frame (docs/LEVELS.md) |
| The command table has a size | `JO_VDP1_MAX_COMMANDS`: too many polygons lose **the last ones** | not watched | the last are the **nearest** (sent far to near): "the roof ahead is missing" can be this too, not only VDP1 out of time. Read `cmd` on the readout against it |
| Half transparency | never on big surfaces: screen doors | the same (the beam, the glass) | agree |
| Double-sided faces | avoid (`JO_3D_DUAL_PLANE`) | the grey boxes and city are dual-plane | **ours, deliberately**: we only add faces that face the eye (grey_boxes_add's tests), and the CPU's cut can turn a polygon's corner order; jo's rule is for models culled by jo |
| Far scenery | a VDP2 image, not far 3D | the skyline ring is VDP1 strips | **ours, deliberately**: it must slide as you move (parallax), which a VDP2 layer can't (level.c) |
| `JO_FRAMERATE_DYNAMIC` | "as soon as a frame is ready" | tried (SG-2): slower, not taken | ours: `JO_FRAMERATE = 1` |
| LOD by distance on the ground | not by depth in the view | the same (`level_reach`) | agree |
| `jo_3d_set_depth_bias()` | puts a whole model in front of or behind another | not used: we chain with `JO_3D_SORT_PREVIOUS` | worth trying where a SORT_PREVIOUS chain's anchor goes wrong |
| Low Work RAM | jo can put rarely used code there (`JO_COMPILE_WITH_LOW_WORK_RAM_CODE`) | main.c gives all of it to `jo_malloc` | off here; if it's ever on, start our zone at `JO_LOW_WORK_RAM_FREE` |
| `jo_printf` | ~2 000 cycles a line | the debug readout prints ~10 lines a frame | ~4% of a frame in every film: compare builds with the same readout on |
| Look at the data | a save state's VDP1 command table shows which polygon a glitch is (`tools/savestate.sh`, `tools/vdp1_commands.py`) | we've only read screenshots | try it on the next glitch a film can't explain |

## Graphics glitch triage

Find the symptom, check the causes in order, confirm before changing anything. Most of these have
bitten us more than once.

| What's seen | Likely causes, most likely first | Confirm with | Where it's handled |
|---|---|---|---|
| The **nearest** polygons missing: the roof ahead or underfoot cut off, often in a wedge; a floor "not drawn" | 1. VDP1 didn't finish the frame: too many pixels, **or the CPU ran late** (with `JO_FRAMERATE = 1` a late list leaves VDP1 too little time). 2. The command table full (`JO_VDP1_MAX_COMMANDS`). 3. Our own mesh full (`GREY_QUADS_MAX`...: drops the furthest, as groups go nearest first) | readout `vdp1 over` (any count is this), `cpu`, `cmd`; a profiler build's `px`. **The hole check can't see it** (VDP2 shows, not magenta) | `game/draw_budget.h`, the seen tables (`city_seen`, streets), `floor_hides`, SG-9 (`screen_wall`), the walker's frame roofs; and cutting CPU (`slow_calls.py`) |
| **Magenta** in a `GLITCH_CHECK` build | nothing drawn there: a culling rule too eager (a seen table, the skyline's hiders, floor_hides, a trim) | `holes_from` / `holes_to` in a film; switch the rule off (features.h) and film again | the rule's own unit test against lines of sight |
| **VDP2's sky or board** where a wall should be | 1. the wall nearer than the near plane, so not drawn, and something relied on it (SG-9 took a wall 1 from the eye). 2. an unfinished frame (row 1) | the readout's `sw`; `vdp1 over` | `screen_wall.h`: every corner's hit >= `SCREEN_WALL_NEAREST` |
| Something **far drawn over something near** (a landmark over the skyline, the floor over boxes, a wall over boxes against it) | painter's sort, one depth a polygon: a big face sorts by its middle; a `SORT_PREVIOUS` chain whose first polygon wasn't drawn; something placed nearer than what should hide it | wireframe (pause menu) to see the layers; which sort each uses | cut big faces; `SORT_MAX` for what goes behind, `SORT_MIN` in front; push it really behind (`landmark_behind_ring`); depth bias |
| Things **popping** in and out as you turn or move | the draw budget leaving landmarks out (`bg` > 0); full fog leaving blocks out; a LOD threshold (`GREY_LID_REACH`, `GREY_TOPS_REACH`); a mesh full; a textured strip dropped whole near the guard band; a landmark easing in view | the readout's `bg`, `poly`; a turning film, a shot every quarter second | a pop is a threshold: move it out of sight (fog), ease it, or draw the cheaper form at the same place |
| A **one-frame flash** or stray colour | a table VDP1 reads changed while it draws (fog Gouraud tables: `FOG_LEAD`); VDP1 and VDP2 a frame apart (fixed by jo, #111); two coplanar faces | `flashes_to` in a film; two shots close in time | double-buffer what VDP1 reads; one face, not two |
| **Garbled** frame, spikes, stray diagonals | a coordinate past jo's 16.16 range (+-32 767) or VDP1's 11-bit screen range; a twisted quad; a quad made a triangle with its first three corners not distinct | the world positions involved (probe them on the readout) | clamp (`LANDMARK_WORLD_LIMIT`), cut to a box round the view |
| A **wedge cut out of a side** | a per-end rule (floor_hides) applied to a line that crosses the side's foot | compare with the rule off | take a line only if it's above the side's own foot at both ends (`floor_hides_line`) |
| A **texture squeezed** into a strip, bands of lines | a textured quad cut by the CPU: VDP1 maps the whole texture onto what's left | which face | textured faces whole or not at all; cut in the model |
| Hidden things **still drawn** (the wireframe shows them) | an occlusion rule that skips a case (trails crossing: fixed 2026-11-18) | wireframe, and a unit test against lines of sight | the rule; never hide without a sight-line test |
| **Every shot black** | BSS past the end of memory, or a crash at boot | `game.map`'s `_end` against `__jo_work_end`; a `JO_DEBUG` error screen | |

## Before calling a graphics change done

1. Unit tests (`tests\run_tests.bat`), and for a culling rule a test against lines of sight.
2. Build: no new warnings; `slow_calls.py` lists none of the functions you touched (or say why).
3. A film where it acts: **turning**, a shot every quarter second, all the way round, at each
   place it changes (and from high up and in the streets if it's the city). A `GLITCH_CHECK`
   film with `holes_from`/`holes_to` if anything's left out.
4. Read the readout in the shots: `vdp1 over`, `cpu`, `bg`, `sw`, `poly`, `cmd`. A switch in
   features.h to film with and without it (A/B), twice when watchdogs are about (they make runs
   differ by 3 to 11 missed frames).
5. The bench (`bench.steps`) if a per-frame path changed.
6. Look at every shot where the new path is on (the readout says when), not only the sheet.

## The debug readout, row by row

| Row | Shows |
|---|---|
| 0 | `fps`, `cpu` (average % of a frame), `pk` (worst frame: 200% is any frame of two vblanks), `late` frames |
| 1 | `poly` jo's polygon count / those displayed, `vert`, bots, trails |
| 2-4 | the player (or `CAM`), speed, arena size, the bot |
| 5 | parts' worst % of a frame: `ar` arena/pyramid, `co` corridor walls, `sd` city boxes (grey_boxes_add), `tp` all of draw_corridor_boxes (the boxes, on foot the walls), `fl` floor, `gr` grid, `bd` bands, `wk` walker incl. drones, `mi` mirror |
| 6 | `vdp1 over` (this second / since boot), `busy`, `cmd` (commands), VDP1 version |
| 7 | `dr` drone flying, `dm` model, `ds` beam; `bg` parts the draw budget dropped; `at` the page you stand on |
| 8 | the slave's `mwait`/`sidle`; `wd` each watchdog's mood (P patrol, C chase, S search, R returning) and how long it's held you |
| 9 | profiler builds only: `px` pixels by part (S slave, w world, k sky...), worst frame of the second |
| 10 | `sw`: SG-9's covering wall depth, `-` when none |

## Map of the rest of this file

- **Working with the user**: how we work together.
- **Building and testing (Windows)**: builds, unit tests, films, E2E harness quirks, glitch checks.
- **Editing files here**: tool quirks.
- **Saturn / SGL / jo facts that cost time**: hardware and engine facts, mostly still true; entries
  marked SGL or dated before 2026-11-08 describe SGL, which jo-engine 2026 replaced (check the code
  before relying on one).
- **SEGA's VDP1/VDP2, SCU and dual CPU manuals**: the hardware as designed.
- **Look and feel decisions so far**: the game's choices and the measurements behind them,
  in the order they were made.
- **Other people's Saturn work**: what others measured.
- **Reference projects in this repo**.

# The rest

## Working with the user

- Pair programming: build in small, explained steps; comment the code for someone learning.
  Pure logic goes in `src/game/` with unit tests first, then the hardware side.
- Never commit unless asked. Pushes go from the user's own terminal (no SSH agent here).
- The user often follows over Remote Control: put screenshots/GIFs in front of them with
  SendUserFile, and spell out any question in the closing message, not only in the wrap-up box.
- Keep `docs/BACKLOG.md` current: new ideas under Next, finished work under Done with its commit
  (or "uncommitted"). Tangents get logged there so nothing is lost.
- Anything that only the real Saturn can confirm goes in `docs/HARDWARE_TESTS.md`: what to do,
  what a failure looks like, the likely cause. When the user brings results back, start there.
- Check a claim before writing it. "Same length as before" was wrong: the old linear turn took
  11 frames, not 10 (10 x 1638 falls short of 0x4000). Let a unit test prove numbers like that.
- Prototypes the user rejects get reverted fully (code, scripts, makefile, test registration),
  with the findings kept in the backlog.

## Building and testing (Windows)

- Build from **PowerShell**: `cmd /c "scripts\compile.bat"` in `Projects/circuit-breaker`.
  mkisofs fails from Git Bash. Filter output for `error|warning|game.iso found`.
- Unit tests: `tests\run_tests.bat` (MSVC with /W4 /WX if no gcc: int-to-short needs a cast).
  A new `src/game/x.c` must be added to: `makefile` SRCS, `tests/run_tests.bat`,
  `tests/run_tests.sh`, and `run_x_tests()` in `tests/test_main.c`.
- See the exact compile flags: `make -n -B src/file.o` (PATH needs `Compiler\WINDOWS\bin`).
  To read generated SH-2 code, run `sh-elf-gcc ... -S` with those flags (objdump.exe doesn't run).
- E2E in Docker (works with the laptop lid shut): `tests\e2e\run_e2e.ps1 -Steps name.steps`.
  - Boot takes ~15-17 s (`wait 17`); presses sent earlier are lost.
  - Since 2026-11-29 jo's logo plays first (makefile `BOOT_LOGO`, ~12 to 16 s from power on), then
    the game loads with the screen black: an arena film's `wait_boot` is up ~4 s later than it was.
    A booted-on-foot build (every `wait_up` film) and the bench have no logo.
  - `run_e2e.ps1` only rebuilds when a boot setting the film asks for differs from the build: a
    makefile switch you changed by hand (or a build you made for a test) is what the film runs on.
  - Reordering the pause menu means every film's presses: the cursor stays where it was between
    pauses, so a film's L and R mean different lines. Replay each film's cursor under the old order
    and write the same switches under the new one (done 2026-11-29); only presses while paused
    count (the CD panel takes L and R too).
  - Keys: `up/down/left/right`, `a b c x y z l r start`; `press b 6` repeats; `hold up 3`;
    `keydown up` ... `keyup up` holds a button while other steps (shots) run.
  - **`tests/build/e2e` keeps every film's shots**: a contact sheet made with a glob (`bus_*.png`)
    picked up another film's `bus_0.png`... and showed the city "mid-ride". List the shots by
    the film's own names (`bus_0[1-9].png bus_1[0-9].png`).
  - Boot time varies (14.6 s to 17+ s, slower just after Docker restarts): a fixed `wait` before
    the first press loses presses. Start scripts with `wait_boot` (run.sh polls the screen for
    the floor's dark navy; the BIOS's Saturn globe is grey and fooled a looser colour test).
  - The game boots into the opening flight (`BOOT_SCENE`, input.c). Play scripts start
    `wait_boot`, `skip_prologue` (START, A, A, START: the debug camera's scene jump). Prologue
    scripts press B once (hurries the flight to x3) and wait 3.5 s for it to land: the scene
    jump's target depends on whether the flight has landed yet, so it isn't reliable there.
  - Docker Desktop can drop its engine mid-run after a Windows restart ("dockerDesktopLinuxEngine
    ... cannot find the file"): start it again and wait for `docker info` to succeed.
  - Play starts in 1st person. Scripts written before that press Down after the boot wait
    to start from iso; `start_view.steps` checks the starting view.
  - Each `shot` takes ~130 ms, so back-to-back shots in 1/8 slow motion land ~1 game frame apart.
  - The `cpu` debug figure is a one-second average: wait ~2.5 s after a change before a shot.
  - Shots land in `tests/build/e2e` (git-ignored). Crop, zoom, montage and GIFs with the
    container's ImageMagick: `docker run --rm -v "${o}:/out" --entrypoint convert circuit-breaker-e2e ...`.
  - `.sh` and `.steps` files must stay LF (`.gitattributes`).
  - Run `docker ... /out/...` ImageMagick commands from PowerShell: Git Bash rewrites `/out`
    into a Windows path. For a glob (`montage /out/x/*.png ...`) use `--entrypoint sh` and
    `-c "montage ..."` so the container expands it: a list splatted from PowerShell made nothing,
    silently, and the old sheet was read as if it were new. Check the sheet's timestamp.
  - A view of the whole arena from above: break the loop (`arrival.steps`' presses) and shoot
    ~0.7-1.1 s after the third; the flight down passes over it as the walls rise. Pitching the
    debug camera by hand (`hold c`) gave a useless shot. To see a later round:
    `tests\e2e\film_round.ps1 -Round N [-Steps x.steps]` (builds with `BOOT_ROUND` flipped,
    films, makes a sheet, puts it back). **It deletes every loose `.png` in `tests/build/e2e`
    first** (sheets kept): run it last in a batch of films, or look at the others' shots before
    (2026-11-28: a bench and four films' shots lost that way, run again).
  - **Films must have LF line endings.** A `.steps` file written by Python on Windows in text mode
    gets CRLF, and `run.sh` in the container stops at its first line with `unknown step: wait_up`
    (it read `wait_up\r`). Write with `newline=''`, or `sed -i 's/\r$//'` after (2026-11-29).
  - **"Jump to" jumps at every R press**, and the value stays where it was after a jump: a second
    `press r 3` from CD hub is three jumps, and presses made while the city reloads (from the CD
    room) are lost, so it lands somewhere else. Set pause-menu switches before the first jump, or
    make a second film (`buses_wireframe.steps`, 2026-11-29).
  - **A film can be made by a unit test**: `cd_solve.steps`' presses come from
    `tests/test_cd_puzzle.c` (`the_film_plays_it_through`), which plays the solver on the real
    panel and checks the film's lines between two markers; when they differ it writes the right
    film to `tests/build/cd_solve.steps` to copy over. A solver's search that calls the same
    press code must switch the recording off (the jug search filmed its tries: 576 lines).
  - `run.sh` reads `BOOT_SCENE` from `src/features.h`, so `skip_prologue` (to play) and `start_intro`
    (to the opening flight) work whichever part the game boots into. A new prologue script starts
    `wait_boot`, then `start_intro`.
- Text printed with `jo_printf` stays on VDP2's text layer until it's written over: when a part
  of the game stops drawing its line (the status line in the prologue), blank it once on the way
  out, or the last message stays up.
- Turn camera GIFs: `tests\e2e\turn_gif.ps1` (check both rows start on the same turn frame).
- Fast boot on the PC: `scripts\run_fast_boot.bat` (YabaSanshiro's emulated BIOS skips the intro).
- **The benchmark is the frame-rate gate** (docs/BACKLOG.md SG-5, `src/game/bench.h`):
  `tests\e2e\run_e2e.ps1 -Steps bench.steps` (~3 min). One build (`BENCH 1`) boots on foot, goes
  round a fixed list of views with no pad, and ends on a green or red screen with a line a view.
  The script exits 0 green, 2 red, 3 no verdict. Run it before and after any change that could
  cost frames; add a view for any new slow place, marked `known` until its row is done.
  - `wait_verdict` reads the colour relative to the other channels: text and the black border
    pull the average down (green read ~(37, 156, 70)), and an absolute "G > 90, B < 70" missed it.
  - Making a bench film: `run_e2e.ps1` replaced every `#define BOOT_ON_FOOT n` line in
    features.h, an `#undef`/`#define` pair inside `#if BENCH` too. Put build-dependent logic in
    code (`BOOT_ON_FOOT || BENCH`), not in a second define the scripts' regex will hit.
- **Glitch checks on every frame** (SG-6, `tests/e2e/glitch.py`, proof film `flash_look_up.steps`):
  a `record` line records every frame (Mednafen `-qtrecord`, PNG codec); `flashes_from` /
  `flashes_to NAME` checks the stretch for one-frame flashes and stray colours, `holes_from` /
  `holes_to NAME` for the magenta back colour (`GLITCH_CHECK` build). A fault exits the film 4.
  Unit tests: `python tests/e2e/test_glitch.py`. Pure Python decodes a 704x480 frame fast enough
  (~150 frames in 2 s).
  - A VDP1/VDP2 mismatch during a move lasts the whole move, not a frame: compare colours against
    the still frames, not each frame against its neighbours. Hold still before and after a move.
  - Record with `-ss.correct_aspect 0`, or frames come out 10560 pixels wide and Mednafen crawls.
  - A colour-polling wait (`wait_up`) can be fooled by a build's own test colours: magenta is
    "more red than green" too. Bound the brightness.
  - Steps files must be LF: one written by Python in text mode on Windows gave `record\r`, and
    run.sh said "unknown step: record".
- **What fills VDP1: measure pixels by part** (SG-7): set `JO_COMPILE_WITH_PROFILER_MODULE = 1`
  in the makefile and the debug line's row 9 shows VDP1's pixels by part (`px`, utils/perf.h).
  - **A make variable with a comment after it keeps the space:** `X = 1 # note` is `"1 "`, and
    jo's makefile tests `ifeq (1,${X})`: the profiler silently wasn't built. Comments go on their
    own line.
  - jo's pixel estimate is per CPU (`__jo_profile_cpu[n].sum[JO_PROFILE_3D_PIXELS]`, never reset):
    split it with differences at marks; read the slave's through `JO_CACHE_THROUGH`, after
    `slave_draw_end`.
  - In the city the towers are ~85% of VDP1's pixels; the optional parts a few %. A smaller guard
    band did nothing there: our own cuts already keep the walls to the screen.
- **A roof cut off diagonally is VDP1 not finishing**, not a floor fault: jo sends far first and
  near last, so the roof underfoot is what's missing. The draw budget (game/draw_budget.h) leaves
  out the landmarks, then the arena, after a miss. Benchmark views stand still and can read
  `over 0` where running there misses: `roof_cut_run.steps`, the debug line's `over N/T` total.
- **Building or fixing a level for VDP1: follow docs/LEVELS.md** (Projects/circuit-breaker): the
  pixel budget (~350k jo-estimated a frame), the order to leave things out, and the checks. The
  worst frames are mid-jump (nothing hides the gap's depths), not standing views.
- **What the floor you stand on hides** (`game/floor_hides.h`): a convex cone from the eye through
  the floor. For an upright face, the hidden height at each end, joined straight, is safe (the
  hidden height is concave along a wall). Prove such rules with a soundness test against an exact
  answer (doubles on the PC): its first run found the floor's own height wrongly called hidden.
  **Test whole faces, not only points.** The point test passed while the game cut a wedge out of a
  wall. Each end was raised to the higher of the face's own foot and the hidden height, then joined
  straight; that max has a corner, and the line cut across it. `floor_hides_line` takes a limit only
  as a whole line, above the foot at both ends. Found by comparing shots with `FLOOR_HIDES 0`,
  then printing the side's numbers with `jo_printf` in a mirrored copy.
- **Before making a draw optional, see what's in it**: the draw budget's "landmarks" left out
  `level_sky_draw`, which also builds the skyline ring, and the sky's pink horizon showed on roofs.
  Check it with the budget forced on (`budget.dropped = BUDGET_PARTS` for one build).
- **Films can boot on the hub**: `boot_at hub` (BOOT_AT_HUB). `boot_at 0010` stands you on the
  lift's pad, and the lift takes you up at once.
- **Low Work RAM (2026-11-16): the city is 16 x 16 now.** `boot_at` codes stay row << 8 |
  column << 4 (`0800` the entry, `0EA0` the CD block's hub, `0880` the middle). The debug line shows
  the page (`at 0028_0000`). The table comes from `tools/ram_banks_plan.py --quick --c`. After any
  change to it, run `python tools/make_city_seen.py` (numpy, ~1.5 min). Its test checks every
  seventh roof, since all 256 would be minutes.
- **The plan's pictures for a phone:** `python tools/ram_banks_plan.py --png` (headless Edge, a
  profile folder each: one Edge still closing holds its own, and the next picture comes out empty).
- **A tool to plan a level before it's built:** `tools/ram_banks_plan.py` checks reach, every move
  both ways, the routes' shape, and sight. Sight by one hider at a time (the game's table rule
  today) differs hugely from the walls together (sight lines): 150 against 32. A maze's walls only
  hide as a whole.
- **A sure table where the walls hide together** (`make_city_seen.py`, 2026-11-16):
  - **From a point:** a tower is hidden if the angles it covers are all covered by hiders that are
    wholly nearer and higher in the view.
  - **From a patch:** occluder shrinking (Wonka et al. 2000). Shrink the hiders by ε and sample
    points every ε√2.
  - **Check it against sight lines:** the tool and the C test both cast lines from random eyes.

  The shrink is the price: it widens every street's slit. 3 x 3 points with ε 89 left 115 seen;
  7 x 7 with 30 left 77, against ~45 really seen. Measure before tuning: the old table's film
  showed 64 polygons at 119% CPU, so the cost was per tower, not per polygon, and a smaller table
  hardly moved the benchmark.
- **The streets have seen tables too** (2026-11-18, `city_seen_street`, `city_street_under`).
  Off a roof the game had no table, and a street jump drew every tower to the ground. The pieces
  are 250 along a street and its full width across, with each crossing whole: 497 pieces, 16.9 KB,
  a median of 79 towers seen. The eye over a piece is a jump over the highest roof beside it that
  you can stand on, because a lower eye sees no more. To find every piece with no eye limit, ask
  `city_street_under(..., CITY_STREET_NO_EYE)`. What's left mid-jump (508k px) is really seen: the
  tall guard pages either side of the street.
- **The profiler's px row:** S is the slave's part (the city's floor and boxes), w the master's
  world. Each is the worst frame of the last second, so two shots in a row repeat the figure: it
  isn't the frame in the shot. Grepping a build's output for "error" matches `-Werror` in the flags.
- **"vdp1 over" isn't only pixels** (2026-11-18). With `JO_FRAMERATE=1` the screen swaps at every
  vblank. A CPU that hands over its list late leaves VDP1 too little time, and the frame shows
  unfinished. On foot in the city the CPU is ~100-110% even stood on a roof. Look at cpu before
  px: 583k px on a roof missed nothing, 508k mid-jump at 120% CPU missed 6.
- **`pk 200%`** only means some frame took two vblanks: any late frame. It's not a spike.
- **To time a piece of a function:** borrow a readout slot that reads 0 in that place. In the city
  that's `mi` (the mirror), `bd` (bands) and `dm` (the drone model). Use `perf_part_add(PERF_MIRROR,
  frc)` round the piece and mark each line `// PROBE` so they all come out together. The boxes
  (`sd` ~57%) split as: hiders 11-13, `skyline_trim` 9-11, the other face work ~20, the per-tower
  tests ~15, the ordering 1-3.
- **The bench repeats exactly for one build** (2026-11-24): two runs of `bench.steps` on the same
  game.iso gave the same screen, pixel for pixel. One run per build is enough. But two *builds* aren't
  like for like where a drone is in view: the bench times views in frames, so a faster build reaches
  a later view with the patrols elsewhere (hub q0 113 to 67 on the bench, 88 to 77 a view like for
  like). For a view's own figure, cut `bench_views` to 12 copies of it (mark the lines `// PROBE`).
- **A bench where every view is `known` says PASS whatever happens**: read the late column, not the colour.
- **A profiler build sends every polygon down jo's C path** (`__jo_profile_pixels`: 3d.c, `fast = false`),
  so jo's `jo_3d_emit_polygon_call` and `__jo_3d_draw_polygon_slow` read high in a PC sampler profile
  of it. Rank jo's emission against the game's own code from the debug readout on a normal build.
- **Compare two PC sampler profiles in absolute samples**, not shares: with more late frames the same
  work is a smaller share. `pcprof.py STATE ELF 250` (the default 40 hides the small parts as 0).
- **PowerShell: `[IO.File]` calls use .NET's directory, not `Set-Location`'s**: give them absolute
  paths. A relative one silently read the jo-engine root, and a "watchdogs off" profile ran with them on.
- **What the watchdogs cost** (2026-11-24): `CITY_WATCHDOGS 0` turns them off for an A/B. 124 of the
  bench's 178 late frames, and 20-35 points of cpu in every city view. Placed by jo's matrix now
  (drone_draw.c), the beam's edges cut only by the planes the whole beam crosses, the scan line's
  sight lines against the near boxes only. What's left is the beam's sheet and the model's polygons.
- **A textured face cut by the CPU must stay a 4-corner quad that starts at its first corner**
  (2026-11-24, the city's piers): VDP1 puts the texture's top-left on the first corner listed.
  `frustum_clip` keeps the order but can start the list elsewhere (a cut by the screen's right edge
  came out B', LB, LT, T': the texture turned a quarter), and a cut across a quad's top partway
  along leaves 5 corners, fanned into quads that each get the whole texture (the piers leaned over).
  Turn a 4-corner result back; cut a 5+ again without the top and bottom planes, or draw it flat.
  And level.c's upright side (LB, LT, RT, RB) lays a texture on its side: its x runs up the wall.
- **A texture stays put on a wall only if the wall isn't cut along the texture's run** (2026-11-24,
  the city's piers sliding as you walked; the arena's walls never did): VDP1 has no UVs, so a cut
  quad gets the whole texture squeezed into what's left, and a cut that moves with you (the near
  plane, the screen's sides) slides it. Cut only where the pattern doesn't change (the piers: top
  and foot), and give the rest to jo whole: VDP1 cuts at the screen per pixel, and jo's near-only
  subdivision tiles what reaches past its guard band, each tile with its own piece. For the few
  sides beside you that cost nothing on the bench (`grey_side_add`, `side_planes`).
- **A line costs a face; a polyline's one depth breaks it** (2026-11-24, the watchdog's beam): its
  8 edge lines were a third of hub q0's late frames, whatever they were cut by. VDP1's polyline
  (4 corners, one command) cut 50 of 359, but jo sorts it by one depth for all four edges: by its
  middle the far edges went behind the see-through sides (dotted), by its nearest corner over a
  roof in front. Fine for an outline nothing can be between; not for one round a volume.
- **See-through sides must be cut at the screen, not the guard band**: their screen door makes VDP1
  walk every pixel off the screen too (the beam's: overruns 19 to 148). Solid faces are the other way.
- **Hand the slave whole objects, with shared state set on its side** (2026-11-24, the watchdog
  models: 287 late to 122 at hub q0, measured with the beam's polylines in). Shared attributes (colours, fog) set and drawn one after the
  other inside one slave job, never by the master meanwhile; anything that takes from a counter the
  master also uses (object_fog_quad's tables) worked out by the master first and handed over.
  `slave_draw_mesh_placed_here` places a mesh with whichever CPU's matrix runs the job.
- **A room seen from inside needs no sorting for its shell** (2026-11-25, the CD block's room): from
  inside a convex box no face of it covers another, so floor, walls and ceiling go in any order.
  Sort the shell by its farthest point (JO_3D_SORT_MAX) and what stands in the room by its nearest
  (JO_3D_SORT_MIN), and stop the floor and walls where furniture meets them (no face laid on another).
- **Every face costs ~0.8% of a frame at 60 fps** (clip, jo's transform, its sort): an orange strip on
  every roof edge within 2000 was 29 faces more looking out from the hub, cpu 108% to 131%. Within
  1000, 2 more. Count faces before adding a decoration to every box; fade it in by distance.
- **Leaving a big textured face for jo to cut costs the CPUs**: not clipping the city's sides by the
  screen's top and bottom (to keep their texture straight) made jo cut them in tiles: hub q2 cpu
  108% to 127%. Bisect such a change against the bench, one switch per run.
- **The same film can differ a lot from run to run when watchdogs are about:** the street jump
  missed 3 frames on one run and 11 on the next. Film twice before believing a change.
- **Slow motion (Z) doesn't slow the game on foot:** shots in it land at normal speed.
- **The walker's frame roofs** (`walker.c`, `WALKER_FRAME_REACH`): each frame copies out the
  roofs within a flight's reach and tests only those. That cut wk from 16-19% to 6-8% running.
  `walker_frame_narrowing = 0` turns it off, so the unit test can walk the same walk both ways
  and compare.
- **The seen rows are in the boxes' order, not the plan's** (2026-11-18): `city_seen_bit(tower)`, block by
  block, a block's four towers a nibble. Read a row with `city_seen_has(row, tower)`, never `row[t >> 3]`.
  level.c checks `grey_city_order` against it when the boxes are listed (a `jo_core_error` if they differ).
- **MSVC's C has no `_Static_assert`**: code the PC tests build (src/game) uses `typedef char
  name[cond ? 1 : -1];`. level.c (Saturn only) can use `_Static_assert`.
- **The PC tests build with warnings as errors (MSVC)**: `CHECK(SOME_CONSTANT != 0)` fails to compile
  (C4127, a constant condition). Check the value where it's used instead (`d.p.value[...] != CONSTANT`).
- **A puzzle's rules: search them before choosing numbers** (the CD block, 2026-11-25): a small
  breadth-first search in Python over the puzzle's states finds the fewest presses and the
  impossible rules (C2 dumping itself whenever it was over the power made the power unreachable),
  then the C tests search the same through the real code (`tests/test_cd_puzzle.c`).
- **SG-9's depth limit** (`jo_3d_set_depth_limit`): set before the first polygon of the frame (the slave
  starts drawing as soon as a mesh is handed over), in jo's units (world >> 2), and back to -1 before the
  mirror and the HUD: jo tests sprites against it too. A covering wall must be deeper than the near plane
  at every corner, or it isn't drawn and only VDP2 shows. The hole check can't see that: read the shots.
- **The pause menu's Wireframe** (last line, after Jump to): `jo_3d_set_wireframe` live, no build of its own.
- **The pause menu's Freeze view** (L seven times since 2026-11-29; 2026-11-25): paused, the debug camera draws only what your own view sent the frame you paused, cut where it was cut (level.c, `level_view_begin` keeps the frustum). Fly up and back (B + up, then down, C + down to look) to see work spent behind you or behind towers; R again shows everything for comparison, and the debug line's `poly` gives both counts. Film `freeze_view.steps`. Only what goes through `level_view` (the city, the corridor, the sky): the arena's walls and trails cull by their own rules.
- **jo's Logos/ folder** has the author's logos (logo-mark.png 240x160, ~2900 colours; 16 is close). jo
  has no splash screen; none's been asked for upstream (searched 2026-11-18).
- **Upstream's optional low Work RAM code** (`JO_COMPILE_WITH_LOW_WORK_RAM_CODE`, 2026-11): off here.
  If it's ever on, our `jo_add_memory_zone(0x00200000, ...)` would write over it: start from
  `JO_LOW_WORK_RAM_FREE`. Check `___jo_low_work_ram_end` in game.map (0x00200000: empty).
- **Landmarks and the city's ring** (2026-11-18): VDP1 draws far to near by each polygon's depth, so a
  landmark nearer than the ring is drawn over the skyline whatever its sort. Push it out (`landmark_behind_ring`)
  and it's behind; but the city is near world x +20 000, so pushing past the ring can run into jo's
  16.16 limit (+-32 767): then it's hidden below the ring's top instead.
- **Up the lift, CPU goes on faces, not pixels**: ~250 tower tops took the boxes from 27-49% to 71-94% of
  a frame. Join equal heights, and draw tops only near (`GREY_TOPS_REACH`), lids beyond.
- **Probing a value on screen**: `jo_printf(0, 11, ...)` lines under the readout, marked `// PROBE`, show
  40 columns only; a short film of 12 shots (probe_*.steps) reads them. Take both out after.
- **The mirror's cost is drawing the corridor twice, not cutting it to the glass** (SG-10, 2026-11-18):
  jo's far window clipped by VDP1 gave the same `mi` (35-50%) as the CPU's cut. Dropping a CPU cull plane
  lets more polygons through to be transformed. Before moving a cut to VDP1, check the cut is the cost.
- **jo's cells have no fog** (SG-11): static models with baked light. Our per-frame distance fog would
  have to rewrite their Gouraud tables each frame. Cells fit rooms built in jo's tools, not our city.
- **Signed shifts and variable shifts, the quick way** (`src/utils/fastmath.h`, 2026-11-19): `ASR(x, n)` for
  any signed `x >> n` (n not 1, 2 or 16) on a per-element path; `(unsigned)` it instead where the value
  can't be negative; `BIT_SET(byte, bit)` for a bit picked by a variable; `fast_udiv` (division unit, both
  operands 0 .. 2^31 - 1) for a division that must stay per element. Check with `slow_calls.py` after.
  The rewrite is only safe where the bracketed group is the shift's whole left operand: `a + (b) >> 8`
  shifts the sum. Python on Windows: raw strings for paths and backslashes (a `\u` broke two scripts),
  and pass long text through a file; a makefile line break written as a two-character backslash-n went in
  literally and the build looked for a file called `\n`.
- **Profiling both CPUs, function by function** (jo's PC sampler, 2026-11-19): set the film's boot settings
  in features.h by hand (so run_e2e films that build, not one of its own), `JO_COMPILE_WITH_PROFILER_MODULE
  = 1` (without it `jo_profile_sampling_start` is an empty macro), `$env:PCPROF_FRAME='2'` (the makefile
  passes it as JO_TEST_PCPROF_FRAME), build, copy game.elf aside, film a `.steps` ending in `savestate NAME`,
  then `python tests/e2e/pcprof.py NAME.mc0 game.elf`. main.c keeps the heap out of the histograms (the top
  128 KB of Low Work RAM). Mednafen's states land in /tmp/mednafen/mcs in the container; F5 must go to the
  focused window (`xdotool key F5`, not `--window`). Put everything back after, and unset PCPROF_FRAME.
- **Before moving work to the slave, find what makes the master wait for it** (2026-11-24): giving the
  slave three of the city's blocks in four left it 49% idle, but the master then sat 16% of its frame in
  `jo_core_wait_for_slave`, at a wait before the sky only there because the sky changed `level_view`
  for a moment. Giving that change its own copy of the view removed the wait: mid back 135% to 107%,
  44 late frames to 0. Shared state a job reads must not change until it's done: copy it, don't wait.
- **`sidle` near 0 doesn't mean the slave is busy**: the sampler showed it 62-87% idle in jo's job wait while
  the master ran at 100-120%. Measure before moving work between the CPUs.
- **A jo_malloc block that doesn't fit High Work RAM goes to Low Work RAM, silently** (2026-11-19): main.c
  gives jo Low Work RAM as a second zone. `corridor_memory` grew to 108 888 bytes and landed at 0x0020_0008:
  every view slowed (Low Work RAM reads at about half speed). After growing a big allocation, print its
  address once on the readout (0x060..... is High Work RAM). Split a big block in two rather than grow it.
- **Work shared between the CPUs: wait only when there's something to wait for.** A `slave_draw_wait()`
  every frame (before the sky changes `level_view`) stopped the master in the corridor, where the slave's
  glass and boxes used to overlap the sky: the bench's corridor views went from 0-16 late to 49-68. Wait
  only in frames the slave was given the shared work (`level_city_shared`).
- **What a slave job may touch** (level.c, grey_groups_draw): only state set before the job is queued and
  not changed until it's waited for, and only its own output. Every function it calls that writes takes
  the mesh to write to (no global `grey_out` on the slave). A flag the master sets (the stairs' profile)
  is read only after an index test that a city box never passes.
- **Get somewhere fast to test it** (2026-11-17): the pause menu's first line, "Jump to" (START,
  R for each place; `game/jumps.h`; first since 2026-11-29, when every film's presses were
  rewritten for the new order by replaying the menu's cursor). It works from the opening and the race too (it
  boots on foot first), so a film can `wait_boot`, then jump, with no `boot_at` rebuild.
  `jumps.steps` shows the presses.
- **Is it this feature's frames?** Run `bench.steps` twice, once with the feature's own switch off
  (e.g. `CITY_WATCHDOGS 0` in city.h), and compare the late counts. The watchdogs: 155 late without,
  334 with, and a part far from any drone (`ds` at the SCSP, 26%) means something isn't culled.
- **The hole check can't see VDP1 running out of time** (2026-11-17): an unfinished frame shows the
  VDP2 board where the nearest polygons should be, not the magenta back colour, so `holes_to`
  passes. Read `vdp1 over N/T` on the shots, and `px` in a profiler build (row 9; crop rows ~140-270
  of a 704-wide shot to read it). Mid-jump over a street was 606k px against 326k stood on a roof:
  with no roof under you the seen table and the floor hiding are both off.
- **`boot_at` and "Jump to" set the checkpoint** there: a film caught by a watchdog starts again
  where it booted, not back in the corridor (it did, and a city film filmed the corridor).
- **Walls are square to the walker** (`walker.c` `depth_in`): a wall's end stops you while your
  middle is within `WALKER_RADIUS` of it either way, corners too, not by a circle. A test at exactly
  the radius from a wall's end is still blocked.

## Editing files here

- Python run on Windows writes CRLF (text mode). Git normalises the C files on commit
  (`core.autocrlf`), but `.steps` and `.sh` are read straight from the working copy by the E2E
  container: open them with `newline=''`, or strip the CRs after with
  `sed -i 's/\r$//'`. Check with `file`.
- Bash heredocs mangle backslashes, and long `sed` patterns break easily. For multi-line or
  backslash-heavy edits, write a Python script to the scratchpad with the Write tool and run it.
  A Python heredoc in the Bash tool lost `\\` (it became `\`, breaking `'..\\src\\'` and
  `"\\\n"`): use the Write tool for the script, or `chr(92)`, or just the Edit tool.
- Measuring a screenshot: E2E shots capture Mednafen's window: 906x720, the whole 320x224 picture
  at 2.83 px across and 3.21 down per Saturn pixel (TV aspect: pixels are ~1.13x taller than wide,
  so a square of pixels shows as a tall oblong; the radar widens x by 9/8). Before 2026-10-28 shots
  were a 906-wide crop of the desktop: 73 px of border on the left, the right 15 Saturn px missing. Find edges with ImageMagick `-crop 906x1+0+ROW +repage txt:-` and list
  colour changes. A host "probe" (a scratch .c calling src/game, built with cl through a .bat
  that copies run_tests.bat's vcvars lines; no gcc on PATH) shows what the clip code really
  keeps. The trail hole was found by comparing shots built with different values (5/10/20).
- When measurements don't fit one model, solve for the hidden offset: the hole's screen position
  at cuts 20/10/6 (97/132/153 px) fitted x = 160 * 25 / (cut + 20), i.e. a 90 degree view with
  the eye 20 behind the cycle. `initCamera` had SGL's eye at z 5 looking at the origin: 5 SGL
  units = 20 world at 1/4 scale. My first reading ("the view is 125 degrees") was wrong: check a
  theory against every measurement, not one.
- `run_e2e.ps1` needs `powershell -NoProfile -ExecutionPolicy Bypass -File tests\e2e\run_e2e.ps1 -Steps x.steps`
  (scripts are disabled by policy when called with `&`).
- Don't edit files with PowerShell's `Set-Content -Encoding utf8`: Windows PowerShell 5.1 adds a
  byte-order mark (it did to main.c). Flip a `#define` for a test build with `sed -i` in Bash.
- A Python heredoc in the Bash tool turned `\n` in a C string into a real newline again
  (2026-11-28, twice): for C text with escapes, use the Edit tool.
- In the Bash tool `python3` is Windows' Store alias ("Python was not found"): run `python`.
- Splicing a file between two markers: find the end marker *after* the start
  (`s.index(end, start)`). A forward declaration matched first and the splice duplicated 1,500
  lines of level.c (2026-11-28; undone by rebuilding it from the damaged copy). Check the diff's
  size after any scripted edit.
- The unit tests from PowerShell: `& Projects\circuit-breaker\tests\run_tests.bat` (full path). `cmd /c run_tests.bat`
  from the tests folder said "not recognized".
- E2E shots are palette PNGs of 4 bits a pixel, and there's no Pillow: a contact sheet in Python
  has to unpack the low bit depth (a scratch decoder that assumed 8 bits failed).
- Many files are CRLF. Edit with Python reading `newline=''` and writing the same line ending
  back, or use the Edit tool.
- Debug readouts: a temporary `jo_printf` line marked `// TEMPORARY TEST`, then grep for that
  marker and delete it. On-screen numbers settled questions faster than guessing (e.g. proving
  the curve's drops matched the PC, finding where an interrupt vector pointed).

- The user's local Mednafen (`%USERPROFILE%\.mednafen\mednafen.cfg`) has the Saturn pad remapped
  for a laptop: WASD d-pad, A/B/C = J/K/L, X/Y/Z = U/I/O, L/R = Q/E, Start = Enter (backup:
  `mednafen.cfg.before-remap`). The Docker E2E Mednafen keeps the defaults (numpad), see run.sh.
  Keys are USB scancodes (a = 4 ... z = 29); edit only while Mednafen is closed (it saves on exit).

## Saturn / SGL / jo facts that cost time

- **Shadows on a VDP2 floor** (2026-12-03, Zhou's, `kept_draw.c`): polygons coloured
  `JO_VDP2_SHADOW_COLOR` plus `jo_vdp2_enable_shadow(JO_RBG0_SCREEN)` halve the floor under them,
  in our 16-bit frame buffer too (jo's display modes sample; the fighters sample is 8-bit). Build
  them with `jo_3d_set_mesh_polygon_color` / `jo_3d_set_mesh_color` (unlit, no gouraud: either
  changes the code). Overlaps don't darken twice. Draw them with a big depth bias (4000) so they're
  drawn first, or their pixels punch the shadow colour through whatever's on top (his feet). The
  master's bias doesn't reach the slave's draws (`jo_3d_slave_set_depth_bias` is its own).
  - **A pose shadow = a stand-in on the same skeleton, flattened.** jo composes matrices only from
    turns, scales and moves, but a squash along the light is one: turn the light's level part onto
    +y, scale (1, n, 0), turn x by phi, turn back (tan phi = -b, n = sqrt(1 + b^2), b = the light's
    level length over its drop). jo's ops multiply on the right (rows are the local axes,
    3d.c `jo_3d_matrix_translate`), rotations anticlockwise. A zero scale is fine: culling is by
    screen winding. Check a new squash in a loud colour first (magenta), then the shadow colour.
  - **`jo_3d_model_draw_pose` takes another model's pose** when the bones match in number and order:
    a stand-in with `'animations': []`, `'skin': false` (tools/make_zhou_shadow.py).
  - **Far away, nothing is culled**: under a pixel, jo can't tell a polygon's front from its back.
    Zhou paused from the CD room's camera: 964 sent, 963 kept, 969 commands. Past jo's 955 a frame
    is the error screen. A draw distance for anything that adds commands.
  - **Check a shadow close up with an A/B**: by Zhou's side VDP1 read 86-90% busy, with or without
    the shadow (`SHADOW_NEAR 0` for the B film): his own polygons by the camera, not the shadow.

- **Never display a VDP2 screen you haven't set up** (2026-11-26): jo's master since the
  2026-11 merge sets NBG1's bitmap up only on its first drawing, so `GAME_SCREENS` with NBG1 in it
  displayed a screen with no map: VDP2 reads its pattern names from address 0 (bank A0). Behind
  the floor jo's check skips A0 (RBG0's bank), but the CD room's glows hide RBG0 and map in B0:
  `jo_vdp2_check_pattern_name_banks()` stopped the game, "VDP2 maps in A0 and B0", on the lift.
  **The films missed it**: they boot past the intro's terminal, the only place that calls
  `jo_set_displayed_screens(GAME_SCREENS)`. To test a path the films skip, put the call it makes
  in a temporary build (here, after `init_3d_planes()`) and film the same steps with and without
  the fix.
- **jo-engine 2026 has no SGL** (circuit-breaker moved on 2026-11-08, branch
  `feature/jo-engine-2026`). Notes below that name SGL are history unless they say otherwise.
  What took finding out:
  - SGL's types are jo's under new names, same memory layout: POINT -> `jo_pos3D_fixed` (`.x`,
    not `[X]`), POLYGON -> `jo_3d_polygon` (`.normal`, `.vertices`), ATTR ->
    `jo_3d_polygon_attribute` (flag/texno/atrb/colno/gstb/dir -> plane/texture_id/draw_mode/
    color/gouraud_table/direction), PDATA's pntbl/nbPoint/pltbl/nbPolygon/attbl ->
    points/point_count/polygons/polygon_count/attributes. Sort codes keep their values
    (SORT_BFR 0 = `JO_3D_SORT_PREVIOUS`, MIN 1, MAX 2, CEN 3 = `JO_3D_SORT_CENTER`);
    sprPolygon/sprLine -> `JO_VDP1_POLYGON`/`JO_VDP1_LINE`; CL_Gouraud ->
    `JO_VDP1_COLOR_CALC_GOURAUD`. The rename was a script (no layout change, so no surprises).
  - slSin/slCos -> `jo_sin_angle`/`jo_cos_angle` (same jo_angle, 4096-step table). There's no
    tan of a jo_angle (`jo_tan` takes whole degrees): `src/utils/angles.h` `angle_tan` =
    sin/cos with `jo_fixed_div`, the SH-2's divider. slRotX/slScale/slPerspective by an angle:
    jo's `__jo_3d_rotate`/`__jo_3d_scale`/`__jo_3d_set_perspective` ("internal", still public in
    v2026.2), wrapped in that same header. slConvert3Dto2D -> `jo_3d_transform_point` then
    x * `jo_3d_get_projection_distance()` / z. slZdspLevel -> `jo_3d_display_level`.
  - **jo uses SCU DMA level 0 every frame** (the VDP1 command table): the floor fog moved to
    level 1. Levels 1 and 2 are free (CD reads use the SH-2's own DMA).
  - jo writes VDP2 registers from a shadow copy in VBlank, only the ones it changed. It has no
    calls for the line colour screen: LCTA and LNCLEN are written directly; CCCTL through
    `jo_enable_screen_transparency(JO_RBG0_SCREEN, 0)`. jo's coefficient table no longer carries
    line colours (no K_LINECOL to undo).
  - VDP1 RAM: textures from 0x10000 (was 0xE1C0), up to 0x7E4F8 (v2026.2; 0x7E6F8 in v2026.1);
    jo's sprite shading tables from 0x7E4F8 (v2026.2: they were at 0x70000), its 3D's at 0x7E700
    and 0x7FF00. Ours at 0x70000-0x75808 still fit. Command tables at 0x20 and 0x8000,
    turn about: LOPR reads 0x1000 more in the second (`perf.c` masks it).
  - `JO_FRAMERATE = 1` now swaps VDP1's buffers every VBlank, finished or not: a frame VDP1
    can't finish loses its last commands (the HUD). `JO_FRAMERATE_DYNAMIC = 1` swaps only once
    drawn, as SGL did; the game steps by `perf_last_frame_vblanks`.
  - jo zeroes its polygon counts (`jo_3d_get_displayed_polygon_count` etc.) at the end of each
    frame, after our callbacks: read them at the frame's end, not the next frame's start.
  - v2026.2: A+B+C+Start and the CD tray opening go back to the BIOS menu by default
    (`jo_core_set_restart_game_callback` / `jo_core_set_cd_tray_open_callback` to change it).
    With `JO_DEBUG`, the master CPU traps reads and writes to the first 4 KB (NULL pointers):
    a crash there is a real bug, not jo.
  - `start.S` clears all of BSS: jo's old quarter-clear bug (byte count from int pointers) is gone.
  - jo gives jo_malloc all free high Work RAM itself; SGL's 0x060C0000 limit is gone. Low Work
    RAM is still unused by jo (main.c adds it).
  - **The CPU cost on foot, and how it was won back** (2026-11-08). After the port the yard
    took cpu 91-107% (52-60 fps); under SGL 66-81%. SGL had shared polygon work with the slave
    SH-2 without being asked; jo does all of it on the master. Measured: jo's draw calls were
    ~40% of a frame (~1000 cycles a polygon), every polygon on jo's fast assembly path (none cut,
    none in parts: `JO_TEST_PATH_COUNTS`), the meshes in high Work RAM. The SCU DSP for vertices
    (`jo_3d_enable_dsp`) changed nothing. What did:
    - `JO_COMPILE_WITH_DUAL_CPU_MODULE = 1`: jo sorts and sends the VDP1 commands on the slave
      (outside our `cpu` figure, but in the frame's time: the late frames went from ~27 to 5);
    - `src/slave_draw.c`: the corridor's floor and boxes handed to the slave as they're built
      (`jo_3d_slave_begin`, `jo_core_exec_on_slave`, `jo_3d_slave_mesh_draw`,
      `jo_core_wait_for_slave`, `jo_3d_slave_end`): cpu 93-106% -> 54-84%. Only meshes with
      arrays of their own, drawn once a frame: the slave reads them while the master goes on.
      jo clears the slave's cache before each job, and both caches write through, so what the
      master wrote before handing a job over is what the slave sees;
    - `JO_FRAMERATE = 1`, not `JO_FRAMERATE_DYNAMIC`: in its manual frame change jo clears each
      frame with a whole-screen polygon, ~4 ms of VDP1, and VDP1 became the limit (48-52 fps at
      busy 96-100%). Mode 1 lets VDP1 erase for free, but a frame VDP1 can't finish is shown
      with its nearest commands missing ("vdp1 over" counts them: 0 in every film of play).
    Now: the yard 60 fps throughout at cpu 40-72%, the doorway 60 (was 30-45), `stairs_perf`'s
    platform lip 60 (30 even under SGL). There the master waits ~9 ms for the slave: the slave
    is the busier CPU.
  - **The VDP2 floor (RBG0) on jo 2026** (2026-11-08: the grid ~10x too big, iso lines at odd
    angles, no sky). jo's maths (vdp2.c `jo_vdp2_set_rotation_matrix`) is right for any matrix,
    but VDP2's registers aren't: matrix entries A-F are 4 x the texels per matrix unit and VDP2
    keeps sign + 3 integer bits (under 8, or they wrap); the position (Mx, My) under 8192 texels;
    and the zoom comes from a table of 128 / address, coarse when the floor is far (big depths in
    matrix units: bands of rows jump, a dashed grid). Under SGL the floor was drawn in the world's
    1/4-size matrix: 32.8, wrapped. Now main.c's floor block undoes the world's matrix and does
    its own: the world at 17/16 (>> view_floor_shift), so 1.93 texels a matrix unit (7.7), and
    the camera's place within 16 tiles (`floor_wrap`). The sky (plane B, `draw(false)`) is drawn
    before `jo_3d_camera_look_at`, as in jo's plane sample: after it, the camera's -z made it
    wholly transparent.
  - **Single-sided polygons (`JO_3D_SINGLE_PLANE`) face by their winding on screen in jo 2026**
    (clockwise = front, 3d.c), not by their normal as in SGL. The cycle's cube had its outsides
    hidden: its faces are now listed the other way round (main.c `load_player_model`). Checked
    with the top face red and the bottom green, seen from iso.
  - **A mesh with an 8-bit texture takes the current sprite palette** (`jo_3d_set_mesh_polygon_texture`
    sets `color` from `jo_sprite_set_palette`'s), not the texture's own: the cube came out near
    black on jo 2026's bank 0. It's given WALL1.TGA's palette (`plane1_palette_id`). WALL1.TGA is
    navy and purple with white outlines: the grey cube of the SGL builds was another palette by
    accident.
  - **A `JO_3D_SORT_PREVIOUS` chain needs its first polygon drawn.** jo skips a polygon that's off the
    screen before giving it a key, and the chain then takes the key of whatever came before it in
    that CPU's list (on the slave: near 0, the nearest there is). The glass floor's anchor, a dot at
    its deepest point, sat on the edge the floor's cut to (frustum.h's sides are a little wider than
    the screen): facing across the corridor the whole floor was drawn over the grey boxes and the
    map. It's now straight ahead at that depth (level.c `level_ahead`; floor_chain.steps films it).
    Not jo's clipped-part rule (after a polygon cut into parts, `previous_polygon_z` becomes its
    nearest corner): changing that in 3d.c made no difference here.
  - **Arena wall textures need jo's texture tiles near the camera**: jo cuts a polygon that goes past
    its guard band (512 px; SGL allowed 1023, which `wall_clip` was tuned to), and VDP1 stretches
    the whole texture over the cut shape: a band of horizontal lines atop the near wall and a step
    in its foot. `jo_3d_set_texture_subdivision_near_only` on the three wall textures (level.c)
    cuts those polygons into textured tiles instead. edge_1st.steps' `edge_1st_along` shows it.
  - **Mednafen open on game.iso makes every build fail**: make's clean can't delete it ("Error 1",
    not ": error"), the old disc stays, and films ran on it unnoticed. run_e2e.ps1 and
    film_round.ps1 now stop unless game.iso is newer than the build's start.
  - **A mirror on VDP1 is the scene drawn twice** (level.c, 2026-11-09): reflect the frustum
    (flip the plane normals on the mirror's axis, eye too: offsets stay, they're from the eye),
    cut the world as it is to that, then draw it inside a reflecting matrix (translate, scale -1,
    translate back). The glass's outline goes in the screen planes' slots, so all existing cuts
    honour it; the reflected eye's near plane is spare, so it became the reflection's depth limit
    (drawing all of it cost 41% of a frame). jo's polygons are dual-plane, so the flipped winding
    doesn't cull them. To see where a second pass lands, paint it one flat colour for a build:
    the dark corridor reflected looked like nothing at all until it was green.
  - **Every polygon is ~0.45% of a frame of jo's work, whoever draws it** (2026-11-10): the body's
    28 polygons in the mirror cost 12% on the master, and the same handed to the slave (the
    mirror pass already keeps it busy, and the master waits for it). Count polygons before
    anything else; a rim as a chained polyline doubles a thing's count.
  - **Finer than whole units with the same clipper** (level.c, `level_body_draw`): the frustum's
    planes are measured from the eye, so a copy with the eye and every offset x16 cuts points
    given x16. Near the eye a whole unit is 8 pixels: the body's joints would judder without it.
  - **run_e2e.ps1 builds only when it switches BOOT_ON_FOOT** (a `wait_boot` film on an on-foot
    build, or the reverse). Otherwise it films whatever game.iso is there: after changing code,
    run `scripts\compile.bat` first. To film old code against new, put the old file in place with
    `cmd /c "git show HEAD:path > file"`: PowerShell's `git show | Set-Content -NoNewline` joins
    the lines into one, and the first `//` comment swallows the rest (a failed build, 2026-11-09).
  - **The walker's traps are found faster on the PC than in films**: random walks over the real
    corridor, boxes and city (`corridor_walker_area`), checking every so often that 8 headings
    still lead somewhere. It found landings that leave you inside a wall's 40-unit margin, where
    every step had counted as into the wall (fixed: `wall_in_way` in walker.c). No gcc on this
    machine or in the e2e container: build such a probe with MSVC (vcvars64, as run_tests.bat).
  - **run_e2e.ps1's rebuild stopped on a compiler warning**: under `$ErrorActionPreference = "Stop"`
    the warnings on a native command's stderr raise. Join them inside cmd (`compile.bat 2>&1`).
  - **A film chained after a build with `&&` didn't run**: the PowerShell build step's exit code
    stopped the chain, and the old shots looked like "no change" twice. Check the shots' times.
  - **Pushing from this machine**: no SSH agent, so `git push` to the SSH remotes fails. `gh` is
    signed in: push one branch over HTTPS without changing any git config with
    `git -c credential.helper= -c credential.helper='!gh auth git-credential' push https://github.com/alfanhui/joengine.git <branch>`.
    Upstream PRs go from a worktree on `upstream/master` (CLAUDE.md, "give back upstream").
  - **jo's profiler** (`JO_COMPILE_WITH_PROFILER_MODULE = 1`, `jo_profile_get(JO_PROFILE_3D_...)`)
    uses the same FRC as `perf.c`, which zeroes it every frame: its clip figure came out as
    garbage. Timing jo's draw calls with our own `perf_part_add` agreed with its vertex and
    polygon figures. `JO_TEST_PATH_COUNTS` (in `_CCFLAGS`, then a clean build) fills
    `__jo_3d_path_counts[8][4]`. jo's profile.c calls `jo_core_exec_on_slave` without the dual
    CPU module (an implicit declaration warning): fixed upstream in PR #106.

- VDP1 maps a texture onto a 4-corner quad linearly, not in perspective: a circle texture on a
  trapezoid comes out a dome (the user: "a bent bicycle tyre"). For perspective, cut it into
  bands, each on its own projected quad. Each jo sprite call costs ~700 SH-2 cycles (~0.15% of a
  frame): 40 calls for one HUD widget was 6% CPU. Count sprite calls like polygons.

- Draw order: VDP1 has no depth buffer; SGL sorts every polygon by one depth (jo's setters write
  SORT_CEN: the centre). Long pieces next to small objects sort wrongly. `SORT_BFR` (low 2 bits
  of ATTR.sort, 0) puts a polygon at the previous one's depth: an anchor quad first, then the
  object's faces with BFR, sorts a whole object as one. Then faces must be `Single_Plane` with
  real normals (SGL culls back faces by the normal; static_mesh used to give every quad 0,1,0).

- SH-2: no divide instruction, no FPU. See CLAUDE.md "avoid division". Shifts are free only by
  1, 2, 8 or 16 bits. Measure on hardware; the PC hides the cost.
- SH-2 (Hitachi SH7604, ~28.6 MHz) parts worth knowing. Two of them, each with its own set:
  - Multiplier (MAC): 32x32 -> 64 multiply and multiply-accumulate in a few cycles. Fast, so
    "x1024 then shift" fixed point is cheap.
  - Division unit (DIVU): memory-mapped, ~39 cycles. GCC never uses it (it calls `__sdivsi3`).
  - Cache: 4 KB, 4-way, 16-byte lines, instructions and data together. Can be split as 2 KB cache
    + 2 KB fast on-chip RAM: a scratchpad for a hot loop's tables (unused so far).
    Address + `0x20000000` reads around the cache: how one CPU sees the other's writes.
  - Its own 2-channel DMA (separate from the SCU's), free-running timer (the main CPU wakes the
    second through its input capture), watchdog timer, 16-level interrupt controller, sleep mode.
- **Which chip limits the frame**: debug line 7 (`vdp1 over busy cmd v`, `game/vdp1_gauge.h`)
  reads VDP1's own status registers. `busy` near 100 means VDP1 was still drawing when the CPU
  finished: cut pixels, not CPU. At 60 fps with `over 0` it just means VDP1 is the slower chip but
  fits. Use it before guessing from "low cpu, low fps".
  But `busy` high with `cpu` over ~85% means both chips are short, and it can't say which more:
  the city's view down the corridor (30 fps, busy 90, cpu 95%) went to 60 with any one part
  taken away, each removing CPU work and VDP1 pixels both. Settle it with one-thing-off builds
  (below), not the gauge. (2026-11-04: an exact cut at the screen's edge, VDP1-only, changed
  nothing there: the "diagonal fill lines past the guard band" theory was wrong for it.)
- **Culling can cost more than it saves.** The first occlusion cull of the arena's walls
  (`game/occluder.h`) took 48 polygons off and the frame got *slower* (cpu 95 to 101%): ~400 box
  tests a frame, each 3 walls x 5 planes. Fixed by testing the biggest thing first (a whole side,
  block or run: one test), finding a run's hidden ends by halving (hidden-ness only falls as a
  box grows), and stopping each test at its first failed plane (the wall's own plane first).
  Time a new cull on its own (borrow an unused `perf.h` part, e.g. `bd`) before believing it.
- **Only test the planes that can hide the thing.** A portal's sill can't hide the floor it's the
  edge of (or anything standing on it, eye above it); a jamb on the side wall you're not beyond
  can't hide anything inside the room. Tested anyway, they send pieces to the clipper for nothing.
  Prove such a claim with a unit test of the geometry (`test_frustum.c`), not by eye.
- **Detail past where it shows, through a portal, is the cheapest cut**: from the city, the
  doorway's floor tiles past their outlines (1000) went to the far glass: ~5% CPU, the view to 60.
  Culling more exactly gave ~1-3% each.
- **The part figures include interrupts.** Each part is timed by the FRC across whatever runs
  meanwhile, so SGL's vblank interrupt landing in a part counts in it (and the "worst frame in a
  second" picks exactly those frames): `fl126` with `pk 106`, and `fl` fell to 22 just by timing a
  loop inside it. Trust `cpu`, `late` and one-thing-off builds over a part's peak.
- **A film that reads the same digits as the last one didn't run.** A failed build leaves no
  game.iso, and cropping the old shots gives the last film's numbers again. Make the script stop
  when the build line has no `game.iso found`.
- Judge "it looks the same without X" side by side, at full size: the arena's walls looked
  absent from the doorway view, but its top rises above the corridor's walls (dark on dark).
- The `cpu` figure stops at `draw_3d`'s end: jo's own work after it (sorting and sending the
  commands; SGL's slSynch before 2026-11-08) isn't in it. jo 2026 transforms and cuts each mesh
  during `jo_3d_mesh_draw`, so that is in it. A
  frame at ~85% average / ~100% peak already misses the vblank; aim for ~75%.
- The debug line's part figures (`ar co sd tp fl ...`) can read more than the `cpu` peak (`fl126`
  with `pk 107`; a temporary check showed the FRC isn't reset mid-frame, cause not found). Read
  them as relative, and trust one-thing-off builds: a temporary `int tt_exp` switch skipping one
  draw call each, flipped with `sed` by a scratch script that builds, films and crops (four
  builds in ~8 min in the background).
- E2E turns don't land the same run to run, and turning depends on the pauses: one `hold right
  2.2` turns less than eleven `hold right 0.2` with shots between (the turn eases in each press).
  To return to a view another film reached, copy its presses *and* shots, then nudge.
  `doorway_perf.steps` does so, then sweeps left in 0.1 s steps with a reading at each.
- Performance hunting: the debug readout's "cpu" is our callbacks' time (game logic plus handing
  polygons to SGL; not VDP1 drawing), so a rise with flat polygon counts is CPU work. Anything
  looping over every trail segment runs several times a frame (each rider's collision, each bot
  query, radar, pieces, occlusion): keep the per-segment work to comparisons. Measure fast with
  `stress_cpu.steps` (X fills a 64-corner trail at once) and confirm with `busy_play.steps` (2 min
  of turns); a one-line early `return` in a suspect function, built and measured, beats guessing.
- The second SH-2 is off in our build (`JO_COMPILE_WITH_DUAL_CPU_MODULE = 0`). Turned on, jo runs
  `jo_core_add_slave_callback` functions alongside the main callbacks and waits for them before
  drawing (`jo_engine/core.c`). It isn't 2x: both CPUs share one bus. SGL may already use it
  internally (its polygon count is written from there: the flaky `displayed` readout).
- VDP1 vertices must stay within -1024..1023 or they wrap: keep near wall/trail corners in front
  of the camera (`wall_clip`). SGL projects points behind the camera and distorts the quad.
- VDP1 textures: width a multiple of 8, height at most 255. No perspective correction inside a
  quad, so long quads near the camera bend: split them into short pieces.
- Thin texture lines minify badly far away: identical pieces drop the same texture rows and
  look fine, but any 1-pixel height difference between neighbours (a curve, a wall at an angle)
  drops different rows and the lines jump. Fix with a coarser texture for far LOD pieces.
- jo gives every 8-bit VDP1 sprite the first TGA palette, so wall textures are 24-bit.
- Disc file names are 8.3 (`WALL_BASE.TGA` failed; `WALLBASE.TGA` works).
- SGL stops drawing polygons a little under 8192 units deep. The world is handed to SGL at
  1/4 scale (`VIEW_WORLD_SCALE`), and `slZdspLevel(7)` keeps near pieces from being dropped.
- (SGL) jo's `JO_VDP2_LINE_COLOR_TABLE` sat at the start of VRAM B1, on SGL's text font: the
  line colour table is allocated with the floor's cells (`JO_VDP2_RAM_CELL_RBG0`) instead.
- VDP2 line colour in additive mode can only brighten: it can fog to a glow, never to black.
  Ratio mode (`CC_RATE`) with a black line colour does fog to black; ratio 31 = black, 0 = floor.
  The ratio is one register (CCRR, 0x25F8010C) for the whole screen.
- jo's 3D sky (`jo_background_3d_plane_b_*`) isn't a separate screen: it's RBG0's rotation
  parameter B, the floor's own screen. Anything done to RBG0 (fog, line colour) reaches it;
  per-row effects must leave the rows above the horizon alone.
- VDP1 Gouraud shading (`src/object_fog_vdp1.c`): ATTR.atrb |= CL_Gouraud, ATTR.gstb = table
  address / 8. Tables are 8 bytes (4 RGB555 colours, one per Vertices[0..3]) from VDP1 RAM
  0x70000 (gstb 0xE000); jo's sprite shading uses the first ones. Each channel adds
  (value - 16): 16 = no change, so it can only dim by 16 of 31 steps, never to black.
  VDP1 draws a frame behind the CPU: per-frame tables need two sets, alternating.
  jo's textures may grow up to 0x7E6F8 (jo 2026), through the table area: check `jo_sprite_usage_percent`.
- SGL reads a mesh's attributes during `jo_3d_mesh_draw` (slPutPolygon): shared ATTR arrays
  can be changed between draws in a frame (the iso cutaway and the wall fog rely on it).
- SGL drops polygons and sprites nearer than its screen distance / 2^slZdspLevel (level 7:
  /128). Screen distance grows as the FOV narrows: 1.25 SGL units at 90 degrees, 2.2 in iso
  (60). A HUD sprite at depth 2 vanished in iso; 4 works (the world's nearest is 5).
- `DEGtoANG()` is a float macro: fine with constants, but with a variable it's software float
  at runtime. Degrees to ANGLE: x 182 (65536 / 360 = 182.04). jo's headers don't declare
  slSin/slCos/slTan (gone with SGL: `src/utils/angles.h`).
- Screen-space rectangles (HUD): `jo_sprite_draw_4p_fixed(sprite, corners, depth, true)`
  takes pixels from the screen centre, no perspective. A solid 8x8 texture from
  `jo_sprite_add` stretches to any size (`src/hud.c`).
- Per-row VDP2 register changes: use **SCU DMA started by HBlank** (`src/floor_fade_vdp2.c`),
  not an HBlank interrupt. The interrupt hung the game when unmasked at start-up, and unmasked
  later it fired only ~2 times a frame (SGL rewrites the SCU mask). Facts that cost hours:
  - The DMA fetches RAM 4 bytes at a time. Move whole 4-byte entries (count 4); a 2-byte
    transfer leaves the read address part-way through a word and the rows drift.
  - HBlank also fires on the blank rows, so the table needs padding at the front and a restart
    every VBlank from the live row counter.
  - The row counter latches when **EXTEN (0x25F80002)** is read, not TVSTAT. VCNT isn't doubled
    in non-interlace; during vsync it jumps so it reaches 511 just before row 0 (so HBlanks left
    = 512 - VCNT there, 263 - VCNT before vsync). Source: Mednafen's `ss/vdp2.cpp`.
  - The picture is 224 rows in Mednafen although jo's `JO_TV_HEIGHT` is 240.
  - Mednafen's source (libretro-mirrors/mednafen-git, `src/ss/`) answers "how does the hardware
    really do X" faster than trial builds; read it before the third guess, not after the tenth.
- Debugging approach that worked: shrink to the smallest visible test (a fixed register value,
  16-row test bands, numbered DMA data written to VRAM and counted on screen) rather than
  staring at the real effect.
- The jo build's interrupt vector table (VBR) is the BIOS one at 0x06000000; `SYS_SETSINT`
  writes there. GCC's `__attribute__((interrupt_handler))` makes correct SH-2 handlers.
- jo-engine 2026's `jo_sound.sample_rate` **is Hz** (audio.c, `__jo_scsp_pitch` makes the SCSP's
  pitch word from it). Under SGL it wasn't: SGL passed it to the SCSP as the raw word (OCT in
  bits 14-11, FNS in 9-0; 22050 was `0xF << 11`). That word, left in after the move, was read
  as 30720 Hz: every sound 1.39x fast, 6 semitones high, for days, unnoticed. Measured with
  `record_sound`: each sound's length in the recording, old value against new (0.45 s vs 0.65).
  After an engine move, re-check every value whose units the old API defined.
- **The build's switches are in `src/features.h`** (since 2026-11-14): boot (`BOOT_SCENE`,
  `BOOT_ROUND`, `BOOT_ON_FOOT`, `BOOT_AT_HUB`), what's drawn (`SHOW_SKY`, `FLOOR_FOG`,
  `WALL_TRAIL_FOG`, `CITY_WALLS`, `CITY_SIDES_TO_BOARD`), sound (`SFX_ON`) and debug
  (`SHOW_DEBUG_TEXT`). The film scripts read and set lines there. To flip one for a test build,
  `sed -i` in Bash, never PowerShell's `Set-Content` (a byte-order mark); and in a Python
  heredoc, a Windows path's `\f` is a form feed: write the script to a file, or build the
  bytes.
- **Some switches are also live, in the pause menu** (START; `src/game/settings.h`): debug text,
  flight text, sound, cycle shape, city sides, no termination. For those, features.h is only the
  boot value: code reads `settings_on(&game_settings, ...)`, not the macro. A switch can go live
  only if changing it mid-game costs nothing: sky and fogs set VDP1/VDP2 up once (an image, DMA
  tables, Gouraud quads), so they stay build-only. Paused, L/R are the menu: the camera's height
  is B + up/down and its pitch C + up/down; the menu hides while the d-pad flies the camera, so a
  film's paused shots stay clear once it has moved (until L or R).
- **The text layer keeps what's printed**: print a menu only when it changes (keep a copy of
  what's on screen and compare), and blank its rows once when it closes. A VDP1 panel behind it
  must be drawn every frame. In Git Bash, `sed -i` and `perl -pi` both failed silently on
  `run_tests.bat` and the makefile here: use the Edit tool for those.
- **The watchdog drone** (`game/drone.h`, `drone_draw.c`, 2026-11-14):
  - **See-through on the Saturn is VDP1 mesh, not half-transparency**, for anything in front of
    the floor or sky: half-transparency only blends over VDP1's own pixels, so over VDP2 it draws
    solid.
  - **Measure a new thing's own cost on its own timer:** `perf_part_add` with a part of its own
    (row 7 of the readout: `dr dm ds`), not by comparing two films. Two runs of the same steps
    can land somewhere else (a run and jump), so their whole-frame figures don't compare. A film
    that skips the new part's drawing (`if (0)`, put back after) is the clean A/B.
  - **Out in the city the CPU is at 85-95% already**, so anything new there has to be nearly
    free. A sheet of 8 triangles and 11 lines cost ~10%, the model ~10%. Its replacement, one
    beam triangle and a few lit roof patches, costs 4-7%.
  - **Colouring part of a face VDP1 already draws:** add the patch right after that face in the
    same mesh, `JO_3D_SORT_PREVIOUS`, cut by the same planes (level.c, `scan_lit_add`). Sorted on
    its own, a coplanar patch can come out under its roof.
  - **Mirroring a plan for the page only:** map world x right to left in its `X()`, and take each
    rectangle's left edge from its east side (x1). The moves, heights and C table stay put
    (`tools/work_ram_plan.py`).
  - **When the CPU runs over, VDP1's `over` climbs too.** VDP1 is started late, so it misses the
    swap. Rule out the CPU before blaming VDP1's fill.
  - **The slave doesn't help out in the city:** handing it the drone's meshes made the master
    wait ~17000 ticks (`mwait`), 38 fps. That's the same as level.c found for the towers.
  - **A distance from `frustum_distance` is x1024.** Multiply it by a coordinate difference and
    it passes 32 bits: shift both down before a cut's share (`scan_line_cut`).
  - **On foot, right turns go N, E, S, W, and east is -x.** Facing south, +x (west) is on your
    right. The drone was "on the wrong side" only because the walker faced 30° off south: check
    with a host program that prints the positions (scratch C, built with `cl` from a .bat that
    starts `CD /D "%~dp0"`).
- **Filming a spot in the city:** put `boot_at 0650` (a tower's address on the plan) at the top of
  the steps. run_e2e.ps1 builds with `BOOT_ON_FOOT 1` and `BOOT_AT_TOWER 0x0650` (stood in its
  middle, facing back towards the corridor), then puts both back. The debug text's `at` shows the
  tower you're on.
- **run_e2e.ps1 puts back what it found, not the commit settings.** If an earlier run left
  `BOOT_ON_FOOT 1`, or something left `BOOT_SCENE SCENE_PLAY`, it stays that way. Check
  features.h before committing.
- **Read a film's frame-rate drop part by part before guessing.** `fl` (the floor) at 14-17% in
  the city was mostly not the floor: its timer also covers `level_view_begin` and the drone's lit
  roofs. Time a suspect on the `dr` slot for one film (it reads 0 otherwise).
- **Building while Mednafen holds game.iso** (make's clean can't delete it, and the user's emulator
  isn't ours to close): mirror the project to a sibling folder, `robocopy <project>
  ..\cb-film /MIR /XD tests\build .git /XF game.iso`, and run run_e2e.ps1 or film_round.ps1 from
  there, with `-Out` back in the project's tests\build. The game in the user's emulator stays the
  old one until they close it and build.
- **VDP2 shows what you set two frames before VDP1 shows its picture** (jo-engine 2026, dual CPU):
  the slave sorts and copies a frame's VDP1 commands during the next frame, VDP1 draws them, then
  they're shown, while VDP2's rotation parameters and per-line tables take effect at the next
  VBlank. A sudden pitch step showed the sky's horizon a frame apart from the city (the pink
  band). Draw VDP2's planes with the camera of two frames ago (view.c, view_vdp2_frame) and hold
  its table rebuilds as long. One frame of delay wasn't enough: measured with shots 0.05 s apart.
  **Since jo `5b1dbac` (#111, merged 2026-11-15) jo does this itself** for the scroll registers
  and rotation parameters set in `jo_core_run()` callbacks: they're applied with their frame's
  VDP1 picture. So the planes take this frame's camera (`VDP2_PLANE_DELAY 0`); a delay now makes
  them lag. Still ahead: anything written to VRAM from your own VBlank callback, the zoom, and
  anything set before `jo_core_run()`. A fixed delay for those (our fog had `FOG_TABLE_DELAY 2`)
  is wrong whenever a frame runs late, and in the city many do. The fog flashed unfogged floor
  when you started to look up. **Do as jo's glows do:** tag what you build with
  `__jo_vdp1_frame_tag()`, and in your VBlank callback switch to it when
  `__jo_vdp1_displayed_frame_changed(&tag)` says that frame is shown. Our callbacks run after jo's
  VDP1 VBlank step (core.c), so the answer is this field's. Both are jo internals: declare them
  yourself (floor_fade_vdp2.c, `game/floor_fade.h` floor_fade_tables). **But measure the offset.**
  By the code, the fog for the frame shown should match the floor; in Mednafen only the fog for
  the frame shown + 1 did (`FOG_LEAD`). Found by trying offsets −1, 0 and +1 against the stray-colour
  check on `flash_look_up.steps`, and by printing jo's tags on screen: built 1511, shown and applied
  1508. A guess at a pipeline's depth is a hypothesis; the film is the test.
- **A portal cut to its own edges can run far off the screen**: up close the mirror's glass is
  bigger than the screen. Cut each side at the tighter of the portal's edge and the screen's.
- **A jo mesh costs by its points as much as its polygons**: jo turns and projects every point in
  software (a division each), on screen or not. The drone's far model at 37 polygons but 74 points
  was still 8-10% of a frame; at 42 points, 7. A far model needs its own short point list
  (drone_draw.c renumbers its polygons' corners to one), not the near model's.
- **Timing a part's pieces on foot**: `bots` and `trl` on the debug's second line read 0 on foot,
  so `perf_part_add(PERF_BOTS, frc)` / `PERF_TRAILS` around two suspects shows them for one film
  (and `bd`, the bands, is 0 there too). Take them out after: they add into a real figure in the arena.
- **Filming something you can't make happen on purpose** (a fall into a street): build with the
  test loosened for the film only (walker_fell_off: any drop over 40), film, put the file back,
  and rebuild: run_e2e.ps1's last rebuild still has the loosened code in game.iso.
- **Jumping up to a ledge**: walker.c's `catch_ledge`, in the air against a side whose top is in
  `WALKER_CLIMB`, and higher than you jumped from. Without the "higher" a gap too far was caught
  short, and how far a jump reaches changed (test_walker's gap test caught it).
- **A test on one axis is a band across the whole world.** "In the doorway" was `out` within 40
  of the corridor's end, with no check on across: 2900 to the side, on a city roof, it switched
  the whole city off. When a state's decided by a distance along one axis, ask what else in
  the level has that coordinate. Found by printing the state in a film (`jo_printf` a row
  under the debug lines, crop that row from every shot), not by reasoning about the picture.
- **To match a sound in a video you can't hear, measure it.** In the browser pane, on the
  video's page: an `AudioContext`, `createMediaElementSource(video)` into an `AnalyserNode`
  (fftSize 8192), and every 250 ms while it plays keep the spectrum's peaks with
  `video.currentTime` (YouTube's video is a blob: the analyser gets real data). The peaks over
  time give the tones, their ratios and how they glide: the AVAS clip was a chord at fixed
  ratios of a root going 334 → 398 Hz, not the single whine first guessed. Then check the
  game's own recording against the same numbers.
- jo's `jo_sound.volume` (0..127) is the SCSP's attenuation, ~0.8 dB a step down from 127, not a
  share: 70 is 45 dB down, all but silent; 98 is a quarter as loud. Measure a sound's level from
  a `record_sound` film (rms a second) before judging it missing.
- A looped sample (`jo_audio_play_sound_loop_on_channel`) joins without a click if every tone
  in it has a whole number of cycles in the loop; pitch it with
  `jo_audio_set_channel_sample_rate` (one register, Hz). Give it the last channel:
  `jo_audio_play_sound` takes the first free one.
- jo's mono `pan` (-128..127) becomes the SCSP's level for the other side, `pan >> 3` steps of
  3 dB down: 80 is -30 dB, one ear only; 24 is -9 dB.
- To hear what the game plays without speakers: an E2E steps file with a `record_sound` line
  records `/out/sound.wav` (Mednafen `-soundrecord`, SDL's dummy audio). The WAV header's sizes
  are left 0 when Mednafen is killed: read the data from byte 44 (stereo, 16-bit, 48 kHz).
  Mednafen won't overwrite an old recording; run.sh deletes it first.
  To find a sound in it: the recording runs from boot (~45 s of it before `wait_up` is done), so
  what the film's steps play is at the end. Print the RMS of each 20 ms (960 frames, left channel)
  over the last few seconds: a strike is a jump to thousands, a loop a repeating pattern.
- In a film, looking up or down (Y / B on foot) lasts only while it's held: the view springs back
  when it's let go. `hold y` then `shot` shoots it level again: `keydown y`, `wait`, `shot`, `keyup y`.
- **Light for a mesh rebuilt each frame: its flat colours.** The CD block room is cut to the view
  every frame, so choosing each face's colour by a light's level (`jo_color_mix` of a dark and a lit
  one) costs nothing on VDP1. jo's point lights (`light.h`) light static meshes, once per corner, and
  Gouraud costs VDP1 time on big near faces; the colour offset dims the text too. Split the faces
  where two lights' areas meet (bays), so each takes its own light (`level_cd_room_draw`).
- **jo's glows take their sizes in the matrix's units.** A glow's position goes through the current
  matrix; its radius, width and height don't. Our world matrix is at 1 / VIEW_WORLD_SCALE (4): shrink
  the sizes by the same, or each glow is 4 times too big. And they hide RBG0 (bank B0) while on: turn
  them off every frame they're not wanted, before the floor's drawn (`level_cd_room_glows_off`).
- **The CD block room's `out` runs right to left as you face its panel** (city_hub_point): a layout
  written left to right came out mirrored. Place things on a wall by where they are as you look
  at them, and convert at the draw (cd_panel's `x`, drawn at out = -x).
- **On foot the view's ~81 degrees wide, not 90**: from 260 away a 320-wide window took 230 of 320
  pixels. For "what fits on screen from here", ~1.7 x the distance. And from the eye (68 up) a desk
  45 up and 170+ away is edge on: put what must be read on an upright face.
- **What you see of your own body, looking down** (2026-11-30): the view's bottom edge is 64 degrees under
  the eye at the full look down (35 + the screen's 29). Kneeling (eye 40) the knees and a hand on the floor
  are nearer vertical than that: only floor showed. A pose meant to be seen needs a joint under 64 degrees
  (test_body.c checks the kneel's hand: `below * 1000 < 2050 * ahead`).
- **`src/input.c` can have CRLF line endings in the checkout** while the others are LF: a Python edit with
  `newline=''` then matches nothing. Normalise to `
`, edit, write back as it was.
- **A character with a skeleton, made in Python** (Zhou, 2026-11-30): `tools/make_zhou.py` writes an
  OBJ (one `g` group per bone, each group's `v` lines then its faces; a face may use the group
  before's points: that's jo's skin at a joint) and a `--skeleton` JSON for jo_model.py. A chain
  (cloth) segment's bottom row belongs to that segment, so its group has faces: a group with
  points and no faces is "no group" to the converter. Bones turn X, then Y, then Z of the parent
  (R = Rz Ry Rx), about their pivots. Turn each face by comparing its Newell normal with its points'
  normals: then no part comes out inside out. `tools/zhou_view.py` poses it as jo does, on the PC.
- **Baking a skeleton animation for jo: check it as jo plays it** (Zhou, 2026-11-30). jo interpolates each
  key's X/Y/Z angles in a straight line and the root in a straight line: exact at the keys, off between
  them. `tools/make_zhou.py` replays its keys that way at 60 Hz and fails on a planted foot moving or a
  cloth bone snapping. What made feet slide: targets out of the leg's reach (sink the hips: every pose
  goes through `reach`), legs held straight (keep them to 94 %: a straight leg swings its knee far for a
  small move), a pivot interpolated in a straight line (turn about the heel or ball), a knee or elbow
  direction switched from "default" to given (store it explicitly so it blends), and one turn's two
  sets of Euler angles (keep the set nearest the last key). Cloth: turn segments by the smallest
  rotation from the parent, not by a chosen width axis (it flipped).
- **jo lights a textured polygon from both sides** (3d.c, jo_3d_apply_light): turned from the lamp it's
  lit as if facing it. For a backlit figure keep the cloth untextured (lit properly) and shade it with
  baked vertex colours (OBJ `v x y z r g b`: gouraud, 0.516 = unchanged; only darken, VDP1 wraps a
  gouraud over 31). An MTL name can't hold `#` (a comment). jo_model.py takes `.BIN` textures (`<HH`
  w, h, then RGB555 little-endian) without Pillow. `jo_3d_free_model` keeps a model's sprites and
  gouraud tables: free them with `jo_3d_model_free_textures_from(jo_sprite_count() before loading)`.
- **A textured, lit polygon in jo can only brighten** (3d.c, jo_3d_apply_light: its level is never
  below neutral, and its gouraud table is replaced by the light's): a painted face glows when he turns
  from the lamp, and baked vertex shade on it is lost. Faces at a figure's distance: sculpted rings
  placed where the marks begin and end, the marks (eyes, brows, mouth) polygons of their own colour
  with their own points (jo merges points at one place, but a polygon's corners keep their gouraud).
  **jo's light adds the same to every channel**: a dark eye lit comes out grey; `jo_light 0` for the
  dark marks keeps them dark (the skin round them still darkens in shadow).
- **One bone curls a hand** (2026-12-01): jo has 32 bones; one per hand for the four fingers, joined to
  the palm with a ring at the knuckles, folded ~160 degrees, reads as a fist; jo's skin rounds the
  bend. A flat hand shows its roll, so the forearm's twist is keyed too (`make_zhou.py`, `palm_twist`).
  `tools/zhou_view.py` draws the corner gouraud and `--hand r|l`, `--zoom`: look there before a film.
- **jo's skin is by distance from the pivot** (jo_model.py `skin_points`: up to half the parent's
  bone at the pivot, a smooth step to nothing at the radius). A ring round a limb has its points a
  limb's radius from the pivot, so a radius near the limb's barely bends it; each skinned point costs
  a second transform (Zhou: 142 points at 3.5, 325 at 6.0, CPU +10 %).
- **A character's body from an open base mesh** (2026-12-01): OpenGameArt has CC0 low-poly humans
  with direct downloads (Sketchfab needs a signed-in account; Blender Studio's page a bot check).
  Blender 4.4 is installed: `blender -b --disable-autoexec FILE.blend --python SCRIPT -- OUT.obj`.
  Pose it onto the rig on the PC (`tools/zhou_base.py`), not the rig onto it. Modellers' quads are
  rarely flat: VDP1 needs them flat (jo_model.py cuts each one over 0.15 in two); planarize them
  (each twisted quad's corners toward its best plane, all together, many passes).
- **Clothes on a low-poly character: the body's own polygons**, never a second mesh over it
  (2026-12-01; Polycount, SS3D, Naverz all say so: replace or hide what clothes cover). On VDP1 it
  matters more: no z-buffer, so two skins one over the other flicker in the sort. Colour the body's
  polygons (each colour's edge on an edge loop: a wrist, a waist), move them out a little along their
  normals, smooth away the muscles (Taubin). Zhou's sort check went from 49 failing views of 96 to 1.
  Only small details lie over it (frog buttons, eyes, brows: `jo_sort min` quads, flat).
  - A base mesh's eye socket is a fan of quads round a point: coloured dark, it reads as an X. Lay
    an eye of its own over it instead.
  - A face whose group comes before one of its points' group: jo_model.py says "index N out of
    range". Put each face in the group of its last declared point.
- **MakeHuman in Blender (MPFB 2), for characters** (2026-12-02): installed from Blender's own
  extension site without admin: `blender -b --online-mode -c extension sync`, then
  `... -c extension install mpfb --enable` (`--online-mode` once: Blender's online access is off in
  its preferences). Its low-poly bodies aren't in the extension: MakeHuman's system asset pack
  (`makehuman_system_assets_cc0.zip`, 268 MB, CC0; files.makehumancommunity.org didn't resolve,
  `files2.` did), unzipped into `%APPDATA%\Blender Foundation\Blender\4.4\extensions\.user\blender_org\mpfb\data`.
  `proxy741`: 730 quads, 741 points, every body the same topology (only the sliders' shapes differ);
  rest pose an A-pose, metres, Z up. Its `game_engine` rig: 53 bones (pelvis, spine_01-03, neck_01,
  head, clavicle, upperarm, lowerarm, hand, 3 joints a finger, thigh, calf, foot, ball). Scripted
  from Python: `HumanService.create_human(macro_detail_dict=...)`, `add_builtin_rig(base,
  'game_engine')`, `add_mhclo_asset(proxy, base, asset_type='Proxymeshes', material_type='NONE')`,
  the proxy's evaluated mesh (`tools/mpfb_make.py`).
  - **Blender to jo's axes is a turn, not a mirror**: (x, y, z) = (-X, Z, Y) has determinant +1,
    so a face's corners keep their order. Reversing them (thinking it a mirror) turned Zhou inside
    out: `--check-sort` and a front view showed the inside of his back.
  - MakeHuman's low-poly body has holes for the eyes and the mouth (its eyes and teeth are other
    meshes): close them, and orient each new face by its neighbours' edges (walked the other way
    round), not by a direction: the mouth's slit is too thin to have one.
  - proxy741's forearm is one ring of quads from the elbow to the wrist: a colour edge there (a
    cuff) needs a ring cut (`bmesh.ops.bisect_plane`), and the cut's points get blended weights
    (they went with the hand: give them to the forearm).
  - Docker Desktop not running makes every E2E film "pass" with no shots: check the shots' times.
  - **A shoulder bone** (MakeHuman's clavicle, `sh_r`/`sh_l`) that shrugs with the arm fixed the
    crease of an arm raised round the head: up only (following the arm forward too creased the
    upper chest), 30 % of the arm's rise, 30 degrees at most (`character.py`, `shrug`). The clavicle
    weighs little: points of the chest's with 0.2 or more on it go with it (13 a side; 0.25 gave 9
    and 8). Cost: CPU ~6-8 points more for the form (two bones, their skinned points).
  - **Joint rings:** jo moves a point by one bone, so a ring of points round a hinge (elbow, wrist,
    knuckles, knee, ankle) is decided whole by its mean weight, never point by point (that split
    rings and his sides). Not at the shoulder, the hip or the spine: their weights spread over many
    bones, and the rule there took the pelvis onto the thighs (jo_model.py: "bone hips: no group
    hips in the OBJ": a bone left with no polygon).
  - **Blender actions to jo** (`tools/zhou_mh/actions.py`): each bone's turn from the export's rest
    pose, `pose_bone.matrix` (armature space) times the rest's inverse, in his axes (`C R C^T`,
    C = Blender to his), sampled at the game's 20 keys a second with `scene.frame_set(int, subframe)`;
    the root is the pelvis's move. `character.blender_animation` hands them to `keys_from` as the
    stances' samples are. A Blender script run with `--python` has `__name__ == '__main__'`: guard the
    work so another script can import its functions.
  - Python heredocs in bash: `\b` and `\a` in a Windows path became control characters in a
    Markdown file (backspace, bell). Write the editing script to a file, then check for characters
    under 32.
- **jo's cel shading (2026.8)**: `jo_3d_set_light_bands(n)` is global (every lit polygon after it,
  both CPUs: set it back to 0 on leaving) and its shadow band is softer than jo's light.
  `jo_3d_draw_outline` is master-only, right after the model: a slave-drawn model moves to the
  master (Zhou: CPU 76 to 118 %). Its lines are VDP1 commands (~a third of the polygons): draw the
  outlined model last, or what comes after overflows the frame (`JO_DEBUG`: jo's error screen).
  `jo_3d_set_mesh_smooth_light` doesn't take posed models (`jo_3d_model_draw_pose`).
- **A merge or a commit that hangs** in the engine repo: it's GPG signing waiting for the
  passphrase (`gpg -bsau ...` under `git`). The user's to enter; never `--no-gpg-sign`.
- **jo's light goes through the current matrix** (3d.c, `__jo_3d_light`): in our world matrix
  (scaled by 1/VIEW_WORLD_SCALE) a light given 1 long comes out 0.25, and lit models look flat.
  Give it VIEW_WORLD_SCALE long. Each part's own scale is undone by jo (`inverse_scale`).
- **Calling jo's model and skeleton functions links ~33 KB of jo** (2026-11-30): the program met the
  stack. Shrinking `JO_GLOBAL_MEMORY_SIZE_FOR_MALLOC` (336 to 288 KB) fixed it, as before.
- **A posed jo model's cost is the CPU, not VDP1**: 585 polygons, 28 bones, lit, took ~25 ms of the
  slave a frame (VDP1 25 % busy). `jo_3d_slave_model_draw_pose` from a slave_draw job; the master
  works out the pose first (`jo_3d_model_get_pose`), and the light before `slave_draw_begin`.
- **Python on Windows writes in cp1252 unless told**: `open(p, 'w')` empties the file first, then
  fails on any non-ASCII character (a Chinese name), leaving it empty (STORY.md, 2026-11-30;
  restored from git and the day's edit scripts). Always pass `encoding='utf-8'` when writing docs.
- **Backing off on foot is ~155 units a second** (walking ~225): a film that walks backwards to a
  spot needs its own timing.
- **Signed `>>` by a constant is still a libgcc routine** (`__ashiftrt_r4_N`, a bit at a time):
  `ASR()` (fastmath.h), or a cast to unsigned when the value can't be negative. `slow_calls.py` names
  the function: it caught three in new drawing code.
- **`jo_malloc` takes new memory at the heap's end every time** (its default, JO_FAST_ALLOCATION):
  a freed hole is reused only once the heap's full. For memory that's swapped back and forth (the
  city's while you're up the CD block's lift), free first, then take with
  `jo_malloc_with_behaviour(n, JO_MALLOC_TRY_REUSE_BLOCK)` (first fit), or the blocks walk up the
  heap and leave holes. Print the pointers to check (the debug line's row 11).
- **The pause menu's cursor stays where it was**: a film that opens it twice must press from the
  line it left, not from the top. "Jump to" goes round past "stay" (no jump) back to the first place.
- **jo keeps a loaded PCM in its Work RAM heap** (`jo_audio_load_pcm` reads the file with
  `jo_fs_read_file`, which takes jo_malloc memory) until `jo_audio_make_resident` moves it to the
  sound RAM and frees it. Make every sound resident at load; copy a `jo_sound` shared by two (a
  pan, a pitch) after that, so the copy holds the sound RAM place, not the freed data.
- **A sound cut short costs no sound RAM**: jo reads `data_length` each time it plays a `jo_sound`,
  so a copy with a shorter (even) length plays only the start, from the same place in the sound
  RAM (bit's stutter: `BIT_PART_BYTES`). A pitch per play: set `sample_rate` on the one `jo_sound`
  just before `jo_audio_play_sound`, not a copy per pitch. Each play takes the first free channel:
  a sound repeated every 12 frames overlaps itself if it's longer than 0.2 s. To cut it off
  instead, `jo_audio_stop_sound` each copy first: it stops a channel only if that channel still
  plays that `jo_sound`, so it's safe on one that's finished or never played.
- **Spoken words, free and small**: Flite (permissive licence, its output ours to ship) and sox in
  a throwaway `alpine:latest` container (`apk add flite sox`), nothing installed on the PC:
  `scripts/make_bit_voice.sh`. Saved as raw signed 8-bit at 8000 a second (`sox ... -r 8000 -b 8
  -e signed -t raw`), loaded with `JoSoundMono8Bit`: a word ~2-3 KB. Flite's own speed:
  `--setf duration_stretch=0.85`; trim its silence (`silence 1 0.01 1% reverse silence 1 0.01 1%
  reverse`) so a word starts when it's played. eSpeak NG's voices are in the same repository
  (`espeak-ng`). Avoided: SAM (rights unclear), Windows' voices (Microsoft limits shipping them).
  In Git Bash, `MSYS_NO_PATHCONV=1` before `docker run -v`, and in PowerShell a `$w` inside a
  `sh -c "..."` is expanded by PowerShell first: put the commands in a script file.
- **Something kept by your view** (bit, by your shoulder): `level_camera()` gives this frame's eye
  and its right, up and forward (x1024). Its place = eye + (right x a + up x b + forward x c) >> 10,
  then eased a quarter of the way each frame in world units, so it lags a turn a little instead of
  sticking to the glass. Call it after `level_view_begin`.
- **Bresenham's line: test both on the error as it was** (`e2 = 2 * err` once a step). Testing the
  second on the error the first had just changed overshoots on some slopes and never ends: the
  manual's S curve happened to miss it for days, its first arrowheads hung the tests.
- **A test that hangs prints nothing useful through `Select-String`**: run `tests\build\tests.exe`
  on its own with `Start-Process -RedirectStandardOutput` and a timeout; the last name it printed
  is the test that hangs.
- **A mesh built by hand shows nothing without the polygon's kind bits**: jo's `JO_VDP1_POLYGON`
  must go into the attribute's sort (`>> 16 & 0x1c`), draw mode (`>> 24 & 0xc0`) and direction
  (`& 0x3f`), as `drone_draw.c`'s `polygon()` does. Without them bit's faces were taken for
  something else and nothing was drawn, no warning.
- **Compiling a file for size**: `#pragma GCC optimize("Os")` at its top, inside `#ifdef __GNUC__`
  (MSVC builds the PC tests with /WX and stops on an unknown pragma, C4068). Bit's two files: 4.4
  KB at -O2, 3.9 at Os. Only for code off the hot path.
- **A burst of shots in a film can miss what it's waiting for**: a talking moment shorter than the
  gap between bursts falls in the gap. Find when it happens first (a temporary `jo_printf` of the
  state on a spare row, one shot a second), then time the bursts to it.
- **jo's glows build their VDP2 cells the first time they're turned on**: a frame too long. Turn
  them on and off once at a load (`level_cd_room_glows_prepare`).
- **A glow's rectangle never turns** (`JO_3D_GLOW_RECT`, `FRAME`: VDP2 cells, square to the
  screen). A long lamp seen on a slant runs across it. A row of discs along the lamp follows it at
  any angle (each placed at its own point): 3 a tube, big enough to run into each other (4 small
  ones read as beads). Their overlaps cost the master CPU: +6% of a frame looking up at 6
  (`cd_glow.steps`).
- **One polygon of a mesh as its outline**: jo's polygon and polyline commands differ only in the
  attribute's `direction` (`JO_VDP1_POLYGON` / `JO_VDP1_POLYLINE`: the same draw mode and options),
  so `attributes[q].direction = JO_VDP1_DIRECTION_COMMAND(JO_VDP1_POLYLINE)` after the face is added
  is enough. `jo_3d_set_mesh_polygon_wireframe` does the same but also resets the sort to centre and
  checks `polygon_count`, which a per-frame mesh only sets at its end (level.c, `data_bus_add`).
- **A cut textured quad's first corner** (2026-11-29): matching only the cut corner nearest the
  first one asked for turned a near side's texture a quarter (its near foot far below the screen).
  Match all four (`frustum_quad_turn`). The heading letter on the readout's row 2 is the cycle's,
  not where you face on foot: it misleads a film's turns. To film a spot in the corridor, move a
  "Jump to" place there for that film (jumps.c) and put it back.
- **`draw_arena_walls` on foot** drew the pyramid and the corridor's walls and returned: anything
  added to the bands there (the breach's pane) needs `block_band_draw` in that branch too.
- **jo's video player at start-up** (main.c, `logo_draw`, 2026-11-29): `jo_video_play(onstop)`
  frees every sprite when the film stops (`jo_sprite_free_all`, the game's too), and without a
  stop callback keeps its 2 sprites, moving the game's ids. So play a logo before anything loads
  and load the game after. `onstop` runs inside the film's own callback, mid-stop: set a flag there
  and start the game from your own callback the frame after (jo's callback list lets a callback
  remove itself). Turn the screen off (`jo_core_tv_off`) before loading: jo_core_init leaves it
  off at boot, but the film has turned it on, and the half-loaded VDP2 planes showed. And turn it
  on only once the game's first frame is on the screen (main.c, `screen_on`): jo applies a
  frame's VDP2 state (the floor's camera, the text) when VDP1 shows its picture (#111), so on at
  the end of the loading, the floor showed a field from VDP2's default camera, zoomed out with no
  text. Counting 2 frames wasn't enough (the user's Mednafen still showed it): wait for jo's
  applied frame tag to reach the first frame's (internals; a 30-frame cap). Shots, even back to
  back (~50 ms, 3 fields), can't resolve a field: record (`boot_frames.steps`,
  `first_frames.py` reads the first frames after the black). The video
  module is ~12 KB of program (its init's linked whenever the module's on), and the switch has to
  be in the makefile: the build tools have no grep to read features.h from make.
- **Linking a jo module can push the program into the stack** ("Program too big ... overlap the
  stack at 0x060FBC00"): `--gc-sections` drops a module until it's called, then its BSS arrives
  (glows: 26 KB). How far: `game.map`'s `_end`, not `__jo_work_end`. jo's work area (~121 KB)
  starts at the next 16 KB step after `_end`, so `__jo_work_end` jumps a step at a time and its
  distance to 0x060FBC00 says nothing of what's left. For us `_end` must stay at or under 0x060DC000
  (2026-11-26: 0x060D842C, 15 KB left; read the other way it looked like 22). `tools/bss_sizes.py`
  lists the big arrays. A per-frame mesh for a place where the city isn't drawn can borrow the
  city's arrays (the CD block room uses the towers').
- VDP1 Gouraud shading costs per pixel even with a table that changes nothing. On the huge
  wall pieces next to the camera it took 60 fps to ~45 while the CPU sat at 15%: low CPU with
  a low frame rate means VDP1 is the bottleneck. Set `CL_Gouraud` per quad only when a corner
  is actually fogged (`object_fog_set_quad`). To tell what VDP1 is choking on, switch one
  feature off at a time (`WALL_TRAIL_FOG`) and compare the fps readout.
  SEGA's manual doesn't list Gouraud as slow (only half-transparency and shadow). The cost may
  have been the CPU writing the tables into VDP1 RAM while VDP1 drew, which stops drawing. It's
  open in BACKLOG ("From SEGA's manuals").
- **Share Gouraud tables; don't write them per quad.** A wall or trail piece's corners are only
  two fog levels (a column's top and bottom are equally far), in the order a a b b or a b b a.
  With 16 levels that's 512 tables, 4 KB of VDP1 RAM, written once at start-up
  (`depth_fog_shared_table`). Only faces cut by the view (on foot) still need their own: 0-1 a
  frame instead of one per fogged quad. Look for a small set of values before writing per
  object into VDP1 RAM. Mednafen showed no fps change either way: it may not model VDP1 being
  stopped by CPU writes, so check this kind of change on the Saturn.
- Don't refill one SGL mesh (`slPutPolygon`'s POINT/POLYGON/ATTR arrays) for a second draw in
  the same frame: SGL can still be reading it. A two-trail test looked fine by luck; the
  prologue's 21 strokes through one mesh came out with spikes and stray diagonals now and
  then. Put every trail in one mesh and draw it once (`trail_mesh_begin` / `_add` / `_end`).
- Fixed-point sums with a camera's height in them overflow 32 bits sooner than you'd think:
  `floor_fade_rows` did eye x focal x 1000 (3804 x 597000 = 2.27 billion for the spectator view)
  and wrapped negative, so that view had no floor fog at all, unnoticed for days. Unit-test every
  camera's numbers, not just the 1st person one; divide to a ratio first, then multiply.
- VDP2 rolls the floor fine (`slRotZ` before `slRotX` in the world matrix), but the floor fog is
  one strength per screen row, level: with the horizon on screen, a rolled floor rises out of
  the fog's band at one corner. Lean the camera only once the horizon is off the screen.
- Through a narrow FOV (30 degrees, the spectator camera), geometry well to the side of the
  view projects over 1000 pixels from the centre, past VDP1's coordinate range, and shows as
  wedges and spikes. Cut what's drawn to a box round what's on screen. Trail walls with no
  thickness are edge-on (hairlines) when the camera looks along them: text written with
  trails needs the camera turned off the grid's axes (30 degrees worked).
- **A full mesh drops what's added last, so the order you add in is what's missing** (2026-11-16).
  level.c's `level_face_add` leaves a face out when the mesh is full. The grey mesh ran out of
  *points* (`GREY_POINTS_MAX` 1000, 4 a quad: ~250 faces) long before its quads (448), so the
  readout's `poly 255` / `vert ~1016` is the sign. Up the CD block's lift no roof hides anything,
  and the city went in block by block in plan order, so the hub's own rows, right under you, were
  the ones dropped. Add nearest first (`game/near_first.h`), and the dropped ones are far off in
  the fog. Look for a count stuck at a round number before hunting a culling bug.
- **Measure the most a level-of-detail could save before building it** (2026-11-16): a test build
  that just leaves out everything past a distance is the upper bound. For the city in the streets
  it was 10-20% of a frame: most of `sd` there is per-tower work near you. What fog hides wholly
  (full fog, under the eye: near black on the black floor) can go for nothing: on the lift that
  took the east view from 24 to 41 fps.
- **Timing the city's tower work part by part** (2026-11-16): with no watchdog, its readout
  slots `dr dm ds` are free. Wrap the suspects in `perf_part_add(PERF_DRONE...)` for one film,
  and widen the readout crop to ~195 rows to see row 7. At 0880 no one step dominated: ~7000
  cycles per tower drawn, spread over trims, cuts and checks. Leaving out whole blocks early
  (none of their towers seen) paid more than speeding up one step would have.
  Now the watchdogs fly again (2026-11-17), `dr dm ds` are theirs: borrow other slots instead.
- **A walk over the city's 256 boxes is ~1% a frame per walk** (2026-11-17): three drones each
  looking for the roof under their beam every frame was `dr` 4-6%; once in 8 frames, each on its
  own frame, 2-3%. Anything per drone per frame that walks the boxes needs the same, or the grid.
- **MSVC (the PC tests) has no `_Static_assert` in C**: city.c, compiled for both, uses the array
  trick (`typedef char x[cond ? 1 : -1]`). level.c, Saturn only, can use `_Static_assert`.
- **Steering without an arctangent** (game/drone.c `fly`): with f the unit facing (x1024) and t
  the way to go, f.t is |t|cos and (fy, -fx).t is |t|sin of the error; their ratio is tan, and
  the second's sign is which way to turn. One division per object per frame, for a proportional
  turn near the aim.
- **A convex shape's "which sides face me" is its inside test**: the planes you're outside of are
  the sides that face you (game/drone.c `drone_beam_outside`, used for both seeing you and
  drawing the beam's sides). Compare signs, don't multiply them; shift the normal down first.

### Frame timing: what "late" and "60 fps" hide (found 2026-11-15)

- **jo's late count is right for VDP1; the judder we blamed on it was VDP2** (we got this wrong,
  and jo's author measured it: johannes-fetz/joengine#110, closed 2026-11-15). A frame of 1.2
  fields followed by one of 0.5: VDP1's table for the second waits for its own VBlank, so VDP1
  shows every image for exactly one field, and `jo_core_get_late_frame_count()` counts exactly
  the fields that repeat an image. What did judder was VDP2: its planes, set at the frame's end,
  showed 299 repeats and 299 skips in 600 frames, while VDP1 was smooth. jo fixed that in
  `5b1dbac` (#111). So: a frame's FRC period over a field (`perf_frame_late`, utils/perf.c) is
  "over budget", **not** a repeated image; judge repeats by jo's count. Our "141 late of 192" at
  0650 counted over-budget frames. Lesson: before calling a counter wrong, measure what the
  screen shows field by field (the author drew the frame number with VDP1 and scrolled NBG0 by
  it, then read a Mednafen recording back).
- **A cpu peak over 100% is not always a late frame**: `cpu` is our callbacks only (from
  `perf_frame_start` to `perf_frame_end`). The views where you get up peak at 104% with no frame
  late. Judge by `late`.
- **`JO_FRAMERATE_DYNAMIC` costs VDP1 the VBlank.** With the manual change, VDP1 erases during
  the VBlank (`TVMR.VBE`) and starts the new table at its end; in 1-cycle mode it draws through
  it. That's ~2.4 ms of 16.7 a field. At 60 fps, views with VDP1 near full went from 60 fps to a
  steady 30 (the CD block's hub, 25 polygons). Turn it on only to find views short of headroom.
- jo keeps VDP2 state with the VDP1 frame it belongs to for its glows (`__jo_vdp1_frame_tag()`,
  `__jo_vdp1_displayed_frame_changed()`, internal). The planes (`jo_background_3d_plane_*_draw`)
  don't: they write when called. So our `VDP2_DELAY` ring is right only while frames are on time.
- **30 and 60 fps in one game** (jo's `jo_core_set_framerate()`, 2026-11-28): `framerate_follow`
  in input.c decides once a frame from the state (the crash on and not in the CD room: 2), never at
  each way in. The game already steps by fields (`perf_last_frame_vblanks`), so its speed holds;
  `FRAME_STEPS_MAX` is 4 for one late frame at 30. Counters of *drawn* frames (pulses, the sky's
  and drones' clock) add `jo_core_get_framerate()`, else they run at half speed at 30. The debug
  line's cpu is of the frame (two fields at 30). jo's first change to 2 measures VDP1's erase and
  shows one black field: once per screen mode, so it's made on the crash's black code screen. At 30
  the bench went from 3 views late (18, 19, 27) to none (peaks 61% of a frame).

## SEGA's own VDP1 and VDP2 manuals: the hardware as designed

`Manuals/` (next to this file) holds SEGA's VDP1 User's Manual (ST-013-R3), its supplement on VDP1
version 0, and the VDP2 User's Manual (ST-058-R2). Treat them as the ground truth; Mednafen's
source is the second opinion on timing. To search them: `pdftotext -layout x.pdf x.txt`
(Git Bash has it in /mingw64/bin), then read one chapter at a time (the VDP2 text is ~900 KB).
Registers below are SH-2 addresses: VDP1 RAM 0x25C00000, its frame buffer 0x25C80000, its
registers 0x25D00000; VDP2 VRAM 0x25E00000, colour RAM 0x25F00000, registers 0x25F80000.

### VDP1: what a polygon costs

- **The budget is pixels, not polygons.** VDP1 writes at most one pixel per clock (~27-28.6 MHz),
  so ~450,000 a frame at 60 fps: about six 320x224 screens before any overhead. Textures add
  VRAM reads; each command is a 32-byte fetch.
- **Half-transparency and VDP1 shadow are 6x slower** per pixel: they read the frame buffer
  before writing. The manual names only those two as slow. Gouraud and half-luminance don't read
  it.
- A polygon or distorted sprite is filled as a stack of lines:
  - each line runs from the A-D edge to the B-C edge;
  - there are as many lines as the longer of those two edges is long, in pixels;
  - diagonal lines leave holes, which VDP1 fills by writing some pixels twice. So diagonal fill
    costs extra pixels, and a half-transparent polygon comes out uneven.
- **Pre-clipping only works for screen-straight lines.**
  - A line wholly outside the clip area is skipped (up to 5 clocks to find out).
  - A line that starts outside is begun at the edge **only if it's horizontal or vertical**.
  - A diagonal line half off the screen is walked pixel by pixel, the unseen part included.
  - So it's the fill direction that makes cutting cheap. That's why `lay_wide_pieces_flat`
    (~480 lines down to ~20) and `level_side_lies` paid off.
- Two bits in CMDPMOD (the command's draw mode word) exist only on VDP1 version 1. MODR
  (0x25D00016) bits 15-12 give the version; check it before using them.
  - Pclp (bit 11) turns pre-clipping off: up to 5 clocks a line saved for small parts wholly on
    screen, but dearer for big ones past the edge.
  - HSS (bit 12): shrunk textured sprites sample only even (or odd: FBCR EOS) texels. It's
    faster, and the same texels are picked each time. It ignores end codes.
- Polygons, polylines and lines (untextured) hardly read VRAM; sprites fetch every texel.
- **Mesh** (CMDPMOD bit 8) draws only the pixels where x + y is even. It's a see-through screen
  door with no frame-buffer read, so it doesn't cost the 6x. A 45-degree line that starts on an
  odd pixel vanishes.
- **CPU or DMA access to VDP1 RAM or the frame buffer always beats drawing.** Drawing stops and
  waits. Write VDP1 tables when it has finished (EDSR CEF = 1) or in VBlank, not while it draws.

### VDP1: order, coordinates, colour

- **No depth buffer.** Commands draw in list order, the first furthest away (painter's
  algorithm). SGL's Z sort builds that order.
- **Coordinates:**
  - Vertices are 11-bit signed, -1024..1023. Outside that, "operation cannot be guaranteed".
  - The clip area goes up to (1023, 511). The system clip's top-left is fixed at (0, 0); a user
    clip must lie inside it. Points on the clip line are drawn.
- **Degenerate quads:**
  - Two equal corners draw a triangle.
  - Four equal corners draw **one pixel**. `glass_anchor`'s dot draws one black pixel, which the
    floor drawn after it covers.
  - Twisted or concave quads can fill outside their outline, since they're drawn as lines.
- **Overlaps:** a polyline writes the pixels at its corners twice; half-transparent, they come
  out 3/4 + 1/4.
- **Colour codes:**
  - RGB codes have the MSB set. A frame-buffer pixel of 0x0000 is transparent to VDP2.
  - Black is 0x8000, not 0.
- **Gouraud table:**
  - Four RGB555 words, for A, B, C, D (a sprite's top-left, top-right, bottom-right, bottom-left;
    a line uses only A and B).
  - Each channel adds (value - 16), clamped: -16..+15, 16 = no change.
  - It works only on RGB pixels (palette ones: undefined), and per channel, so a table that isn't
    grey shifts the hue.
- **Colour calculation** (CMDPMOD bits 2-0):
  - 0 replace, 1 shadow, 2 half-luminance, 3 half-transparent, 4 Gouraud;
  - 6 Gouraud + half-luminance, 7 Gouraud + half-transparent;
  - half-transparent blends only over a pixel whose MSB is set. Over a palette pixel or an empty
    one it just replaces.
- **Untextured commands:** set ECD = 1, SPD = 1 and colour mode 0. SGL's sprPolygon / sprPolyLine
  bits already do.
- **MSB ON** (CMDPMOD bit 15) sets the MSB of the pixels already in the frame buffer, for VDP2's
  shadow and sprite window.
- **Textures:**
  - 8..504 wide in steps of 8, 1..255 high, 32-byte aligned.
  - VRAM address 0 is the first command, so no texture can start there.

### VDP1: the frame buffer and the free load gauge

- Two 512x256x16 buffers swap every field in 1-cycle mode. If VDP1 hasn't reached the end command
  by the swap ("transfer-over"), the unfinished frame is shown.
- **EDSR (0x25D00010):** bit 1 (CEF) says the end was reached this frame, bit 0 (BEF) that the
  previous frame finished.
- **COPR (0x25D00014)** is the command being drawn now (address / 8); **LOPR (0x25D00012)** the
  last one drawn the frame before.
- Read at VBlank, these say whether VDP1 is the bottleneck and how far it got. That's better
  than guessing from "low CPU, low fps".
- Command tables are 32 bytes. Jump modes (next, assign, call, return, and skip versions) can
  skip a command without taking it out of the list.

### VDP2: layers, priority, blending

- **Layers:**
  - NBG0-3 (normal), RBG0/RBG1 (rotation), LNCL (line colour screen), BACK (back screen).
  - One rotation screen can show with normal ones; two rotation screens leave no normal ones.
- **RBG0 has two parameter sets, A and B.** It can switch between them per line or per dot, by
  the coefficient MSB (mode 2) or by a window (mode 3). That's jo's floor and 3D sky.
- **Priority:**
  - Each layer has a 3-bit number; higher is on top, and **0 isn't displayed**. Equal numbers:
    sprites first, then RBG0, NBG0, NBG1 and so on.
  - VDP1 pixels in RGB format always use sprite priority register 0 and colour calculation
    ratio register 0. To VDP2, all our RGB polygons are one layer with one priority and one
    blend.
- **Blending (colour calculation):**
  - It mixes the top image with the second only. "Extended" mixes 3-4 layers, at normal
    resolution only.
  - The ratio is 5 bits: value v gives top : second = (31 - v) : (v + 1). 31 is all second image;
    0 still keeps 1/32 of it.
  - The ratio comes from the top image's register, or (CCRTMD) from the second image's.
  - "Add as is" can only brighten, clamped.
  - **There is no per-line or per-dot ratio table.** A ratio per row needs a register write per
    HBlank (our SCU DMA, `floor_fade_vdp2.c`).
- **Line colour screen:**
  - When it's enabled for a layer that's on top, it's slid in as the second image, so that layer
    blends with it.
  - Its colour is one for the screen or one per line (a VRAM table of 11-bit colour RAM
    addresses).
  - It can also come per dot from the rotation coefficient table (7 bits), so it turns with the
    floor.
- **Back screen** shows where every layer is transparent: one colour, or one RGB555 colour per
  line (a sky gradient for nothing).
- **Rotation (RBG0):**
  - VDP2 reads the parameter table (0x60 bytes a set) every line.
  - The coefficient table, per line or per dot, sets kx/ky (the zoom that makes perspective) or
    Xp. A coefficient with MSB = 1 makes its dots transparent.
  - The table lives in a VRAM bank set aside for it (per dot), or in colour RAM's second half
    (then colour RAM mode 1, 1024 colours left).
- **Windows:**
  - W0 and W1 are rectangles, or **line windows**: a start and end x for every line, from a VRAM
    table. The sprite window is the VDP1 pixels with MSB set.
  - Each layer can have inside or outside made transparent, windows combined by AND or OR.
  - There's also a colour calculation window (no blending inside) and the rotation parameter
    window.
  - Coordinates are screen pixels (x in 2-pixel steps at 320 wide).
- **Colour offset:** per layer, a signed 9-bit value added to R, G and B (two sets, A and B), after
  blending, clamped. Fades and flashes of the whole screen at no cost.
- **VDP2 shadow:** halves the brightness of layers under shadow-sprite pixels (palette sprites,
  normal or MSB shadow). It's done in VDP2: no VDP1 frame-buffer read.
- **Gradation:** a sideways blur of one layer (1 : 1 : 2 over the two pixels to its left). Normal
  resolution and colour RAM mode 0 only; it can't be used with the line colour screen.
- **Colour RAM:** 4 KB.
  - Mode 0: 1024 RGB555 colours, mirrored. Mode 1: 2048 RGB555. Mode 2: 1024 RGB888.
  - Word access only. Written during display it can disturb the picture: write it in VBlank.
- **VRAM:** 512 KB in four banks (A0, A1, B0, B1).
  - Each bank has 8 access slots a cycle (T0-T7), shared by every layer's pattern and character
    reads and the CPU. A layer without its slots shows garbage.
  - Rotation screens take whole banks (the RDBS bits).
  - The CPU gets VRAM during display only in slots set to CPU, and waits otherwise. With DISP = 0
    it's free.
- **Registers:**
  - Most clear to 0 at reset, and most are write-only.
  - The HV counter latches when EXTEN is read (EXLTEN = 0), as found from Mednafen.
  - TVSTAT (0x25F80004): VBLANK is bit 3, HBLANK bit 2.

## SEGA's SCU and dual CPU manuals: buses, DMA, the second SH-2

Also in `Manuals/`:
- the SCU User's Manual (ST-097-R5);
- **the SCU "Final Specs: Precautions"** (ST-097-R5, Oct 1994). It overrides the SCU manual where
  they differ: read it first;
- the Dual CPU User's Guide (ST-202-R1).

### The buses: who can reach what

- **The CPU bus** carries both SH-2s, Work RAM-H (0x06000000, 1 MB, SDRAM), Work RAM-L
  (0x00200000, 1 MB, DRAM), the BIOS ROM, backup RAM and the SMPC.
- **The A-bus** carries the CD block and the cartridge. **The B-bus** carries VDP1, VDP2 and the
  SCSP (sound). The SCU joins the three buses.
- The B-bus is 16 bits wide to each chip: the SCU sends 32 bits, which go on as two halves.
- **A CPU read on the A-bus or B-bus is always a full 4-byte access**, even for a byte or a word.
  Reading VRAM byte by byte costs far more than writing it. Writes go at their own size.
- **CPU writes to the B-bus come before SCU DMA**: while the CPU writes to a VDP non-stop, a DMA
  to the B-bus waits to start (precaution 12). While an SCU DMA runs between the A-bus and the
  B-bus, the CPU must not touch either (8): Work RAM-H stops being refreshed and can hang.
- Registers: VDP1's must be written in words (3). SCU registers only through the
  cache-through addresses 0x25FE0000.. (5): a cached read can touch a read-forbidden one.
- **The SH-2's cache doesn't watch the bus.** What a DMA or the other CPU writes isn't seen by a
  cached read. Read at the address + 0x20000000 (cache-through), or invalidate the cache's
  16-byte line by writing 0 (a 16-bit write) at the address + 0x40000000.

### SCU DMA (precautions win over the manual)

- **There are three levels.** Level 2 has the highest priority.
  - Level 0 moves up to 1 MB per transfer; levels 1 and 2 at most 4 KB.
  - Only 2 run at once in their priority order: a third, the DSP's DMA included, makes the order
    meaningless (20).
  - **Don't start level 2 while level 1 runs (35).**
- **What it can reach:**
  - **It can't use Work RAM-L (4):** only Work RAM-H, the A-bus and the B-bus. Anything to DMA to
    the VDPs (tables, textures, a level's data) must sit in Work RAM-H.
  - It can't write to the A-bus (1) or read from VDP2 (2).
- **Start factors:** V-Blank-IN, V-Blank-OUT, H-Blank-IN, Timer 0, Timer 1, an SCSP request,
  **VDP1's "sprite draw end"**, or a start bit. Each also needs the level's enable bit.
  - A trigger that comes while the level is still busy is held, once only (22). So a per-HBlank
    transfer must finish within one line.
- **Don't rewrite a level's registers while it runs (23): it hangs.** Clear its enable bit first.
  - Precisely: the mode/start factor register (D0MD, +0x14) and the address step register
    (D0AD, +0x0C). The read and write addresses aren't on the list.
  - Clearing the enable doesn't stop a transfer already running, and the status register that
    would say whether one is was deleted (13). For an HBlank-started transfer, wait a whole line
    after clearing it (the row counter moving on twice: `stop_dma` in `floor_fade_vdp2.c`),
    since such a transfer must end within its line (22).
  The transfer-count register is write-only (15).
- **Address steps:**
  - Read: the step bit must be 1 (4 bytes) everywhere but the A-bus I/O area (16, 17).
  - Write: B-bus writes may step 0, 2, 4 ... 128 bytes. Writing into every 32-byte VDP1 command
    takes a 32-byte step (the manual's example).
- **Indirect mode** runs a list of transfers in Work RAM-H, 3 longs each: count, write address,
  read address. Bit 31 of the last read address ends it. The list is aligned to its size,
  rounded up to a power of two (25).
- Transfers off a 4-byte boundary fall back to bytes at the ends.

### Interrupts and timers

- **SCU interrupts, level 15 (highest) down:** V-Blank-IN 0x40 (F), V-Blank-OUT 0x41 (E),
  H-Blank-IN 0x42 (D), Timer 0 0x43 (C), Timer 1 0x44 (B), DSP end 0x45 (A), sound 0x46 (9),
  SMPC 0x47 (8), pad 0x48 (8), DMA ends 0x49-0x4B (6, 6, 5), DMA illegal 0x4C (3), VDP1 sprite
  draw end 0x4D (2).
- **Don't write the interrupt status register (7).**
- **Timer 0** counts H-Blank-INs from V-Blank-OUT, and interrupts when it equals its compare
  value. It's a raster interrupt for any line:
  - in NTSC 224-line mode, 1 is just before the picture's first line and 224 just before its
    last;
  - 0 is the same moment as V-Blank-OUT;
  - over 263 never comes (30).
- **Timer 1** reloads every H-Blank-IN and counts down at ~7 MHz (one pixel), interrupting at 0:
  a point along a line, on every line or only Timer 0's (31).
- VDP1's sprite draw end interrupt marks when VDP1 finished. An FRC reading there would time
  VDP1 itself. Check what SGL already does with it before taking it.

### The SCU DSP

- An extra fixed-point processor in the SCU, at half the CPU clock (one step ~70 ns).
- Each step can do an ALU operation, two bus moves and a load at once.
- **Sizes:**
  - program RAM 256 x 32-bit words;
  - data RAM 4 x 64 words;
  - a 32 x 32 multiplier (48-bit result) and a 48-bit accumulator.
- It has its own DMA to Work RAM-H, the A-bus and the B-bus (B-bus into its data RAM: step 1,
  precaution 27).
- The CPU loads it through ports at 0x25FE0080-8C. Clear the end flag (bit 18) before starting
  it (26). Don't read the control port while it runs (36): that clears the overflow flag and
  can lose its end interrupt.
- It suits batched matrix x vertex work (it's how some games did their transforms). Nothing here
  uses it yet.

### The second SH-2 (dual CPU guide)

- **What they share:**
  - Both CPUs share every bus and run the same program.
  - When both reach outside their caches at once, one waits. That's why two CPUs aren't 2x.
  - Each has its own stack (set by the BIOS). Globals both write need care.
- **Starting the slave:**
  - Hold it in reset with SMPC SSHOFF.
  - Set its entry with `SYS_SETSINT(0x94, entry)`.
  - Release it with SMPC SSHON (0x02).
  - The BIOS gives it VBR 0x06000400 and SP 0x06001000, with only its FRT input-capture
    interrupt (vector 0x64, level 1) on.
- **Messages:** a 16-bit write to **0x21000000** signals the slave, to **0x21800000** the master,
  through the other CPU's FRT input capture.
  - Polling the capture flag (FTCSR bit 7) is quicker than the interrupt: mask the interrupt
    (TIER = 0x01) and clear the flag after each message.
  - A shared command word must be read cache-through (+0x20000000).
- **Changing the CPU clock (SMPC) resets the slave:** start it again afterwards.
- **Measure before giving the slave a job** (2026-11-28, the CD room's glow bar, `tube_glow.c`):
  writing a glow's cells (sums per 4 pixels, ~50 cells) as a slave job cost *more* than on the
  master: the master waited 2900-5600 ticks for it and ran slower itself (99% of a frame where the
  master alone was 52-96%). Queued first in the frame or last, to VDP2 directly or to RAM plus one
  DMA: the same. 98-99% on every shot, even with the tube nearly off the screen: cause not found
  (bus contention was a guess, not measured). The corridor's floor jobs work; this one didn't.
  Twice now in the CD room (the glow's cells, then the body's mesh at the podium): any slave job
  there cost ~15-20 points of a frame whatever its size; the same work on the master cost 5-8.
  Measure a slave job against the master before keeping it. `mwait` on the debug line shows the master waiting.

## Look and feel decisions so far

- The floor grid is one scale in every view: it's the player's ruler for speed.
- Walls must look grounded on the grid (the 125-unit grid continues up the wall).
- The arena is walled in every direction, so a pink "far away" glow is wrong: the user wants
  darkness beyond: the floor fogs to black. The sky is on again (`SHOW_SKY`), seen only above
  the wall tops; the user liked it back once the fog was in. It's meant to be a never-ending
  sunset: never let it run to black (`tools/make_sky.py`; the top of the 1st person screen
  shows sky texel ~77, about 1.5 rows per texel).
- The curved world was tried and reverted: walls sank onto the still-flat floor.
- Turns: a double tap is a U-turn, held to a 50-unit gap (`turn_gate`, the user chose this over
  grid-snapped turns: instant turns matter more). The user will check visuals I didn't ask
  about: reproduce what they describe in slow motion (Z) before theorising, and prove a
  theory by building the old behaviour once (as with the gap 0 vs 50 trail hole).
- A tuning constant that depends on game rules (the message's frames, so the spectator's steady
  pan speed: `ATTRACT_TEXT_FRAMES`, `_PAN_X256`, `_PAN_PHASE`) is measured by a unit test that
  rides it with the real modules and prints the numbers, then pinned there: change the font,
  route or speeds and the test fails, saying the new values.
- Camera flights: keyframes through a Catmull-Rom spline (`intro_flight.c`) carry speed through
  each key; easing key to key stops at each. Keys a power of two of frames apart make t a shift.
  The ends start and stop at rest when the missing neighbour is the key on the other side.
  Plain Catmull-Rom overshoots a near key after a big move (10000 high down to 150 then 35 dipped
  below 35): `flight_at` limits each key's slope (Fritsch-Carlson: 0 where the value turns or
  holds, at most 3x the step either side). Other segment lengths: t = frame x (65536 / frames) >> 8.
- Drawing the arena's walls from a moving high camera: VDP1 wraps corners >1023 px off centre
  into spikes, and wall_clip assumes a level eye on the floor. Up high, draw only the walls in
  the box round where the screen's corner rays meet the floor and the wall tops (view.c,
  `arrival_footprint`); low down, keep the camera far from every wall and use wall_clip from its
  spot. From 10000 up even 1000-unit floor tiles break into dashes: the floor needs 2000.
- Big flat VDP1 surfaces (the raised ground round the arena, `surround.c`): cut each rectangle to
  the quad where the screen's corner rays meet its plane (Sutherland-Hodgman), so every corner is
  on screen and in front of the camera; flat colour, so the quads can be any size. Sort with
  `SORT_MIN` (nearest corner) to force a piece in front, `SORT_MAX` behind. A probe projecting the
  pieces on the PC proved the geometry right when the screen looked wrong.
- What looked like the surround covering the far wall was the far wall's own thin texture rows
  dropping in and out (2000-long LOD pieces): compare with a build without the change before
  hunting a bug in it.
- (SGL, before 2026-11-08; jo 2026 uses only level 0) SGL used all three SCU DMA levels: 2 streams PCM sound while a sample plays (`PCM_Trans`), 1
  its own transfers (`DMA_Trans`), 0 CD reads (GFS) and `DMA_ScuMemCopy`. The floor fog sat on
  level 2 and died at the first sound, unnoticed for days (in 1st person the fog is only ~10 rows
  under the horizon). It's on level 0 now, re-armed whole every VBlank. To find what a closed
  library touches, search the .A for the register addresses (big-endian) and read the member's
  symbol names (no nm here: a few lines of Python parse the archive).
- Finding it: compare pixel rows, not impressions ("the floor looks lit" was wrong about 1st
  person); a full-strength test value (fog black from 1 unit) shows at once whether the fog runs
  at all; then narrow by view (iso, menu and opening flight fogged; after the break nothing did).
  Print internal numbers on the debug line. VDP2 registers like CCCTL read back 0 (write-only).
- Finding a slowdown: time parts of the frame with the FRC (`perf_part_add`, utils/perf.h; the debug
  line shows `bots` and `trl`), then narrow with temporary extra parts. Mednafen times the SH-2
  closely (YabaSanshiro does not). `cpu` over 100% is real: that frame took longer than a vblank.
- A stress test must look like play: the debug serpentine left each trail's live end diagonal
  across the arena, and diagonals divide per piece, so it measured a cost play never has.
  Removing per-pair divisions barely helped there; the real waste was pieces built outside the
  view wedge and then dropped. Count what gets built against what gets drawn (`poly`).
- E2E step files written from PowerShell get CRLF and silently do nothing: the "new" shots were
  the last run's. Write them from Bash, and check the shots' times.
- Bash: `cat > file;` with no input waits on stdin for ever (it hung a command for 2 minutes).
- Anything the camera does must ease, never snap: the boost's FOV following the boost level
  (6 degrees a frame) looked like a glitch to the user. Ease it (`ease_out_step`) and ramp the
  cause too; check the biggest per-frame change in a unit test, and show a slow-motion GIF.
- Small integer speeds lose fractions: a share of speed 7 rounded *down* added nothing on the
  boost's first frame. Round (+ half before the shift), and test the low end of a range.
- Ease-out turn camera: 6/16 of the remaining angle per frame. Z compares it with the old turn
  and toggles 1/8 slow motion; slow motion is useful for any feel tuning.

- **Full-screen glitches that cost nothing** (the designed crash, `main.c` `apply_breach_glitch`):
  VDP2's colour offset (`jo_set_screen_color_filter_a`, -255..255 per channel, every layer at once);
  moving SGL's projection centre with `jo_3d_window` (slWindow's last two arguments) slides every
  polygon on screen while the VDP2 floor stays put; full-width VDP1 quads for tear bands. A colour
  offset left on while the terminal screen shows tints its black background (solid magenta).
- **E2E shot names must sort**: the contact sheet takes them alphabetically, so `breach_8` lands
  after `breach_35`. Pad them (`seq -w`).

- **(SGL, before 2026-11-08) High Work RAM ended at 0x060C0000 for us**: SGL's sort list and work areas started there. jo's
  malloc heap is a static array in our BSS (`JO_GLOBAL_MEMORY_SIZE_FOR_MALLOC`, jo's default 384 KB),
  so every static array we add eats into the same space. Past the line, a JO_DEBUG build doesn't
  start at all: a black screen, every E2E shot black. Check `.bss` start + size in `game.map`.
  Now: the heap is 352 KB (makefile) and main.c adds low Work RAM (1 MB at 0x00200000, unused by
  jo and SGL) as a second jo_malloc zone, used only once the first is full.
- **`view_floor_quad` refuses planes under 100 below the eye**, so it can't be used for the floor
  in 1st person (the eye's 35 up): `view_ground_quad` is the floor's.
- **VDP1 fill, not the SH-2, can be the limit**: huge near textured quads (tall walls a few hundred
  units either side) plus a VDP1 floor took two vblanks (cpu only 36%: look at fps, not cpu). The
  E2E debug line's fps over a run shows where: crop it from every shot into one strip
  (`convert x.png -crop 330x22+0+0`, then montage).
- **VDP1 walks the off-screen part of a polygon too**: a wall piece allowed 80 units from the eye
  reached ~1000 px above the screen and halved the frame rate; keep tall pieces' near end at
  HIGH_MIN_FORWARD (240). Drawing a floor twice (an underlay under tiles) did the same. Gaps between
  VDP1 tiles show the VDP2 floor for free: use that for seams.
- **A floor seen from a low eye is nearly edge on**: from 15 up, looking level, 16-unit seams on
  the floor vanish. Detail on the floor needs the eye higher or looking down.
- **SGL sort bits are the low 2 of ATTR.sort** (SORT_BFR 0, MIN 1, MAX 2, CEN 3): mask with ~3.
  SORT_BFR draws a polygon straight after the one before: for things that must lie on top.
- **Walls you can walk up to** (on foot, `level.c` corridor walls): the arena's strips start
  `HIGH_MIN_FORWARD` (240) in front, which leaves a hole in a wall you stand 40 from. Starting them
  10 in front only works with two more cuts, or VDP1 drops to 30 fps: each column's top capped
  just above the screen (eye + 1 x its distance in front; 2 x looking up), and each end slid into a
  cone in front (`wall_clip_strip_in_cone`, side <= 1.5 x forward). A wall running alongside you
  otherwise starts thousands of pixels off the screen's side, and VDP1 walks all of them.
- **Python edit scripts: no `\r\n` or `\\` in a Bash heredoc, and none in a Write-tool file either**
  if the file gets edited later: one round trip turned `'\r\n'` into a real line break and the
  script didn't parse. Use `chr(13)`, `chr(10)`. Several files here are CRLF (`wall_clip.*`,
  `test_wall_clip.c`): read with `newline=''`, replace on LF, write back as found.
- **E2E timing is real time**: `hold left 0.5` is half a second of the emulator, and the crash in
  `breach.steps` lands at slightly different times run to run. A press the game ignores (too
  soon) silently shifts every later step: look at the debug line's position and heading in each
  shot, not just the picture.
- **E2E: a timed `shot` can miss a quick move by more than a second.** `wait` is the clock's
  `sleep` (run.sh). Zhou's kicks (0.2 s held) were missed three times running with the waits
  worked out from his form's times, and moving the waits 1.1 s later showed nearly the same
  frames (why isn't known: the film's frame count fits about real time). The film (`record`) has every frame the
  game showed: `python tests/e2e/film_frames.py tests/build/e2e/film.mov OUT 0 999999 30` writes
  every 30th, then narrow down (2026-12-03).
- **E2E: the pause menu's L moves the cursor, R changes the line**, and on "Jump to" each R is a
  jump at once, round the list through "stay" (jumps.h). From Zhou's place (the last), 8 R's to
  the CD block's hub and 5 back (kept_floor.steps); an L there moves off "Jump to" and the next R
  toggles whatever line it's on (the debug text went off).
- **A picture on VDP2's rotating floor lands turned** (jo: "clockwise rotated"): POOL.TGA's
  columns run north (-y) on the floor, its rows east (+x), its middle where the matrix puts the
  picture's middle (main.c, draw_kept_floor). A test pattern (`make_pool.py --test`: a red bar to
  the right, a green one to the top) showed it in one film.
- **`montage` takes one `-crop` for all its pictures** (the last given), even written between
  them: for rows cropped differently, montage each row on its own and stack them
  (`convert r1.png r2.png -append`).
- **VDP1 fills a quad with lines between edges 0-3 and 1-2, one per pixel of the longer edge.**
  A tapered quad (a wall beside you: near column 800 px, far 50) listed top-first draws 800
  full-width lines crammed into the short end: heavy overdraw. Listed bottom-first (LB, LT, RT,
  RB; same winding) the lines run upright and each pixel's filled about once. Corridor walls
  (`level.c` `upright_lines`): 49 -> 60 fps looking at a wall. Only for untextured quads (a
  texture turns on its side); the trails already list theirs this way.
- **But upright is wrong for a quad that's wide and short on the screen**: the stairs' fronts,
  facing you, upright were ~480 lines of ~20 px each, and VDP1 went to two frames (30 fps,
  CPU only 67%); lying (top-first), ~20 lines, 60 fps. Each line costs VDP1 a set-up whatever
  its length. `lay_wide_pieces_flat` (level.c) picks per piece, after the tops are capped. Three
  limits, each found by measuring:
  - only square-on pieces (columns within 5:4), as a tapered one's lying lines slant;
  - only big ones (upright > 80 lines): small far fronts laid flat cost 60 -> 54 fps, cause unknown;
  - only faces across the view (forward along the face < 0.5): looping over the ~100 corridor
    pieces beside you cost ~6% CPU for nothing.
  Sizes without division: times d0 x d1 / F, a column's h0 x d1, the width |s1 x d0 - s0 x d1|.
- **Cutting a strip to the screen with straight edges: only where both ends are cut.** VDP1 draws
  a straight edge between two columns. Raise one column's bottom to the screen's bottom edge (a
  plane: eye - 4 - tan(37 + pitch) x forward) while its neighbour's bottom is above that plane,
  and the edge between them slices through the visible wall: the floor showed through the
  tower's front. `cap_band_bottoms` raises a column only if both neighbours' bottoms are at or
  under the plane; a box side gets an extra column where the plane crosses its bottom
  (`grey_side_crossing`, two divisions per side). `cap_band_tops` has the same flaw in principle
  (its margin, 1 x forward, hides it). The cap must run per `block_band_add`: columns of two
  strips side by side in a band aren't neighbours.
- **SORT_CEN draws a long wall piece over boxes that stand against it**: a 250-long corridor
  wall piece's middle came out nearer than the stairs' fronts, and it was drawn over their ends
  (a right-angled notch where the stairs meet the wall). The corridor's walls bound it, so they're
  sorted by their furthest corner (`SORT_MAX`, `draw_corridor_walls`): behind all that's in it.
- **Painter's sorting can't keep a room's insides and outsides apart.** The corridor's walls are
  sorted by their furthest corner, so anything outside them (the city's towers) was drawn over
  them. Fixed with a portal (`grey_portal`, level.c): from inside, a tower's drawn only through
  the doorway's wedge on the floor plan (sides cut where they cross its edges: a division each;
  tops by `corridor_clip` to the wedge as a quad); from outside, the corridor's insides aren't
  drawn. Cull whole boxes first: 21 towers worked out every frame took the CPU to 128% (30 fps).
- **The VDP2 floor can be moved down**: `slTranslate` before `jo_background_3d_plane_a_draw` in
  the world matrix (`view_ground_height`): the city's ground at -3000. Its fog still assumes 35.
- **E2E: a run's line varies with taps before it.** `hold left 0.2` is real time, so the yaw it
  leaves differs a frame or two between boots, and a 13 s run ends 300 units apart. For A/B
  films, hold straight; take the turns after you've stopped.
- **The debug line's 6th row times the level's parts** (`perf.h`: ar co sd tp fl gr bd wk, each
  a second's worst frame as % of a frame). Read it before guessing: down the corridor it showed the
  glass floor at 33% and the box sides at 27%, the walker and SGL at 0. `tests/e2e/parts.steps`
  stands still at the slow views. A new part: `int frc = jo_time_get_frc();` before,
  `perf_part_add(PERF_X, frc);` after, and a column on the row.
- **Fog a small flat polygon by its colour, not Gouraud**: one level per glass tile, the colour
  darkened as a Gouraud table would (`depth_fog_darken`). Per corner, each tile cost six fog
  levels and two tables written into VDP1 RAM while VDP1 drew.
- **A fast path for what's far and wholly in view**: the general strip path (cut to the cone,
  caps, crossing column, fill-line check) cost ~2000 cycles a side even for a stair front a few
  pixels high, 2000 away. `grey_box_whole` sends those as they are. The test for "safe uncut":
  every corner well in front (GLASS_MIN_FORWARD past the box's radius) and within VDP1's range
  (sideways from the view's reach, up and down 4 x the distance in front).
- **SH-2 64-bit maths**: multiplies compile to `dmuls` (cheap); a division is `__divdi3` and a
  shift by a varying count `__ashrdi3` (library calls). Check with `sh-elf-gcc -O2 -m2 -S` and grep
  for `__` calls. Bring sums down to 32 bits before dividing; shift 64-bit values by 1 in a loop.
- **Finding what VDP1 chokes on**: stand still (2.5 s, the averages are a second) at the worst
  spot (`tests/e2e/stairs_perf.steps`), then rebuild with one thing off at a time (a temporary
  `#define`, looped from PowerShell with `-replace`, one film per build). Low CPU with low fps
  is VDP1. Compare cpu between builds only under the same script: it moved 78 -> 84% with a pass
  that changed nothing on screen. A counter printed on the debug line (main.c) showed how many
  pieces the pass actually touched (0 there), which pointed at the loop's own cost.
- **Standing on roofs** (`game/walker.h`): roofs keep their real edges, and walls are roofs too
  tall to step onto (keep `WALKER_RADIUS` off them). Shrinking every rectangle by the radius
  left an 80 gap between two roofs that touch, so stairs and kerbs couldn't be walked. Height
  follows the highest roof under the whole footprint (step up as your foot reaches it); lips go
  by your middle. Stepping up only when the middle arrived put the eye (35 up) below the next
  step's top 3 units from its front, inside the 10 min-forward cut: you saw in under the stairs.
- **Parkour moves are worked out whole before they start** (`game/walker.c`: a jump's flight, a
  vault over, a slide), so they're predictable. Against the whole area (56 roofs) one slide's 36
  frames were a third of a frame of CPU in one frame (`wk34`, 46 fps). Cut the area to the roofs
  the move can reach first (`roofs_near`): same answer, a handful of roofs.
- **Level of detail for many small boxes**: twenty stair steps ~1700 off were ~10% of the CPU (each
  tested, cut, handed to SGL) at a pixel each. Far off, draw a stand-in (a ramp, a profile);
  only the drawing changes, never what the walker stands on. One-thing-off builds (a `tt_exp`
  switch flipped by a scratch script, three films in a row) found it in one go.
- **Occluders and exact cuts aren't free on VDP1-bound views**: a near box face as an occluder
  freed VDP1 but cost more CPU than it saved; cutting box tops exactly at the screen's edge made
  the crate's view *slower* (48 fps). Measure both chips before and after.
- **A higher jump changes what a "clean drop" is**: measured from the jump's top, a 45 hop made
  an 80 drop a long one and every jump down was refused. Measure the drop from where you left
  (`take_off`); keep the top only for which roof you can land on.
- **A higher, longer jump can hit walls the short one never reached**: the grey box's platform
  jump flew into the tower past the lower roof and was refused. Re-run the grey box tests after
  changing any move's reach.
- **The corridor's halves go by `across`, not your view**: facing out, its "right half" (across
  8 .. 16) is on your *left*. An E2E film strafed the wrong way and ran up the stairs.
- **`films.sh`'s tag must not start the shots' names**: it leaves out shots named `<tag>_*` (its
  own sheets), so tag `yd` with shots `yd_*` made a sheet of nothing. Pick another tag.
- **The host tests build with MSVC here** (no gcc on PATH): `/W4 /WX`, and a `printf` string
  edited through bash heredocs lost its `
` twice. Use the editor for C string literals.
- **`view_floor_quad` won't do a plane under 100 below the eye** (`VIEW_QUAD_MIN_ABOVE`, meant
  for the arena's wall tops): a roof you stand on is 35 below. `view_roof_quad` has no minimum.
- **Grey box overdraw**: a box's side hidden by a neighbour as high must be skipped, and one
  box spanning a stair's width drew its full-height front behind the stairs. Glass tiles under
  the boxes are dropped at `corridor_open` (each corner under some box). Climbing was 45-60 fps,
  30 stood at the stairs' foot: the fronts' fill lines (above), now 60.
- **Looking down from up high, the level cuts drop what's on screen** (`level.c`, on foot): the
  near-wall cuts (min forward 10, cone 1.5 x forward) and the tile/top side tests assume a level
  gaze. Looking down, a point d under the eye is d x sin(pitch) further in front of the tilted
  camera, so it's on screen further aside and nearer: `wall_clip_camera.side_extra16`, sized from
  a strip's deepest point (capped at 6 x its top's depth: keeps corners inside VDP1's range), and
  `corridor_near_below`. The wall body's split into bands by depth under the eye. Each mistake
  showed as the white floor (VDP2, white after the breach) through a gap.
- **The sky (RBG0 plane B) is drawn outside the world matrix**: it only follows yaw unless moved
  by the pitch too (`view_sky_rise`); looking up opened a band between its horizon and the floor's.
- **Glass tiles chained SORT_BFR after the far glass** go wrong when there's no far glass (near the
  corridor's end): the chain hangs off the first tile listed, behind you, and drew over the steps.
- **Python on Windows writes CRLF** unless `newline=''`: a .steps file with CRLF fails in the
  Docker runner ("unknown step: wait_boot"). And never `git checkout --` a file to undo a probe:
  it also throws away uncommitted work. Copy it aside and back.
- **Memory: each part's big buffers are on jo's heap, not static** (`src/scene_memory.h`): the
  arena's trail meshes and prologue message are freed at the hidden load, the corridor's taken at
  the breach and freed when the arena starts again. BSS went from ~1 KB to ~91 KB under the line
  (ends 0x060A9C00). `python tools/bss_sizes.py` lists every .o's BSS variables, statics too (the
  map names only globals; there's no nm). jo's heap overflows into low Work RAM (main.c's zone).
- **Freezing the screen (the hidden load, `input.c`)**: block in the game step, counting vblanks off
  `JO_VDP2_TVSTAT` bit 3 (as jo's core does); SGL gets no new frame, so VDP1 keeps showing the last
  picture. The frame after runs at most `FRAME_STEPS_MAX` steps. Loading 4 small TGAs from the
  emulated CD took ~1.5 s: the hold's ~2 s in all. Freeze on a frame you've chosen: on the tear's
  last frame it froze on a terminal-screen flash (an empty terminal and a cursor).
- **jo_sprite_add_tga works mid-game** (into VDP1 RAM, not BSS): textures for later scenes can wait
  for a load point. `tools/make_glass.py` makes the corridor's broken glass (`GLASS0-3.TGA`).
- **Text in the world** (2026-11-26, the CD panel's labels: `tools/make_labels.py`, level.c
  `cd_panel_label`):
  - **Size it from a film first.** At arm's length a world unit was ~0.6 of a pixel, so a 5 x 7
    letter needs 2 units a texel (a pixel a texel) to read: words didn't fit on the buttons, which
    got signs instead.
  - **No one-texel diagonals** at that size: a `/` stepping one texel a row came out as broken
    dots (the power displays' first film). Make each row's stroke touch the next one's (`0x03,
    0x02, 0x06, ...`).
  - **A number that changes: a picture drawn when it does** (`cd_power_add`, the readout's way:
    the glyph bits into the room's memory, `jo_sprite_replace`), one quad, not a quad a digit.
  - **Many small textures in one file:** `jo_sprite_add_tga_tileset`, one CD read; the tiles' sprites
    are numbered in a row from the id it returns. Have the generator write the C table too.
  - **Textured quads ignore their colour**, so in a flat-coloured room lit by `cd_room_lit` they don't
    dim with the light. The fog's Gouraud table (`object_fog_set_quad`, the same level at all 4
    corners) dims them, but only by about half: ramp it twice as steeply and stop drawing them in
    near dark.
  - **Draw a small textured quad whole or skip it.** `level_face_textured` falls back to its flat
    colour when a cut leaves other than 4 corners: a label would become a solid block.
  - **Big block letters: a tiny texture, one quad a word** (2026-11-26, the CD room's sign:
    `cd_room_sign`). A texel a cell of the letters (CD is 8 x 5 texels), stretched over a quad (on the side walls, 26 x 28 units a texel):
    VDP1 doesn't smooth, so the blocks stay crisp. To dim it with a flat-lit room, write the texture
    again when the light changes (`jo_sprite_replace`, 80 texels: only while the tube strikes).
  - **Every flat face costs the master CPU, seen or not.** The same sign as 21 flat quads (a stroke
    each, through `cd_room_face`: placed, classified, cut) took looking up at a bare corner from 86%
    of a frame to 100%, peaks 121%, frames late: ~0.7% of a frame a face. Two textured quads: back
    to 81-87%. Count faces before adding detail.
- **A sprite over the 3D view goes at the HUD's depths** (2026-11-26, the CD room's manual held up:
  `level_cd_manual_draw`). `jo_sprite_draw3D`'s z is sorted with the 3D's polygons: at z 100 the
  room's faces were drawn over it (held, VDP1 busy, nothing seen). `hud.c` uses 2.4 to 6; the manual
  3. And `jo_sprite_change_sprite_scale()` takes a **float** (emulated): use
  `jo_sprite_change_sprite_scale_fixed(JO_FIXED_1)`.
- **A whole picture drawn by the program in one frame is frames late** (the manual's page, 240 x 208
  at 4 bits, then `jo_sprite_add_4bits_lut`: peaks of 235%, a late frame at every turn). Fill rows a
  byte at a time (`memset` the pairs), write text texels without per-texel bounds checks, and draw
  it a part a frame, showing the old picture meanwhile.
- **MSVC keeps two uses of a string literal apart** (the PC's tests): `strchr(CD_PANEL_GLYPH_CHARS,
  c) - CD_PANEL_GLYPH_CHARS` was nonsense there (garbled letters), though gcc merges them on the
  Saturn. Name one copy (`static const char glyphs[] = ...`) and use it for both.
- **A thing on the floor is under the view's foot from ~90 units in** (the eye's 68 up, the view
  37 degrees down at most). Something to pick up must be in reach from farther than that, or its
  sign (the manual's pulsing clip) is never seen while it works.
  - **List its corners from the texture's top left.** cd_room_face's upright quads start at the bottom
    right, which turns the text.
  - **Letters a unit or two over another face's edge lose a row** to it (the painter's sort, rounding):
    keep 2 units clear.
- **Pictures on one plane: chain them after the face they're on** (2026-11-26, the CD block's
  window, `game/cd_window.h`): `JO_3D_SORT_PREVIOUS` after the glass draws them in list order at its
  depth; sorted by their own depths, faces on one plane flicker. Add them only if the base face was
  added, or they chain onto whatever came before. And keep what matters clear of a recessed
  window's edges: from where you stand the reveal hides some (~10 units of a 20-deep reveal at the
  CD panel's distance), so the strip's zone 0 was at first behind it.
- **Every small face costs the CPU, however small on screen** (the CD block's window, 2026-11-26:
  measured in a film against the same film with it not drawn, `cd_window_cpu.steps`). ~45 quads
  (the window's marks and a readout a quad a character) took the room from 79% of a frame to 117%,
  51 fps. What brought it to 81-86%:
  - **Text that changes rarely: one textured quad**, its picture drawn by the program into RAM
    when the text changes and copied into its sprite (`jo_sprite_replace`: a DMA copy, and the
    SH-2's cache is write-through, so it sees what the CPU wrote). Colours come free in the picture.
  - **Faces on one plane: test the plane once.** Inside the guard band (`FRUSTUM_GUARD`), send them
    uncut: VDP1 clips to the screen. Their corners are a multiply and an add along the plane.
  - **Then fewer faces**: 9 ticks out, the scratch in 4 steps, not 8.
- **A mesh's worst case: count the planes that really cut it.** Each plane a face is cut by adds a
  corner at most; faces cut by `FRUSTUM_SCREEN` (5 planes) have at most 9 corners and 4 quads, not
  `FRUSTUM_POLY_MAX`'s 20 (the CD block room's arrays were sized for 20 and near the towers' they
  borrow: counted right, the window's rectangles fit and the block still shrank, 34 KB to 29 KB).
- **Out of room before the stack: shrink jo's static heap** (`JO_GLOBAL_MEMORY_SIZE_FOR_MALLOC`).
  jo-engine 2026 gives the heap the high Work RAM the program leaves free anyway, so taking 16 KB
  off it loses nothing and gives the program 16 KB. Check `jo_memory_usage_percent()` first (the
  debug screen's row 11): with the sounds in the sound RAM it's 2-8%.
- **A compile-time check in the PC tests**: MSVC refuses `CHECK(A <= B)` on constants (C4127), so
  check sizes where they're used, as an array whose size goes -1 when they're wrong
  (`cd_window.c`'s `cd_window_strip_fits`).
- **The game boots on foot in the corridor** (`BOOT_ON_FOOT 1`, src/features.h): round 5 entered,
  the corridor opened and the memory swapped (no freeze), you stood near the stairs. Corridor
  films run straight from the build: `tests\e2e\run_e2e.ps1 -Steps greybox.steps` (~50 s, with
  `wait_up` in place of `wait_boot`: the corridor's red-black isn't the arena's navy).
  `film_round.ps1` builds with 0 for the arena's rounds and puts it back after.

- **One 3D clipper for everything on foot** (`game/frustum.h`, level.c `level_face_add`): planes
  from the eye (near, the screen's edges, a portal's edges), Sutherland-Hodgman, the new corner
  worked out from an edge's inside end so two faces sharing it agree. It replaced every floor-plan
  cut on foot. What it took to make it as cheap as the special cases:
  - **The SH-2 shifts only by 1, 2, 8 and 16.** `1u << i` with a varying i, `>> 14`, and a signed
    `>> 8` or `>> 10` are library calls (`___ashlsi3`, `___ashiftrt_r4_N`). In a loop over planes
    and corners they were most of the time: walk a bit (`bit <<= 1`), and use `>> 16` of a 64-bit
    product (one `dmuls.l`). Grep the `-S` output for `___`.
  - **A box lined up with the axes against a plane**: its centre's distance plus and minus
    |nx| hx + |ny| hy + |nz| hz is its furthest and nearest corner (`frustum_classify_box`, tested
    against the 8 corners). Eight corners against eight planes was a sixth of the frame.
  - **Cull at the screen's edges, cut at a guard band** (2 x the screen): cutting every face that
    touched an edge was a fifth of the frame. But a face reaching past the guard band is cut at the
    screen's edge itself: the stairs' fronts (lying lines) cut at the guard band had VDP1 walk every
    line twice the screen's width, 30 fps.
  - **Test groups first** (the stairs as one box, the city's rows): `grey_groups`.
- **Don't fill the floor twice on VDP1**: a white floor under the tiles for the seams took the corridor
  to 30 fps and the stairs to 20, cut exactly to the screen or not. Seams as VDP1 polylines on the
  tiles' own corners cost no fill and no extra corners: a quad listed a, b, c, b draws just a-b and
  b-c (a polyline always closes, and a, b, c, d would draw d-a across the tile). One line a seam:
  each tile draws the three edges facing one way (corners 2 to 5), its neighbour the others.
- **Is it the new polygons' pixels?** The stairs went 60 to 30 fps with the outlines. Rebuilt with
  every outline a single point (the same polygons, no pixels), still 30: so not the lines. The view
  was at VDP1's edge already, from the stair fronts walked out to the guard band; cut at the
  screen's edge, it's 60 with the outlines. SGL's sort runs after our callbacks: not in `cpu`.
- **The VDP2 floor far below shimmers**: moved 3000 down under the city, its grid's lines were far
  finer than a pixel, so turning, the whole plane flipped between line and cell colours (navy and
  white). On foot its palette goes black (`set_floor_colours`): VDP2's the background, as the
  stable Saturn 3D games use it, and everything you stand on is VDP1.
- **A SORT_BFR chain needs a first polygon that's surely deepest**: moving the deepest tile to the
  front left its outline (added after it) before it, and the tile covered it. The glass floor's
  chain hangs off a dot at the floor's deepest point (`glass_anchor`: a quad with four equal corners).

- **A polygon left half filled, a wedge, is VDP1 running out of time, not a clipping bug.** With
  `JO_FRAMERATE = 1` an unfinished frame is shown as it is, and VDP1 draws back to front: the
  *nearest* polygon (the floor at your feet) is the one cut short, part way through its fill
  lines, so it looks like a diagonal cut that changes as you turn. Check the debug line's
  `vdp1 over` before looking for a cut (2026-11-12: the CD block hub's roof). The debug line's
  figures lag about a second: after a turn they still show the last view's.
- **Low in the city, towers are sides, not tops.** From above you see roofs (small). From below
  every tower's side fills a screen column: overdraw is the cost, and hiding (`game/skyline.h`:
  2D, on the floor plan, a tower behind a nearer taller one) is what helps, not cheaper cutting.
  Pick hiders by near *and* tall: the nearest towers at a hub are low and hide nothing.
- **Far landmarks: polygons at real places, not a sky picture.** A VDP2 sky image is free but at
  infinity: no parallax by position, nothing hides it, and one landmark can't be left out. A
  cutout of 2-6 flat polygons 20 000 away gets all three from the pipeline that's already there
  (`game/landmarks.h`). What to mind: world coordinates must stay under 32 768 (jo's 16.16), so
  under ~30 000 from the arena's middle; only draw them where there's a view to cut to
  (`level_view_on`: 1st person), or every one behind the camera still costs jo ~0.45% a polygon;
  and anything below the arena's floor shows *in front of the walls* from the arena (the floor is
  VDP2, behind every polygon): start such things at z 0 there.
- **cpu over 100% with little to show for it: look at who's waiting.** The part timers
  (`perf_part_add`) and `cpu` are the master's clock, and include the time it waits for the
  slave at `slave_draw_end`. jo says how long: `jo_core_master_wait_time()` (microseconds; the
  debug screen's `mwait`) and `jo_core_slave_idle_time()` (`sidle`: negative when the master
  waited). At the CD block's hub the master waited 4-21 ms a frame (of 16.7) for the slave to
  draw ~40 big tower faces; drawn on the master instead, cpu 99-163% became 48-82%
  (2026-11-13). Hours went on trimming code that was a third of the cost: read `mwait` first.
- **Time by parts before optimising, and split a part again when it's big.** Three temporary
  `perf_part_add` timers inside one function (borrowing the debug line's unused parts) found the
  costs in minutes; guessing from instruction counts was out by 2-3 times every time. On the
  SH-2 (Mednafen's timing) a rejected candidate in a loop costs ~100-300 cycles, a face built
  ~1500: 84 towers a frame is a lot, 40 polygons isn't.
- **What depends only on where you stand, work out ahead.** Which towers hide which never
  depends on which way you look, and the city's static: `city_seen` (a bit per tower per quarter
  roof, made by a PC tool from city.c's own table) replaced a per-frame search. A unit test that
  works the table out again with the game's code, bit for bit, keeps the tool honest and fails
  when the table's stale. A whole roof was too wide a patch (65 of 84 still seen): quarter it.
- **VDP1 reads a sprite's whole texture however small it's drawn**, unless high speed shrink is
  on (`jo_3d_set_mesh_polygon_high_speed_shrink`; CMDPMOD bit 12, VDP1 version 1). A ring of 16
  strips of a 128 x 64 texture, each ~70 x 66 pixels on screen, cost VDP1 its frame at the hub
  (37 fps with, 60 without); with it on, fine. Mednafen models the saving.
- **Films drive the pad by timed key presses and aren't exact:** the same film turned different
  ways on two runs (`hub.steps`). Compare runs by what a shot shows, not by its number; for an
  A/B, stand still (`corridor_still.steps`).
- **Two pictures in one 8-bit tile, picked by palette.** A VDP2 plane's tile can hold two
  patterns at once: index = pattern A's value x (B's count) + pattern B's value. A palette that
  colours by `i % B` shows one, a palette that colours by `i / B` the other. Switching is a
  palette write (256 colour RAM words), not a CD read and a second tile in VRAM: the arena's grid
  and the city's circuit board share FLOOR.TGA (`tools/make_floor.py`, game/board.h). Leave
  index 0 as the background of both. A unit test reads the TGA and checks the palette as loaded
  depends only on `i % B`, so the arena can't see the board.
- **Palette cycling for movement for free:** give the texels along a trace a phase class each
  (32, by distance along it), light a few and move them on: pulses run along every trace for
  ~180 colour writes every 4 frames, nothing redrawn (game/board.h).
- **The floor drawn larger than 16 times (`view_floor_shift` 5):** `floor_wrap`'s repeat must
  be whole tiles (FLOOR_WRAP << (shift - 4)), or the floor jumps as you cross it. Fine detail
  seen from far up must be ~10 texels wide or it's a 1-2 pixel speckle (the board at shift 4 from
  the hub).
- **The floor fog's colour is one colour RAM entry** (the line colour table names it on every
  row): `floor_fade_set_colour` turns the whole fog at once. Keep a copy to compare: don't read
  colour RAM back. A black floor fogged blue is a blue floor: change the fog with the floor.
- **VDP1 walks what's off the screen too: trim each end of a long face by its own distance.**
  A tower's side trimmed to the screen's height by its *further* end's distance reaches far past
  the screen's top and bottom at its near end (inside the guard band, so nothing cuts it), and
  VDP1 walks every pixel of it. Trimmed end by end (a trapezoid, the same plane) the hub went from
  30 fps to 60 with nothing else changed (2026-11-13). An A/B that shows "no difference" when the
  films' own swing is 36-60 fps hasn't shown anything: the cost was there, hidden by missing
  skyline strips.
- **A bug can be hiding a cost.** The skyline's strips went missing on turns; fixing that put the
  whole ring on screen and the frame rate halved. When a fix makes things slower, A/B the parts
  (`if (1) return;` in each, one film each) before blaming the fix: here the pyramid and the ring
  were both innocent.
- **A textured ring's strips: under 20 degrees wide on foot** (the screen's edge is 37 degrees
  aside, the guard band's 57), or whole strips go as you turn or look up. Halve a strip by
  cutting its picture into two sprites (`jo_sprite_add_tga_tileset` with two `jo_tile`s), not by
  repeating the picture twice as often.
- **Painter's order and one very big face:** a piece of a huge face cut to the view sorts by one
  depth, and can come out over the wall and floor it's behind. Don't draw the part that's hidden
  anyway (the pyramid's slope below the corridor's walls, from inside it), and chain what must
  follow a face to it (`JO_3D_SORT_PREVIOUS`: the disc on the mirror's far wall, 13 000 beyond it).
- **The film boots facing out of the corridor** (the debug line's heading says W): `hold left 1.6`
  is the half turn to face the mirror, and it lands a little off.
- **Hand the slave work, not only drawing** (`slave_draw_job`, src/slave_draw.h): jo's slave
  draws a mesh it's given, but building it (testing, cutting, fogging each tile) stayed on the
  master: 23-28% of a frame for the glass floor while the slave idled 4-10 ms (`sidle`). As a job,
  the floor went to 3% on the master and the corridor to 60 fps. Before moving code: list every
  global it writes (`level_cut_exact`, object_fog's table count were the two here) and keep those
  parts on the master; what it reads must not change until `slave_draw_end`.
- **From the CD block hub (`BOOT_AT_HUB 1`) you face west; the arena and its pyramid are east.**
  `lift.steps` turns N, E, S and never faced it squarely: `lift_pyramid.steps` turns on the pad.
  A film meant to show something: check that the thing is in its shots before comparing builds.
- **`level.c` can be locked by another program for a moment** ("a user-mapped section open"):
  an A/B script's write then fails with nothing changed. Run it again.
- **Order the slave's jobs to overlap the master's work**: a job queued last in a pass only
  moves the wait (the master reaches `slave_draw_end` and waits for it). Queued first, it runs
  while the master builds the rest: the body in the mirror, moved to the front of the pass, took
  the mirror from 46-55 fps to 56-61.
- **A film's held turn depends on the frame rate**: the corridor at 60 fps turned a 1.6 s hold a
  quarter further than at 53. After a speed-up, re-check the films' headings (debug line 3).
- **Count with a timer slot**: `perf_part_add(PERF_BANDS, jo_time_get_frc() - 149)` adds about
  1% of a frame (a frame's ~14 900 FRC ticks) each time it's called, so the debug line's `bd` reads
  a count (the most in a frame, that second). Found that the boxes sent only 5-11 city sides a frame
  from the corridor while their part took 31-59%: the cost was deciding, not drawing.
- **Mednafen's films are deterministic**: the same build and film give the same digits. A variant
  that reads digit for digit as the last one changed nothing on screen or in time (the pyramid
  handed to the slave: it isn't drawn in the corridor at all). The debug line's `late` counts up
  over the run; it doesn't reset each second.
- **Work it out ahead, not "once" in the game**: one pass over 84 towers x ~27 hiders x 2 eyes with
  the game's own hiding code was ~60 ms on the SH-2 (3 late frames as the corridor opened; spread
  12 towers a frame, 11). As a generated table (`tools/make_city_seen.py`), it's one bit test.
  Something that depends on the round (the corridor's width) can still go ahead: work it out for
  the widest case if a wider one only sees more.
- **"The floor's clipping" on foot is VDP1 not finishing.** With `JO_FRAMERATE = 1` an unfinished
  frame is shown with its last commands missing, and the roof under you is nearest, so last:
  it's cut off in a wedge. Read the debug line's `vdp1 over` where it's seen; any count is this,
  and the cure is less fill, not a clipping fix. Two films in the wrong places showed nothing:
  it's only in the views with the most overdraw (from the hub, south and east along the rows).
- **Cut a partly hidden side back to what shows** (`skyline_trim`): leaving out only what's
  wholly hidden still fills every sliver's whole side. Where a side comes out of a hider's
  shadow is found by halving with the same in-the-shadow test (cross products), six steps: no
  division, and it stops inside the shadow, so it errs towards drawing.
- **.NET file calls in PowerShell don't follow `Set-Location`:** `[System.IO.File]::ReadAllText`
  with a relative path goes by the process's folder. Give them full paths.
- **A textured quad can't be cut: keep it narrow instead.** Cut by the view, VDP1 stretches the
  whole texture over the piece, so a textured strip (the skyline, level.c) is drawn whole or not
  at all. Drawn whole, a wide one beside you reaches far past the screen (jo cuts past its guard
  band with the CPU; VDP1 walks the off-screen pixels): 16 skyline strips 6500 off were 46 degrees
  each, 30 fps. Make them narrow enough from the nearest place you can stand (~25 degrees), and
  skip any that crosses the guard band.
- **The corridor has no headroom:** cpu 99% at 60 fps before anything is added; ~30 sky polygons
  took it to 48-51. A/B with the new thing switched off (`if (... || 1) return;`), same film, is
  the only honest measure: films that walk by time (`city.steps`) stall when the frame rate drops.
- **Films keep old shots:** `run_e2e.ps1 -Out folder` adds to the folder. Rename a film's shots
  and the old names stay and land on the contact sheet: clear the folder first.
- **Docker Desktop isn't always up:** `docker` then fails with "failed to connect to the docker
  API ... dockerDesktopLinuxEngine". Start `C:\Program Files\Docker\Docker\Docker Desktop.exe`
  and wait for `docker info` to answer (about a minute) before filming.
- **`BOOT_AT_HUB 1`** (features.h, with `BOOT_ON_FOOT 1`) stands you on the CD block's hub, 150
  short of the lift's pad: films `hub.steps`, `lift.steps`. Both 0 to commit.

## Other people's Saturn work: what they measured

### Tomb Raider from 12 to 30 fps (AJBats, devlog video, read 2026-11-11)

<https://youtu.be/xIRVa_ZVdvY>, source <https://github.com/AJBats/saturn-tr-remix> (libyaul, not
jo; OpenLara's game logic on a renderer of their own). Their figures are on a real Saturn, at
30 fps; ours is a 60 fps game, so a millisecond is worth twice as much here. None of this is
measured in our game yet: docs/BACKLOG.md has the rows ("From the Tomb Raider devlog").

- **Two deadlines, and VDP1's is the earlier.** VDP1 has to finish before the TV's blanking gap:
  30.9 ms of a 33.3 ms frame for them. Miss either and you lose a whole vblank (30 to 20 fps; for
  us 60 to 30). They started at 75 ms of VDP1 and 43 of CPU.
- **VDP1, in the order they won it:**
  - High-speed shrink (HSS, see "VDP1: what a polygon costs") on: free speed, a little less
    clear at distance. Flipped on and off in a still you can barely tell; in motion, a little.
  - **Mow the lawn the long way.** VDP1 fills a face as lines from its A-D edge to its B-C edge,
    and each line costs time to start. Give it the corners turned a quarter so the lines are
    fewer and longer. VDP1 can mirror a texture for free but can't turn one, so a turned
    textured face needs a turned copy of its texture in VRAM: memory for speed. Done for the
    level first, then for characters and objects: 3 ms more. **An untextured polygon has no
    texture to turn: it's free.** (Our `lay_wide_pieces_flat` is this, for the walls.)
  - Mipmaps (half and quarter size copies): VDP1 reads fewer texels. With HSS that's six levels
    of detail. Memory for speed again.
  - Gouraud costs: where a polygon's four corners have the same light, darken its colours and
    turn shading off. 3 ms.
  - VDP1 clears part of the screen for free in the blanking gap, but not all of it, and clearing
    the rest is dear. Cheaper: make the level airtight, so polygons cover the screen anyway.
    (Ours can't: the floor and sky are VDP2, so VDP1's frame must be clear where they show.)
- **Two CPUs, one bus:** they slow each other a little, and both busy is still a net win. But
  **a CPU waiting for work must not spin on the bus**: starting the second CPU's work sooner
  helped little because it was "flooding the bus with noise" while it waited.
- **Small CPU wins, about a millisecond each:** hot work and data in fast RAM (Work RAM-H; a
  level's data stretched across fast and slow RAM was moved wholly to fast); touch the bus less
  (keep the hot loop's code and data in the SH-2's 4 KB cache: Kaze Emanuar's N64 advice);
  compile most code for size and hand-pick the hot files for speed. Their compiler test
  (docs/compiler-bakeoff.md there): GCC 8.4, 9.3 and 14.2 within 3% of each other; `-Os` 1-2%
  slower than `-O2` in the hot loops and 25% smaller (30 KB). Their C vertex transform cost
  ~270 cycles a vertex: hand-written SH-2 moved far more than any compiler flag.
- **The SCU DSP:** their first vertex program was 147 instructions a point and still saved
  frame time end to end; Sonic R's is about 14. The lesson from Sonic R: don't treat it as a
  CPU. Give it only what it's good at, whole rooms or models as one job, four points at a
  time, so it never stops to wait. Even so there was little for it to do.
- **No second pass.** The renderer they inherited (32X: the CPU draws) listed every face, then
  came back to draw. With VDP1, each face writes its draw command the moment it's made.
- **Small things cost what big things cost.** A model in segments costs per segment however
  few pixels it covers: the rat had more geometry than the T-Rex. Join segments at viewing
  distance; a bridge's 3D ropes became sprites facing the camera.
- **Look for work that's thrown away.** They coloured red every polygon the CPU processed and
  then discarded: a room with a sliver in view was processed whole; the visibility walk
  visited rooms several times; a hidden crocodile was drawn.
- **A pipeline stage for the second CPU:** it runs the *next* frame's game simulation while
  the main CPU builds this one (from Norton's Doom devlog), so the work is spread over more
  time. The cost: the pad is read a frame early, 24 ms more latency. For a game whose first
  rule is the controls, that's the wrong trade unless nothing else is left.
- **Compare like with like:** OpenLara's camera saw less than the retail game's, and it let
  near polygons warp instead of clipping them. Restoring both cost them their 30 fps again. A
  number from another engine carries its camera and its clipping with it.

### jo's first-person shooter sample and SegaXtreme threads (read 2026-11-15)

What they mean for us is docs/BACKLOG.md, "Stabilise graphics" (tasks SG-1 to SG-12). None of it
is measured in our game yet.

- **`Samples/demo - first person shooter`** (upstream jo, not in our fork until it's merged: read
  it with `git show upstream/master:"Samples/demo - first person shooter/main.c"`):
  - 30 fps (`JO_FRAMERATE = 2`): frame buffers swap only when VDP1 has finished.
  - Rooms and doors are data (`jo/cell.h`): `jo_cells_prepare` finds the rooms seen through
    portals, VDP1 clips a far room to its door's rectangle (`jo_cells_set_portal_clipping`), a
    wall filling the screen sets a depth limit (`jo_3d_set_depth_limit`).
  - `plan_draw` (guards.c): each person gets a near model, a far model or nothing, decided
    before drawing from last frame's VDP1 command count, with commands kept back for the weapon
    and HUD. Deciding while drawing, on two CPUs, made people blink.
  - The share of work between the CPUs follows their waits (`jo_cells_balance_share`).
  - `DEMO_BENCH`: a build that plays a view with no input and shows a green or red screen;
    jo's `tests/run_tests.py` reads it (`tests/README.md`). Also there: glitch views (holes,
    stray pixels, against a magenta background) and time and size budgets
    (`tests/golden/budgets.json`).
  - Its rooms cover the screen, so it never clears VDP1's frame. Ours can't: the floor and sky
    are VDP2.
- **Mimas Engine (N0rt0N85, SegaXtreme, July-August 2026: a hardware-drawn Doom):**
  - VDP1 in 1-cycle mode (a swap every field) drops the end of its list when it runs over:
    "overrun does not cost time, overrun costs content". Our `JO_FRAMERATE = 1` is this mode.
    Their cure: manual change, swapping when VDP1 is done.
  - **CEF (EDSR bit 1) isn't a safe "finished" test on a console**: read as set on 30-60% of
    frames in one run, never in another. They gate on the command address register (COPR).
    Our gauge (`game/vdp1_gauge.h`) uses CEF, BEF and LOPR: check it on the Saturn.
  - Their emulator (Ymir) never overran, so every verdict formed on it was void.
  - Give VDP1 only what it finished last frame; rank what's dropped by distance, not by size on
    screen (size pulses with animation, so the flicker hopped between two enemies).
  - Sky showing under the horizon for a frame: two descriptions of the same boundary written at
    different moments. Write both when the picture is presented.
  - Comparing fps between two builds was noise for them: they toggle each change live.
  - Two errata in the developer CD's VDP1 manual (ST-013 p.38-39; the Kronos team's corrected
    scans are right): "one FRAME" should read "one FIELD"; erase is VBE and FCT 0 with FCM 1.
    VBE is in TVMR (bit 3), not FBCR.
- **XL2 and Ponut (Sonic Z-Treme, HELLSLAVE):**
  - Pixels written matter more than quads; a distorted quad can nearly double them; textures
    cost far more than flat colour. About 750-1000 textured quads at 30 fps.
  - A polygon across the near plane or the screen's edge can take the frame to 15 fps: VDP1's
    pre-clipping only skips whole lines. Turning the quad so its first corner is on screen
    cured it. Pre-clipping off for quads wholly on screen is a small gain (jo does this).
  - The near plane's distance matters a lot: "too close and you can really destroy the
    frame-rate".
  - XL2 moved from a BSP to portals to make bigger maps quicker to build.

## Reference projects in this repo

- **`Projects/FPS Collision demo`** (XL2, 2017: a rough first-person demo with walls, floors,
  slopes and stairs) is worth reading for Work RAM:
  - A two-level collision index: chunk boxes (`BSP_BB[i]`) each list a range of collision boxes
    (`BB_start..BB_end`). Test the chunks first, then only the boxes inside the ones you touch.
    Drawing culls by the same chunks. For us that's simpler as the plan's grid: cell = position
    shifted, and each cell lists its roofs.
  - A level is one file read into Low Work RAM (`Loading.h`, `LoadBinaryMAP`), laid out one after
    another: meshes, points, polygons, attributes, textures. Don't copy its 4-byte reads with a
    byte swap per value: write big-endian from the PC tool and read in big chunks.
  - Stair climbing is eased (at most 10 up a frame). Our `step_axis` snaps the feet: ease the eye
    only, Quake-style, so collision stays exact.
  - Blender to OBJ to a tool that writes the mesh and a separate list of collision boxes:
    collision is never the drawn mesh, as with our walker roofs.
  - Smaller ideas:
    - slopes as per-box height tables (800 bytes each; a slope x along >> 16 is cheaper);
    - auto-crouch under low ceilings;
    - camera roll = turn speed x 2;
    - turn speed halved each frame;
    - `slSetDepthTbl` and `slSetDepthLimit` to fade far polygons to black.
  - Its "faster one way" bug is rounding: `jo_cos_mult(...)/10` mixes `/` (rounds toward zero)
    with a shift (rounds down), so negative speeds lose more. Keep positions x256, with no
    division.
- **Running and vaulting (`game/walker.h`)**: the run is held forward (no button). At a full run,
  a lip is a jump only if `vault_off` flies the whole jump first, on a copy of the walker, and it
  lands clean. That's predictable because nothing steers in the air: the flight goes by
  `air_dx`/`air_dy`, fixed as you leave. Two traps found:
  - `fall()` tested the sideways move after the frame's drop, so on the landing frame the
    roof's own side stopped you, 1 under its top. It now moves across at the height before the
    drop.
  - A vault up via the footprint left your middle over the ground, so the next step was a lip
    and you jumped straight off. The vault up now carries you on by `WALKER_FOOT`.

  Tests that hold forward a long way now reach a run: start them near a lip or wall to test
  walking there.
- **Tracing a pure module on the PC**: copy the .c to the scratchpad, add printfs with a Python
  patch (`chr(92)+'n'` for the backslash), and build it with a small .bat that copies
  run_tests.bat's vcvars lines. Run the .exe in a separate call: run from the same .bat right
  after `cl`, it was "not recognized".
