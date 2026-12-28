# Cut levels

**Some levels may fail to load, crash or be impossible to complete.** Open **CutLevels.cmd** after Windows setup, search by title or identifier and double-click a row. The first scan can take a minute. Close the game before switching boards.

- **Puzzle, Challenge, Boss Battle and Unknown** use Story Mode, first constellation, first planet, Play. The first launch may show the intro. The thumbnail is a diagram generated from the selected tiles. It omits scenery and characters.
- **Battle** uses Multiplayer, Create a Game, Start with CPUs. The local server overrides the chosen pack for that session. The menu's original pack art may still appear.
- The selector stages a separate installation in `work/cut/work/game` and uses `work/cut/saves`. This reuses a Story slot only inside the preview. Normal Story, multiplayer lists and saves stay separate.
- An original row keeps its level data. **(Repaired)** rows are optional copies that fix missing or incorrect information links, omit unavailable scenery or substitute the appropriate beach scene for Level 96. Missing scenery may leave an empty background. Variants are generated on launch. The source is never overwritten.

## What is in the Mac edition?

The tested Mac edition has 489 level bundles. All 218 names from the tested iOS edition are present on Mac. The other 271 names occur in neither the 163 distinct Story selections nor the 21 multiplayer selections. The internal information links identify 225 puzzles, 28 challenges, 14 battles and three boss battles. One lacks a mode and is tried as a puzzle. A few links point to other levels, so classifications are provisional.

One bundle contains two different versions of Clockwise Box. Both are listed, making **272 original choices and 140 optional repair copies**. The identifier ending in `.2` selects the work-in-progress version. The preview copy narrows the lookup to the selected entry without changing either original layout.

Open Sesame loaded and accepted keyboard arrows. Two clients finished a short Bouncy Bouncy! match. Level 96 loaded after repairing its information link and scenery. **The Drop** previously crashed on tightrope-bridge exit due to a recompiler trampoline bug in `tools/recomp.py`; after fixing that bug, The Drop now completes full Battle matches to Final Results. Two experimental repairs (`atkinson19_lockpicking` and `atkinson20_lockpick_challenge`) stalled on the loading screen with a missing-object exception, so unverified repairs remain marked experimental. Use `CutLevels.cmd --audit` to regenerate the local comparison.

## Likely duplicates

Fourteen extras match selectable boards and four more match shared, unlinked files. The comparison checks tiles, fences, bridges, serialized entities, arrow inventory, mode, level conditions and boss settings. It does not prove identical gameplay, presentation or file contents. Eleven more extras match a selectable layout and entities with different rules. Another 18 match only layout. All remain available.

| Mac extra | Matching board | In normal selection |
|---|---|---|
| `ja_experiment_0048` | `c11_atkinson37_cross_the_moat` | Yes |
| `ja_experiment_0049` | `c11_atkinson36_trampolines` | Yes |
| `ja_experiment_0054` | `c10_atkinson43_leaps_and_bounds` | Yes |
| `ja_experiment_0055` | `c11_atkinson46_serpentine` | Yes |
| `ja_experiment_0056` | `c13_atkinson54_around_the_block` | No |
| `ja_experiment_0057` | `c13_atkinson55_clean_sweep` | Yes |
| `ja_experiment_0058` | `c13_atkinson56_break_stuff` | Yes |
| `ja_experiment_0060` | `c18_atkinson48_hold_the_door` | Yes |
| `ja_experiment_0065` | `c10_atkinson44_back_and_forth` | Yes |
| `ja_experiment_0068` | `c15_atkinson58_forced_error` | No |
| `ja_experiment_0070` | `c18_atkinson53_davey_jones_lockup` | No |
| `ja_experiment_0076` | `c12_atkinson63_plus_points` | Yes |
| `ja_experiment_0080` | `c12_atkinson66_pinball` | Yes |
| `ja_experiment_0094` | `c14_atkinson70_two_by_two` | Yes |
| `ja_experiment_0095` | `c15_atkinson72_half_time_snack` | Yes |
| `ja_experiment_0096` | `c18_atkinson74_rerouting` | Yes |
| `lavelle02_plane8x6_intro_easy_leveldefinition` | `c07_lavelle02_plane8x6_intro_easy_leveldefinition` | Yes |
| `level59_plane_12x9_wip` | `level57_plane_12x9_easyteleport` | No |
