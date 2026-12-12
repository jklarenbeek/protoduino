#ifndef __VT_NCURSES_H__
#define __VT_NCURSES_H__

#include <stdint.h>
#include <protoduino.h>
#include <sys/process.h>
#include <sys/ipc.h>
#include "vt_window.h"

#ifdef __cplusplus
extern "C" {
#endif

// The global VT input event type
#define EVENT_VT_KEY  0x30

typedef struct {
    rune16_t key;
    uint8_t  modifiers;
} vt_key_event_t;

#if PROCESS_CONF_PIPELINES > 0
// Multi-instance ncurses process struct
PROCESS_EXTERN(vtncurses_process);
#else
#error "PROCESS_CONF_PIPELINES must be > 0 for native ncurses I/O!"
#endif

// The concrete type needed for pointers
typedef struct {
    struct process base;
    ipc_pool_t     *msg_pool;
    struct process *app_dest;  
    vt_window_t    *screen;    
    char           esc_buf[16]; // VT_ESCAPE_BUFLEN = 16
    uint8_t        esc_idx;
} vtncurses_process_t;

// The current active terminal for mcurses macros
extern vtncurses_process_t *vt_current_term;
extern vt_window_t *stdscr;
extern int16_t mcurses_cury;
extern int16_t mcurses_curx;

// Core init and lifecycle
vtncurses_process_t* vt_ncurses_newterm(
    vt_window_t *win, 
    int16_t w, int16_t h, vt_cell_t *buffer,
    ipc_pipe_t *pipein, ipc_pipe_t *pipeout,
    struct process *app_dest,
    ipc_pool_t *msg_pool);

void         vt_ncurses_set_term(vtncurses_process_t *term);
void         vt_ncurses_endterm(vtncurses_process_t *term);

// Global Window / Cursor Manipulation
void         vt_ncurses_move(uint_fast8_t y, uint_fast8_t x);
void         vt_ncurses_attrset(uint_fast16_t attributes);
void         vt_ncurses_curs_set(uint_fast8_t visibility);
void         vt_ncurses_setscrreg(uint_fast8_t top, uint_fast8_t bot);
void         vt_ncurses_scroll(void);

// Screen Drawing Primitives
void         vt_ncurses_clear(void);
void         vt_ncurses_clrtobot(void);
void         vt_ncurses_clrtoeol(void);
void         vt_ncurses_deleteln(void);
void         vt_ncurses_insertln(void);

// Text Drawing Primitives
void         vt_ncurses_addch(uint_fast8_t c);
void         vt_ncurses_addstr(const char *str);
void         vt_ncurses_addstr_P(const char *str);
void         vt_ncurses_delch(void);
void         vt_ncurses_insch(uint_fast8_t c);

// Input Primitives
void         vt_ncurses_getnstr(char *str, uint_fast8_t maxlen);
uint_fast8_t vt_ncurses_getch(void);
void         vt_ncurses_nodelay(uint_fast8_t mode);
void         vt_ncurses_halfdelay(uint_fast8_t tenths);

// Flush Engine
void         vt_ncurses_refresh(void);

// mcurses macros mappings
#define erase()                 vt_ncurses_clear()
#define mvaddch(y,x,c)          (vt_ncurses_move((y),(x)), vt_ncurses_addch((c)))
#define mvaddstr(y,x,s)         (vt_ncurses_move((y),(x)), vt_ncurses_addstr((s)))
#define mvaddstr_P(y,x,s)       (vt_ncurses_move((y),(x)), vt_ncurses_addstr_P((s)))

#define mvinsch(y,x,c)          (vt_ncurses_move((y),(x)), vt_ncurses_insch((c)))
#define mvdelch(y,x)            (vt_ncurses_move((y),(x)), vt_ncurses_delch())
#define mvgetnstr(y,x,s,n)      (vt_ncurses_move((y),(x)), vt_ncurses_getnstr(s, n))
#define getyx(y,x)              ((y) = mcurses_cury, (x) = mcurses_curx)

#ifdef __cplusplus
}
#endif

#endif /* __VT_NCURSES_H__ */
