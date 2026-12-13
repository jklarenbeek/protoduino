#ifndef PROTODUINO_TUI_BOX_H
#define PROTODUINO_TUI_BOX_H

#include <stdint.h>

/* =========================================================================
 * Box-drawing character sets (Unicode code-points), selected by border style
 * =========================================================================
 * Rows are indexed by (tui_border_style_t - 1): SINGLE, DOUBLE, ROUND.
 * Columns: UL, UR, LL, LR, HLINE, VLINE.  These mirror the table in
 * mcurses.c so the two border paths render identically. */
#define _TBOX_UL 0
#define _TBOX_UR 1
#define _TBOX_LL 2
#define _TBOX_LR 3
#define _TBOX_HL 4
#define _TBOX_VL 5

static const uint16_t _tui_box_chars[3][6] = {
    /* SINGLE: UL      UR      LL      LR      HLINE   VLINE  */
    { 0x250Cu, 0x2510u, 0x2514u, 0x2518u, 0x2500u, 0x2502u },
    /* DOUBLE: */
    { 0x2554u, 0x2557u, 0x255Au, 0x255Du, 0x2550u, 0x2551u },
    /* ROUND:  */
    { 0x256Du, 0x256Eu, 0x2570u, 0x256Fu, 0x2500u, 0x2502u },
};
#endif
