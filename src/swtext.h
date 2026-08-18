//
// Copyright(C) 1984-2000 David L. Clark
// Copyright(C) 2001-2005 Simon Howard
//
// You can redistribute and/or modify this program under the terms of the
// GNU General Public License version 2 as published by the Free Software
// Foundation, or any later version. This program is distributed WITHOUT
// ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
// FITNESS FOR A PARTICULAR PURPOSE.
//
// Modified 2026-08 for the Casio Loopy port (loopy-sopwith):
// declares swputs_scaled(), enlarged text for the sticker printer.
//

#ifndef __SWMISC_H__
#define __SWMISC_H__

#include "sw.h"

extern void swputc(int c);
extern void swputs(const char *sp);
extern void swgets(char *s, int max);
extern void swcolor(int a);
extern void swposcur(int a, int b);
extern void GetCursorPosition(int *x, int *y);
extern void swflush(void);
size_t UTF8_Strlen(const char *p);

// Enlarged ASCII text for the sticker printer: each font pixel becomes a
// scale x scale block. x = left pixel column, ytop = top-based pixel row.
// Uses the current swcolor().
void swputs_scaled(int x, int ytop, const char *s, int scale);

#endif
