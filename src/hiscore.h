//
// Copyright(C) 2025 Simon Howard
//
// You can redistribute and/or modify this program under the terms of the
// GNU General Public License version 2 as published by the Free Software
// Foundation, or any later version. This program is distributed WITHOUT
// ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
// FITNESS FOR A PARTICULAR PURPOSE.
//
// Modified 2026-08 for the Casio Loopy port (loopy-sopwith):
// declares the SRAM-backed high score table reset.
//
//
// High score table
//

#ifndef __HISCORE_H__
#define __HISCORE_H__

#include "sw.h"

extern void DrawHighScoreTable(void);
extern void LoadHighScoreTable(void);
extern void SaveHighScoreTable(void);
extern bool NewHighScore(score_t *s);
extern void InitHighScores(void);

#ifdef CASIO_LOOPY
// Restore the built-in high score table and save.
extern void ResetHighScoreTable(void);

// Title-menu sticker print flow: choose a high score entry, preview the
// sticker, print it on the Loopy's seal printer.
extern void PrintHighScoreFlow(void);
#endif

#endif /* #ifndef __HISCORE_H__ */
