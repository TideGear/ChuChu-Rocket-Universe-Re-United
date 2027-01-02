# Mac 1.2.1 and iOS 1.3.0: known differences

**This list is not exhaustive.** It records what a quick comparison on 2026-12-26 turned up. Anything not mentioned here is unchecked, not confirmed identical. The iOS version was never run, and neither version's game logic was compared.

Re-United is built from the Mac version. Both editions can supply multiplayer rules and tile graphs. See the [platform roadmap](roadmap.md).

## Mac 1.3.0

**The Windows build can use Mac 1.3.0. This is still in development and not in a release yet.** The Linux and Mac builds still need Mac 1.2.1.

- It is the iOS 1.3.0 game for the Mac: Unity 2020.3.12f1, Intel and Apple Silicon code. All game data in the 218 level files, the 17 language files and the multiplayer rules are identical to iOS 1.3.0.
- It has the save slots and the nine startup logo videos. Where this page calls something "iOS only", it can also mean "new in 1.3.0".
- It does not have the 271 extra levels of Mac 1.2.1.
- Its textures use desktop formats.

## Safety of the tested copies

All three were checked on 2027-01-01 for dangers to Windows, Mac, Linux, Android and iOS: every file was searched for hidden programs, scripts, installers and profiles, every program for added libraries, and Windows Defender scanned them.

| Copy | Result |
|---|---|
| Mac 1.3.0 `.dmg` | **One harmful script** beside the app, with a Chinese name meaning "repair software damage". It asks for the administrator password and turns off Gatekeeper for the whole Mac. `tools/image_safety.py` finds it, asks, and replaces it. Nothing else harmful was found. |
| Mac 1.2.1 `.dmg` | Nothing harmful found. |
| iOS 1.3.0 `.ipa` | Nothing harmful found. SEGA's signature was replaced, so its code cannot be proven original. |

In both Mac copies, one byte was changed to turn off the Apple Arcade check. With that byte put back, the page it is in matches SEGA's signature again, and every other page of code matches as it is. Four pages of data in 1.2.1 also differ. They hold no code. The small program that starts the game is unsigned in 1.3.0 and comes from another Unity game in 1.2.1. It only starts Unity.

This port ignores the Apple Arcade check whichever copy you give it, including an unmodified one. The game left Apple Arcade in September 2022, so the check can no longer succeed. Your original file is not changed for this.

## How it was compared

File names, asset names, sizes, some raw asset data, and the text and code names in the IL2CPP metadata. Images were not viewed, sounds were not listened to, and code was not disassembled for this comparison.

## Differences found

| | Mac 1.2.1 | iOS 1.3.0 |
|---|---|---|
| Unity | 2018.4.7f1 | 2020.3.12f1 |
| IL2CPP metadata version | 24 | 27 |
| Code | x86-64 | ARM64 |
| Data files | 584, 610 MB | 306, 887 MB |
| Level definition files | 489 | 218, all also on Mac |
| Text strings in code | 9,811 | 8,963 (8,213 shared) |
| Code names | 51,268 | 49,992 (45,116 shared) |
| Texture names | 738 | 543 (526 shared) |
| Meshes | 790 | 790, same names and index counts |
| Audio clips | 181 | 181, same names |
| Video clips | none found | 9 in `sharedassets0.assets` |

- **Save slots (iOS only).** Code names and menu objects for New, Continue, Load, Select and Delete Save, plus `SaveManager` and cloud sync per save. Seen in names only.
- **Startup logo video (iOS only).** Nine clips of 184 frames, named by aspect ratio and size (1440 to 5120 wide). The animated Apple Arcade logo, shown at startup. The Mac version shows the logo as a still image instead.
- **Textures.** 201 of the 526 shared names have the same size and format. iOS mostly uses PVRTC and similar mobile formats. The level screenshots sampled are 512x512 on Mac and 256x256 on iOS.
- **Audio.** 164 of 181 clips have the same length to 0.1 s. The six others looked at differ by 0.1 s; the remaining 11 were not looked at.
- **Networking code.** Many `NetworkLobbyManager` / `OnLobby...` names exist only on Mac. They look like Unity's old networking library, not a removed game feature; not confirmed.
- **Bundles.** `common/post_processing` was found only on Mac and `asset_manager_test_bundle` only on iOS.
- **Both** have 17 language files. Their contents were not compared.

## The 218 shared levels

Every shared level file differs in some way, at least partly because the engine versions store data differently. Comparing only the largest object in each file, assumed to be the board:

- 180 are byte-identical
- 15 differ by 24 bytes or fewer
- **23 have a different size**, so they may have been changed for 1.3.0. Not investigated.

The smaller objects, which include the entity definitions, were not compared properly, so "identical" here does not prove a level plays the same.

## The 271 Mac-only levels

These look like development leftovers. The headings below group filenames and can differ from the game modes stored in the level data.

- Many are named as tests, templates, bug examples, experiments or "wip".
- The later iOS version contains none of them.
- Their names point to themes the game already has.
- Apple Arcade games do not sell DLC. Some could still have been meant for a free update; nothing found says so.

Roughly 100 have proper titles ("The Old Switcheroo", "ChuChu Frogger", "Boomerang") and may be cut or replaced puzzles. The four numbered `c07` to `c09` match the naming of shipped levels most closely.

At least 251 of the 271 are named in the Mac's `metagamedata` bundle, normally as their own level-information entry. None are selected by normal Story or multiplayer. See [Cut levels](cut-levels.md) for actual mode counts, test results and repairs.

Groups below were assigned by name pattern, so some levels may be in the wrong one.

<details><summary>Experiments (98)</summary>

- `ja_experiment_0001`
- `ja_experiment_0002`
- `ja_experiment_0003`
- `ja_experiment_0004`
- `ja_experiment_0005`
- `ja_experiment_0006`
- `ja_experiment_0007`
- `ja_experiment_0008`
- `ja_experiment_0009`
- `ja_experiment_0009b`
- `ja_experiment_0010`
- `ja_experiment_0011`
- `ja_experiment_0012`
- `ja_experiment_0013`
- `ja_experiment_0014`
- `ja_experiment_0015`
- `ja_experiment_0016`
- `ja_experiment_0016b`
- `ja_experiment_0017`
- `ja_experiment_0018`
- `ja_experiment_0019`
- `ja_experiment_0020`
- `ja_experiment_0021`
- `ja_experiment_0022`
- `ja_experiment_0023`
- `ja_experiment_0024`
- `ja_experiment_0025`
- `ja_experiment_0026`
- `ja_experiment_0027`
- `ja_experiment_0028`
- `ja_experiment_0029`
- `ja_experiment_0030`
- `ja_experiment_0031`
- `ja_experiment_0032`
- `ja_experiment_0033`
- `ja_experiment_0034`
- `ja_experiment_0035`
- `ja_experiment_0036`
- `ja_experiment_0037`
- `ja_experiment_0038`
- `ja_experiment_0039`
- `ja_experiment_0040`
- `ja_experiment_0041`
- `ja_experiment_0042`
- `ja_experiment_0043`
- `ja_experiment_0044`
- `ja_experiment_0045`
- `ja_experiment_0046`
- `ja_experiment_0047`
- `ja_experiment_0048`
- `ja_experiment_0049`
- `ja_experiment_0050`
- `ja_experiment_0051`
- `ja_experiment_0052`
- `ja_experiment_0053`
- `ja_experiment_0054`
- `ja_experiment_0055`
- `ja_experiment_0056`
- `ja_experiment_0057`
- `ja_experiment_0058`
- `ja_experiment_0059`
- `ja_experiment_0060`
- `ja_experiment_0061`
- `ja_experiment_0062`
- `ja_experiment_0063`
- `ja_experiment_0064`
- `ja_experiment_0065`
- `ja_experiment_0066`
- `ja_experiment_0067`
- `ja_experiment_0068`
- `ja_experiment_0069`
- `ja_experiment_0070`
- `ja_experiment_0071`
- `ja_experiment_0072`
- `ja_experiment_0073`
- `ja_experiment_0074`
- `ja_experiment_0075`
- `ja_experiment_0076`
- `ja_experiment_0077`
- `ja_experiment_0078`
- `ja_experiment_0079`
- `ja_experiment_0080`
- `ja_experiment_0081`
- `ja_experiment_0082`
- `ja_experiment_0083`
- `ja_experiment_0084`
- `ja_experiment_0085`
- `ja_experiment_0086`
- `ja_experiment_0087`
- `ja_experiment_0088`
- `ja_experiment_0089`
- `ja_experiment_0090`
- `ja_experiment_0091`
- `ja_experiment_0092`
- `ja_experiment_0093`
- `ja_experiment_0094`
- `ja_experiment_0095`
- `ja_experiment_0096`

</details>

<details><summary>Numbered levels (55)</summary>

- `level01_challenge_plane_12x12_near_miss`
- `level01_plane_12x9_challenge_04`
- `level01_plane_8x6_challenge_03`
- `level02_leveldefinition`
- `level02_plane_12x12_one_step_ahead_fix`
- `level03_leveldefinition`
- `level04_leveldefinition`
- `level05_challenge_plane_12x12_flank`
- `level05_leveldefinition`
- `level05_plane12x12_off_the_wall_fix`
- `level05_plane_12x12_another_flank`
- `level06_leveldefinition`
- `level07_leveldefinition`
- `level08_leveldefinition`
- `level09_leveldefinition`
- `level10_leveldefinition`
- `level11_leveldefinition`
- `level12_leveldefinition`
- `level13_leveldefinition`
- `level14_leveldefinition`
- `level16_leveldefinition`
- `level16_sphere_8x8_pole_to_pole`
- `level17_leveldefinition`
- `level17_sphere_8x8_shuttlebus`
- `level18_leveldefinition`
- `level19_leveldefinition`
- `level20_leveldefinition`
- `level21_leveldefinition`
- `level22_leveldefinition`
- `level24_leveldefinition`
- `level25_leveldefinition`
- `level26_cube_8x8_the_return_journey`
- `level26_leveldefinition`
- `level28_leveldefinition`
- `level30_cube_8x8_boomerang`
- `level30_leveldefinition`
- `level35_plane_12x12_the_mind_toggles`
- `level38_plane_12x9_a_solitary_retreat`
- `level41_challenge_plane_12x9_chuchu_frogger`
- `level41_plane8x6_the_second_state`
- `level46_plane8x6_all_around_town`
- `level49_plane8x6_sync_to_survive`
- `level56_cube_8x8_greedy_keys`
- `level57_plane_12x9_diversion`
- `level58_plane_12x9_toggleintro`
- `level60_plane_12x9_kaput_degrade_original`
- `level61_plane_12x9_constellation_two`
- `level62_sphere_8x8_westward`
- `level63_plane_12x9_constellation_two`
- `level71_sphere_8x8_the_old_switcheroo`
- `level72_plane_12x9_the_crossroads`
- `level74_plane_8x6_the_happy_toggler`
- `level76_plane_12x9_the_silo_revisited`
- `level77_sphere_8x8_chuchu_train`
- `level78_sphere_8x8_toggle_right`

</details>

<details><summary>Tests, templates, bug examples, wip (51)</summary>

- `american_football_test_leveldefinition`
- `arcade_plane_test_leveldefinition`
- `arcade_test_sphere_8x8x8_leveldefinition`
- `atkinsonxx_kapukapu_arrow_resolution_test`
- `cake_test_leveldefinition`
- `cake_test_sphere_8x8x8_leveldefinition`
- `challenge_template_100_mice`
- `challenge_template_get_mice_30`
- `challenge_template_lunchtime`
- `challenge_template_run_away`
- `character_testing_leveldefinition`
- `cheese_sphere_art_test_8x8x8`
- `cheese_test_12x9_leveldefinition`
- `cheese_test_leveldefinition`
- `heighttest`
- `lavelle_template_plane_12x9_classic`
- `lavelle_template_plane_8x6`
- `lavellebugcylinderexample`
- `lavellebugexampleplane`
- `lavellebugspherelow`
- `level06_challenge_plane_12x12_wip`
- `level100_plane_8x6_wip`
- `level50_challenge_cube_8x8_wip`
- `level50_cylinder_8x16_wip`
- `level57_challenge_plane_12x9_wip`
- `level59_plane_12x9_wip`
- `level65_plane_8x6_wip`
- `level92_plane_12x12_wip`
- `level96_plane_12x9_wip_extended`
- `level97_plane_12x9_wip`
- `mechanicstest01`
- `moon_test_plane_leveldefinition`
- `moon_test_sphere_leveldefinition`
- `multiplayer03_sphere_8x8x8_wip`
- `multiplayer04_sphere_8x8x8_wip`
- `soccer_test`
- `soccerball_test_leveldefinition`
- `spacestation_evil_test_leveldefinition`
- `spacestation_test_outerring_32x6_leveldefinition`
- `spacestation_test_ring_leveldefinition`
- `spheremultiplayertest`
- `template_12x12_fixes`
- `tennis_test_sphere_leveldefinition`
- `testbridgesdefinition`
- `testspringboarddefinition`
- `testteleportdefinition`
- `twy02_sphere8x8x8_early_test`
- `twy12_plane12x9_switch_test`
- `twy13_plane12x9_test`
- `vr_art_test`
- `vr_plane_12x9_art_test`

</details>

<details><summary>Named after people, probably designers (32)</summary>

- `atkinson02_see_saw_circuit`
- `atkinson04_swap_switch`
- `atkinson05_going_it_alone`
- `atkinson08_sandcastlealt`
- `atkinson09_sandcastleeasy`
- `atkinson19_lockpicking`
- `atkinson20_lockpick_challenge`
- `atkinson38_channel_challenge`
- `lavelle02_plane8x6_intro_easy_leveldefinition`
- `lavelle05_plane8x6_kapu_med_leveldefinition`
- `lavelle10_cube_8x8_paddock`
- `lavelle11_plane8x6_followtheleader`
- `lavelle14_plane_12x9_up_n_left`
- `lavelle15_plane_12x9_up_n_left_strikes_back`
- `lavelle21_plane_12x9_classicremastered_2`
- `lavelle25_sphere_8x8_art_2019`
- `lavelle26_challenge_plane_8x6_basic`
- `lavelle27_plane_8x6_challenge_simple`
- `lavelle_29_arteasyshowcase`
- `lavelleboss1_plane_12x9`
- `twy00_plane12x12_mechanics`
- `twy01_plane12x12_first_level`
- `twy03_plane12x12_original_level`
- `twy04_sphere8x8x8_ftue`
- `twy05_sphere5x5x5_littleplanet_easy`
- `twy07_cube_8x8x8_youscratchmyback_easy`
- `twy08_cube8x8x8_switch_easy`
- `twy09_sphere16x16x16_metropolis_easy`
- `twy15_plane_12x9_key2`
- `twy17_plane8x6_teleport_exploration`
- `twy20_plane12x9_teleport_exploration4`
- `twy24_melonfourcheese_old`

</details>

<details><summary>Other (19)</summary>

- `apple_leveldefinition`
- `beach_plane8x6_bridge_hard_leveldefinition`
- `beach_sphere16x16x16_metropolis_easy`
- `cupcakeleveldefinition`
- `leve0l1_leveldefinition`
- `mars_artshowcase_sphere_8x8x8leveldefinition`
- `mars_sphere_8_leveldefinition`
- `orange_8x8_leveldefinition`
- `orange_8x8x8_artshowcase_leveldefinition`
- `spacestation_cylinder_leveldefinition`
- `spacestation_cylinder_milestone`
- `spacestation_dome_leveldefinition`
- `spacestation_solarpanels_leveldefinition`
- `underwater_leveldefinition`
- `underwater_plane_leveldefinition`
- `watermelon_8x8_corners`
- `watermelon_split_10x10`
- `watermelon_split_12x12`
- `watermelon_split_8x8`

</details>

<details><summary>Multiplayer (12)</summary>

- `lavelle26_plane_12x9_classicmultiplayer`
- `multiplayer01_cube_8x8x8`
- `multiplayer02_cube_8x8x8`
- `multiplayer05_cube_8x8x8_cells`
- `multiplayer05_cube_8x8x8_double_back`
- `multiplayer05_plane_12x12`
- `multiplayer06_cube_8x8x8`
- `multiplayer07_plane_12x12_the_drop`
- `multiplayer09_cylinder_8x16_slow_revolution`
- `multiplayer10_cube_8x8x8_around_the_world`
- `multiplayer11_plane_12x12_bouncy_bouncy`
- `multiplayerbattleleveldefinition`

</details>

<details><summary>Numbered like shipped levels (4)</summary>

- `c07_level83_sphere_8x8_open_sesame`
- `c08_03_level62_sphere_8x8_silo`
- `c08_level53_plane_12x9_twisty_chus`
- `c09_level80_plane_8x6_switch_mix`

</details>

