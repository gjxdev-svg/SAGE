#pragma once

// The level written to Assets/Levels/level1.txt on first run. Edit that file while the game runs to see it reload.
inline const char* kDefaultLevelText = R"LEVEL(; Platformer level. Edit and save this file while the game runs: it reloads live.
; . empty   # ground   b brick   P player   o coin   ^ spike   c crate   F flag
#......................................#
#......................................#
#......................................#
#......................................#
#......................................#
#...................................F..#
#................................bbbbb.#
#..........................o.o.........#
#.........................bbbbb........#
#..................o...................#
#.................bbb..................#
#..P...o.o..c...^^.....o.....o...o.....#
######################...###############
######################...###############
)LEVEL";