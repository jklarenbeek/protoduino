#include "vt_ncurses.h"
#include "vterm.h"
#include "vtout.h"
#include "utf8.h"
#include <stdio.h>

// Current active terminal
vtncurses_process_t *vt_current_term = NULL;
vt_window_t *stdscr = NULL;
int16_t mcurses_cury = 0;
int16_t mcurses_curx = 0;

PROCESS_DEFINE(vtncurses_process, "vtncur", 1,
    ipc_pool_t     *msg_pool;
    struct process *app_dest;  
    vt_window_t    *screen;    
    char           esc_buf[16]; 
    uint8_t        esc_idx;
);

// We pool 4 instances of ncurses to support ATmega2560's 4 hardware UARTs
PROCESS_POOL(vtncurses_process, vtncurses_pool, 4);

PROCESS_THREAD(vtncurses_process, ev, data) {
    vtncurses_process_t *self = PROCESS_SELF(vtncurses_process);
    PROCESS_BEGIN();

    self->esc_idx = 0;

    while (1) {
        PROCESS_WAIT_EVENT_UNTIL(ev == PROCESS_EVENT_POLL || ev == PROCESS_EVENT_INIT);

        if (ev == PROCESS_EVENT_POLL) {
            uint8_t ch;
            size_t n;
            
            while (PROCESS_PIPE_AVAILABLE()) {
                PROCESS_PIPE_READ(&ch, 1, &n);
                if (n == 0) break;
                
                if (self->esc_idx == 0 && ch == 0x1B) {
                    self->esc_buf[self->esc_idx++] = ch;
                    continue;
                }
                
                if (self->esc_idx > 0) {
                    int8_t status = vt_esc_add16(self->esc_buf, &self->esc_idx, ch);
                    if (status != ERR_YIELDING) {
                        rune16_t key = vt_esc_match16(self->esc_buf, self->esc_idx);
                        self->esc_idx = 0; 
                        
                        if (key != UTF8_DECODE_ERROR && self->msg_pool && self->app_dest) {
                            ipc_msg_t *msg = ipc_msg_alloc_from_pool(self->msg_pool);
                            if (msg) {
                                vt_key_event_t *ke = (vt_key_event_t*)msg->argv;
                                ke->key = key;
                                ke->modifiers = 0;
                                ipc_msg_init(msg, EVENT_VT_KEY, 1, (void**)ke);
                                process_post(self->app_dest, EVENT_VT_KEY, msg);
                            }
                        }
                    }
                } else {
                    if (self->msg_pool && self->app_dest) {
                        ipc_msg_t *msg = ipc_msg_alloc_from_pool(self->msg_pool);
                        if (msg) {
                            vt_key_event_t *ke = (vt_key_event_t*)msg->argv;
                            ke->key = ch;
                            ke->modifiers = 0;
                            ipc_msg_init(msg, EVENT_VT_KEY, 1, (void**)ke);
                            process_post(self->app_dest, EVENT_VT_KEY, msg);
                        }
                    }
                }
            } // while available
        } // if poll
    } // while (1)

    PROCESS_END();
}

vtncurses_process_t* vt_ncurses_newterm(
    vt_window_t *win, 
    int16_t w, int16_t h, vt_cell_t *buffer,
    ipc_pipe_t *pipein, ipc_pipe_t *pipeout,
    struct process *app_dest,
    ipc_pool_t *msg_pool) 
{
    vtncurses_process_t *term = vtncurses_pool_alloc();
    if (!term) return NULL;
    
    struct process *p = process_new(&process_type_vtncurses_process, term);
    if (!p) return NULL;
    
    term->app_dest = app_dest;
    term->msg_pool = msg_pool;
    term->screen   = win;
    
    // Set up the window buffer
    vt_win_init(win, w, h, buffer);
    
    // Bind the process pipes natively
    PROCESS_CURRENT() = p; 
    PROCESS_SET_PIPEIN(pipein);
    PROCESS_SET_PIPEOUT(pipeout);
    PROCESS_CURRENT() = NULL; 

    return term;
}

void vt_ncurses_set_term(vtncurses_process_t *term) {
    vt_current_term = term;
    if (term) {
        stdscr = term->screen;
        mcurses_curx = stdscr->curx;
        mcurses_cury = stdscr->cury;
    } else {
        stdscr = NULL;
    }
}

void vt_ncurses_endterm(vtncurses_process_t *term) {
    if (term) {
        process_destroy(&term->base);
        if (vt_current_term == term) {
            vt_ncurses_set_term(NULL);
        }
    }
}

void vt_ncurses_move(uint_fast8_t y, uint_fast8_t x) {
    if (stdscr) {
        vt_win_move(stdscr, y, x);
        mcurses_curx = stdscr->curx;
        mcurses_cury = stdscr->cury;
    }
}

void vt_ncurses_attrset(uint_fast16_t attributes) {
    if (stdscr) vt_win_attrset(stdscr, attributes);
}

void vt_ncurses_curs_set(uint_fast8_t visibility) {
    // Usually implemented at refresh using ANSI cursor modes
}

void vt_ncurses_setscrreg(uint_fast8_t top, uint_fast8_t bot) {
    if (stdscr) vt_win_setscrreg(stdscr, top, bot);
}

void vt_ncurses_scroll(void) {
    if (stdscr) vt_win_scroll(stdscr);
}

void vt_ncurses_clear(void) {
    if (stdscr) vt_win_clear(stdscr);
    mcurses_curx = 0;
    mcurses_cury = 0;
}

void vt_ncurses_clrtobot(void) {
    if (stdscr) vt_win_clrtobot(stdscr);
}

void vt_ncurses_clrtoeol(void) {
    if (stdscr) vt_win_clrtoeol(stdscr);
}

void vt_ncurses_deleteln(void) {
    if (stdscr) vt_win_deleteln(stdscr);
}

void vt_ncurses_insertln(void) {
    if (stdscr) vt_win_insertln(stdscr);
}

void vt_ncurses_addch(uint_fast8_t c) {
    if (stdscr) {
        vt_win_addch(stdscr, c);
        mcurses_curx = stdscr->curx;
        mcurses_cury = stdscr->cury;
    }
}

void vt_ncurses_addstr(const char *str) {
    if (stdscr) {
        vt_win_addstr(stdscr, str);
        mcurses_curx = stdscr->curx;
        mcurses_cury = stdscr->cury;
    }
}

void vt_ncurses_addstr_P(const char *str) {
    if (stdscr) {
        vt_win_addstr_P(stdscr, str);
        mcurses_curx = stdscr->curx;
        mcurses_cury = stdscr->cury;
    }
}

void vt_ncurses_delch(void) {
    if (stdscr) vt_win_delch(stdscr);
}

void vt_ncurses_insch(uint_fast8_t c) {
    if (stdscr) vt_win_insch(stdscr, c);
}

void vt_ncurses_getnstr(char *str, uint_fast8_t maxlen) { }
uint_fast8_t vt_ncurses_getch(void) { return 0; }
void vt_ncurses_nodelay(uint_fast8_t mode) {}
void vt_ncurses_halfdelay(uint_fast8_t tenths) {}

void vt_ncurses_refresh(void) {
    if (!vt_current_term || !stdscr || !vt_current_term->base.has_pipeout) return;
    
    // Position cursor at Top Left (1,1)
    PROCESS_CURRENT() = &vt_current_term->base;
    PROCESS_PIPE_WRITE_ATOMIC((const uint8_t*)"\x1B[H", 3);
    
    vt_attr_t last_attr = 0xFFFF; // invalid attr to force first update
    
    for (int16_t y = 0; y < stdscr->height; y++) {
        for (int16_t x = 0; x < stdscr->width; x++) {
            vt_cell_t *c = &stdscr->buffer[y * stdscr->width + x];
            
            if (c->attr != last_attr) {
                char sgr[16];
                int len = snprintf(sgr, sizeof(sgr), "\x1B[0;3%d;4%dm", vt_attr_fg(c->attr), vt_attr_bg(c->attr));
                PROCESS_PIPE_WRITE_ATOMIC((const uint8_t*)sgr, len);
                last_attr = c->attr;
            }
            
            uint8_t buf[4];
            uint8_t bytes = utf8_fromrune16((char*)buf, c->rune);
            PROCESS_PIPE_WRITE_ATOMIC(buf, bytes);
        }
        
        if (y < stdscr->height - 1) {
            PROCESS_PIPE_WRITE_ATOMIC((const uint8_t*)"\r\n", 2);
        }
    }
    
    // Position physical cursor to logical cursor
    char cup[16];
    int cup_len = snprintf(cup, sizeof(cup), "\x1B[%d;%dH", stdscr->cury + 1, stdscr->curx + 1);
    PROCESS_PIPE_WRITE_ATOMIC((const uint8_t*)cup, cup_len);
    
    PROCESS_CURRENT() = NULL;
}
