#ifndef PROTODUINO_TUI_MOUSE_H
#define PROTODUINO_TUI_MOUSE_H
#include "tui_layout.h"
#include "../text/ansi.h"
#include <sys/ipc.h>
#include <string.h>
#if ANSI_MAX_PARAMS < 3
#error "TUI mouse reports require at least three ANSI parameters"
#endif

/* Use the existing ANSI parser's on_csi callback. Leave other CSI input
 * to the key decoder. Coordinates returned here are zero based. */
typedef struct {
    uint8_t x, y, code;
    bool released;
} tui_mouse_t;

enum {
    TUI_MOUSE_BUTTON = 3, TUI_MOUSE_SHIFT = 4, TUI_MOUSE_ALT = 8,
    TUI_MOUSE_CTRL = 16, TUI_MOUSE_MOTION = 32, TUI_MOUSE_WHEEL = 64
};

static inline bool tui_mouse_decode(const ansi_csi_t *c, tui_mouse_t *m)
{
    if (!c || !m || c->private_marker != '<' || c->nparams != 3 ||
        c->nintermediate || (c->final != 'M' && c->final != 'm') ||
        c->params[0] < 0 || c->params[0] > 255 ||
        c->params[1] < 1 || c->params[1] > 255 ||
        c->params[2] < 1 || c->params[2] > 255) return false;
    m->code = (uint8_t)c->params[0];
    m->x = (uint8_t)(c->params[1] - 1);
    m->y = (uint8_t)(c->params[2] - 1);
    m->released = c->final == 'm';
    return true;
}

/* Return false without sending a partial escape sequence. Call between
 * frames. Disable the same tracking mode before giving up the terminal. */
static inline bool tui_mouse_reporting(ipc_pipe_t *tx, bool enable, bool drag)
{
    uint8_t seq[] = "\033[?1006h\033[?1000h";
    if (drag) seq[14] = '2';
    if (!enable) seq[7] = seq[15] = 'l';
    return ipc_pipe_write_exact(tx, seq, sizeof(seq) - 1);
}

static inline bool tui_mouse_target(const tui_element_t *e, uint8_t y)
{
    const uint8_t mask = TUI_FLAG_VISIBLE | TUI_FLAG_FOCUSABLE;
    return (e->flags & mask) == mask && y >= e->y && y - e->y < e->h;
}

/* Last visible, focusable box wins. Return an element index, not its ID. */
static inline uint8_t tui_hit_test(const tui_context_t *ctx, uint8_t x, uint8_t y)
{
    if (!ctx || x >= ctx->root_w || y >= ctx->root_h) return TUI_INDEX_NONE;
    for (uint8_t i = ctx->elem_count; i; --i) {
        const tui_element_t *e = &ctx->elements[i - 1];
        if (tui_mouse_target(e, y) && x >= e->x && x - e->x < e->w) return i - 1;
    }
    return TUI_INDEX_NONE;
}

/* Optional caller-owned fast lookup. Refresh one row per turn after a
 * layout change. Keep the table private until the last row is complete. */
static inline bool tui_hit_row(const tui_context_t *ctx, uint8_t y, uint8_t *row, size_t count)
{
    if (!ctx || !row || y >= ctx->root_h || count < ctx->root_w) return false;
    memset(row, TUI_INDEX_NONE, ctx->root_w);
    for (uint8_t i = 0; i < ctx->elem_count; ++i) {
        const tui_element_t *e = &ctx->elements[i];
        if (!tui_mouse_target(e, y) || e->x >= ctx->root_w) continue;
        uint8_t room = ctx->root_w - e->x;
        memset(row + e->x, i, e->w < room ? e->w : room);
    }
    return true;
}
#endif
