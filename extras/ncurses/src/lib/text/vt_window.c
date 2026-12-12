#include "vt_window.h"
#include "utf8_iter.h"
#include <string.h>

#ifdef __AVR__
#include <avr/pgmspace.h>
#endif

// Private helper
static inline vt_cell_t* get_cell(vt_window_t *win, int16_t y, int16_t x) {
    if (x < 0 || x >= win->width || y < 0 || y >= win->height) return NULL;
    return &win->buffer[y * win->width + x];
}

void vt_win_init(vt_window_t *win, int16_t w, int16_t h, vt_cell_t *buffer) {
    win->width = w;
    win->height = h;
    win->buffer = buffer;
    win->curx = 0;
    win->cury = 0;
    win->scrreg_top = 0;
    win->scrreg_bot = h - 1;
    win->current_attr = vt_attr_pack(VT_COLOR_DEFAULT, VT_COLOR_DEFAULT, 0);
    vt_win_clear(win);
}

void vt_win_clear(vt_window_t *win) {
    for (int16_t i = 0; i < win->width * win->height; i++) {
        win->buffer[i].rune = ' ';
        win->buffer[i].attr = win->current_attr;
    }
    win->curx = 0;
    win->cury = 0;
}

void vt_win_clrtobot(vt_window_t *win) {
    vt_win_clrtoeol(win);
    for (int16_t y = win->cury + 1; y < win->height; y++) {
        for (int16_t x = 0; x < win->width; x++) {
            vt_cell_t *c = get_cell(win, y, x);
            if (c) {
                c->rune = ' ';
                c->attr = win->current_attr;
            }
        }
    }
}

void vt_win_clrtoeol(vt_window_t *win) {
    for (int16_t x = win->curx; x < win->width; x++) {
        vt_cell_t *c = get_cell(win, win->cury, x);
        if (c) {
            c->rune = ' ';
            c->attr = win->current_attr;
        }
    }
}

void vt_win_setscrreg(vt_window_t *win, int16_t top, int16_t bot) {
    if (top < 0) top = 0;
    if (bot >= win->height) bot = win->height - 1;
    if (top <= bot) {
        win->scrreg_top = top;
        win->scrreg_bot = bot;
    }
}

void vt_win_scroll(vt_window_t *win) {
    int16_t lines = win->scrreg_bot - win->scrreg_top;
    if (lines > 0) {
        memmove(&win->buffer[win->scrreg_top * win->width],
                &win->buffer[(win->scrreg_top + 1) * win->width],
                lines * win->width * sizeof(vt_cell_t));
    }
    // Clear bottom line
    for (int16_t x = 0; x < win->width; x++) {
        vt_cell_t *c = get_cell(win, win->scrreg_bot, x);
        if (c) {
            c->rune = ' ';
            c->attr = win->current_attr;
        }
    }
}

void vt_win_move(vt_window_t *win, int16_t y, int16_t x) {
    if (x < 0) x = 0;
    if (x >= win->width) x = win->width - 1;
    if (y < 0) y = 0;
    if (y >= win->height) y = win->height - 1;
    win->curx = x;
    win->cury = y;
}

void vt_win_attrset(vt_window_t *win, vt_attr_t attr) {
    win->current_attr = attr;
}

void vt_win_addch(vt_window_t *win, rune16_t r) {
    if (r == '\n') {
        vt_win_clrtoeol(win);
        win->curx = 0;
        if (win->cury == win->scrreg_bot) {
            vt_win_scroll(win);
        } else if (win->cury < win->height - 1) {
            win->cury++;
        }
        return;
    } else if (r == '\r') {
        win->curx = 0;
        return;
    } else if (r == '\b' || r == 0x7F) {
        if (win->curx > 0) win->curx--;
        return;
    }
    
    vt_cell_t *c = get_cell(win, win->cury, win->curx);
    if (c) {
        c->rune = r;
        c->attr = win->current_attr;
    }
    
    win->curx++;
    if (win->curx >= win->width) {
        win->curx = 0;
        if (win->cury == win->scrreg_bot) {
            vt_win_scroll(win);
        } else if (win->cury < win->height - 1) {
            win->cury++;
        }
    }
}

void vt_win_addstr(vt_window_t *win, const char *str) {
    utf8_cursor_t cur;
    utf8_cursor_init(&cur, str);
    rune16_t r;
    while (utf8_cursor_next(&cur, &r)) {
        vt_win_addch(win, r);
    }
}

void vt_win_addstr_P(vt_window_t *win, const char *str_P) {
#ifdef __AVR__
    utf8_cursor_t cur;
    utf8_cursor_initP(&cur, str_P);
    rune16_t r;
    // On AVR we should use utf8_cursor_next_P, but it's not implemented natively yet?
    // Wait, let me check if I should use pgm_read_byte manually.
    // Yes, utf8.c doesn't have a robust PROGMEM decoder. Let's do it byte-by-byte for now if possible,
    // actually, let's just buffer it to RAM string and print. No, memory constrained.
    // Since str_P is just utf-8 in flash:
    const char *p = str_P;
    char c = pgm_read_byte(p++);
    char buf[5] = {0};
    uint8_t i = 0;
    while(c != '\0') {
        buf[i++] = c;
        if (utf8_valid(buf)) { // actually we can use utf8_torune16
            // we have a complete sequence
            rune16_t ru;
            utf8_torune16(&ru, buf);
            vt_win_addch(win, ru);
            i = 0;
            memset(buf, 0, sizeof(buf));
        } else if (i == 4) {
            // Error!
            i = 0; 
            memset(buf, 0, sizeof(buf));
        }
        c = pgm_read_byte(p++);
    }
#else
    vt_win_addstr(win, str_P);
#endif
}

void vt_win_delch(vt_window_t *win) {
    for (int16_t x = win->curx; x < win->width - 1; x++) {
        vt_cell_t *c1 = get_cell(win, win->cury, x);
        vt_cell_t *c2 = get_cell(win, win->cury, x+1);
        if (c1 && c2) *c1 = *c2;
    }
    vt_cell_t *last = get_cell(win, win->cury, win->width - 1);
    if (last) {
        last->rune = ' ';
        last->attr = win->current_attr;
    }
}

void vt_win_insch(vt_window_t *win, rune16_t c) {
    for (int16_t x = win->width - 1; x > win->curx; x--) {
        vt_cell_t *c1 = get_cell(win, win->cury, x);
        vt_cell_t *c2 = get_cell(win, win->cury, x-1);
        if (c1 && c2) *c1 = *c2;
    }
    vt_cell_t *first = get_cell(win, win->cury, win->curx);
    if (first) {
        first->rune = c;
        first->attr = win->current_attr;
    }
}

void vt_win_deleteln(vt_window_t *win) {
    if (win->cury >= win->scrreg_top && win->cury <= win->scrreg_bot) {
        int16_t lines = win->scrreg_bot - win->cury;
        if (lines > 0) {
            memmove(&win->buffer[win->cury * win->width],
                    &win->buffer[(win->cury + 1) * win->width],
                    lines * win->width * sizeof(vt_cell_t));
        }
        for (int16_t x = 0; x < win->width; x++) {
            vt_cell_t *c = get_cell(win, win->scrreg_bot, x);
            if (c) {
                c->rune = ' ';
                c->attr = win->current_attr;
            }
        }
    }
}

void vt_win_insertln(vt_window_t *win) {
    if (win->cury >= win->scrreg_top && win->cury <= win->scrreg_bot) {
        int16_t lines = win->scrreg_bot - win->cury;
        if (lines > 0) {
            memmove(&win->buffer[(win->cury + 1) * win->width],
                    &win->buffer[win->cury * win->width],
                    lines * win->width * sizeof(vt_cell_t));
        }
        for (int16_t x = 0; x < win->width; x++) {
            vt_cell_t *c = get_cell(win, win->cury, x);
            if (c) {
                c->rune = ' ';
                c->attr = win->current_attr;
            }
        }
    }
}
