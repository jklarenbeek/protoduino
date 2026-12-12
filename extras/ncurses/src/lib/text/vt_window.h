#ifndef __VT_WINDOW_H__
#define __VT_WINDOW_H__

#include <stdint.h>
#include <protoduino.h>
#include "rune16.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Text attributes mapping */
#define VT_ATTR_BOLD       (1 << 8)
#define VT_ATTR_DIM        (1 << 9)
#define VT_ATTR_UNDERLINE  (1 << 10)
#define VT_ATTR_BLINK      (1 << 11)
#define VT_ATTR_REVERSE    (1 << 12)

#define VT_COLOR_BLACK   0
#define VT_COLOR_RED     1
#define VT_COLOR_GREEN   2
#define VT_COLOR_YELLOW  3
#define VT_COLOR_BLUE    4
#define VT_COLOR_MAGENTA 5
#define VT_COLOR_CYAN    6
#define VT_COLOR_WHITE   7
#define VT_COLOR_DEFAULT 9

typedef uint16_t vt_attr_t;

static inline vt_attr_t vt_attr_pack(uint8_t fg, uint8_t bg, uint16_t flags) {
    return (flags & 0xFF00) | ((bg & 0x0F) << 4) | (fg & 0x0F);
}

static inline uint8_t vt_attr_fg(vt_attr_t attr) { return attr & 0x0F; }
static inline uint8_t vt_attr_bg(vt_attr_t attr) { return (attr >> 4) & 0x0F; }

typedef struct {
    rune16_t  rune;
    vt_attr_t attr;
} vt_cell_t;

typedef struct {
    int16_t width;
    int16_t height;
    
    int16_t curx;
    int16_t cury;
    
    int16_t scrreg_top;
    int16_t scrreg_bot;
    
    vt_attr_t current_attr;
    
    vt_cell_t *buffer; 
} vt_window_t;

CC_EXTERN void vt_win_init(vt_window_t *win, int16_t w, int16_t h, vt_cell_t *buffer);
CC_EXTERN void vt_win_clear(vt_window_t *win);
CC_EXTERN void vt_win_clrtobot(vt_window_t *win);
CC_EXTERN void vt_win_clrtoeol(vt_window_t *win);

CC_EXTERN void vt_win_setscrreg(vt_window_t *win, int16_t top, int16_t bot);
CC_EXTERN void vt_win_scroll(vt_window_t *win);

CC_EXTERN void vt_win_move(vt_window_t *win, int16_t y, int16_t x);
CC_EXTERN void vt_win_attrset(vt_window_t *win, vt_attr_t attr);

CC_EXTERN void vt_win_addch(vt_window_t *win, rune16_t c);
CC_EXTERN void vt_win_addstr(vt_window_t *win, const char *str);
CC_EXTERN void vt_win_addstr_P(vt_window_t *win, const char *str_P);

CC_EXTERN void vt_win_delch(vt_window_t *win);
CC_EXTERN void vt_win_insch(vt_window_t *win, rune16_t c);

CC_EXTERN void vt_win_deleteln(vt_window_t *win);
CC_EXTERN void vt_win_insertln(vt_window_t *win);

#ifdef __cplusplus
}
#endif

#endif /* __VT_WINDOW_H__ */
