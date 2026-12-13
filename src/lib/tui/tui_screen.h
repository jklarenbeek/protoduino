/* Optional row-at-a-time TUI compositor. Storage belongs to the caller. */
#ifndef PROTODUINO_TUI_SCREEN_H
#define PROTODUINO_TUI_SCREEN_H

#include "tui_layout.h"

#if TUI_RENDER_MODE == TUI_RENDER_BUFFERED
#include "../text/mcurses.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Measured terminal profiles. The default retains the scalar renderer. */
#define TUI_WIDTH_SCALAR 0
#define TUI_WIDTH_KONSOLE 1
#define TUI_WIDTH_VTE 2
#ifndef TUI_SCREEN_WIDTH_PROFILE
#define TUI_SCREEN_WIDTH_PROFILE TUI_WIDTH_SCALAR
#endif
#if TUI_SCREEN_WIDTH_PROFILE < 0 || TUI_SCREEN_WIDTH_PROFILE > TUI_WIDTH_VTE
#error "Unsupported TUI_SCREEN_WIDTH_PROFILE"
#endif

/* Room for one UTF-8 scalar plus combining marks that fit. Increase
 * across the whole build for longer sequences. */
#ifndef TUI_SCREEN_GLYPH_BYTES
#define TUI_SCREEN_GLYPH_BYTES 4
#endif
#if TUI_SCREEN_GLYPH_BYTES < 4 || TUI_SCREEN_GLYPH_BYTES > UINT8_MAX
#error "A cell must fit a four-byte scalar and use an 8-bit byte count"
#endif

/* Reuse the scratch row between frames for exact layout comparisons.
 * Set to zero across the build to favor flash size over idle speed. */
#ifndef TUI_SCREEN_REUSE
#define TUI_SCREEN_REUSE 1
#endif

typedef struct {
    uint16_t attr;
    char utf8[TUI_SCREEN_GLYPH_BYTES]; /* zero-padded, empty = wide continuation */
} tui_cell_t;

/* One shadow per visible cell and one scratch row for composition. */
#define TUI_SCREEN_CELLS(rows, cols) (((size_t)(rows) + 1u) * (cols))

typedef struct {
    tui_cell_t *cells;
    uint8_t rows, cols;
    uint8_t y, x;
    bool known;
#if TUI_SCREEN_REUSE
    uint8_t layout_state; /* Private. Scratch holds geometry only between frames. */
#endif
} tui_screen_t;

typedef enum {
    TUI_SCREEN_ERROR = -1,
    TUI_SCREEN_DONE = 0,
    TUI_SCREEN_MORE = 1,
    TUI_SCREEN_WAIT_TX = 2
} tui_screen_result_t;

#ifndef TUI_CONF_CANVAS
#define TUI_CONF_CANVAS 0
#endif
#if TUI_CONF_CANVAS
/* A second, independently editable grid. Never alias the screen shadow. */
typedef struct {
    tui_cell_t *cells;
    uint8_t rows, cols;
} tui_canvas_t;
CC_EXTERN bool tui_canvas_init(tui_canvas_t *, tui_cell_t *, size_t, uint8_t rows, uint8_t cols);
CC_EXTERN void tui_canvas_clear(tui_canvas_t *, uint16_t attr);
CC_EXTERN uint8_t tui_canvas_text(tui_canvas_t *, uint8_t x, uint8_t y,
                                  const char *text, uint8_t bytes, bool flash, uint16_t attr);
CC_EXTERN bool tui_canvas_line(tui_canvas_t *, uint8_t x, uint8_t y, uint8_t x2, uint8_t y2,
                               char pen, uint16_t attr);
CC_EXTERN void tui_canvas_scroll(tui_canvas_t *, int16_t rows, uint16_t attr);
CC_EXTERN tui_screen_result_t tui_canvas_step(tui_screen_t *, const tui_canvas_t *, mcurses_t *);
#endif

/* Count is in cells. Initialization forces a complete first paint. */
CC_EXTERN bool tui_screen_init(tui_screen_t *screen, tui_cell_t *cells, size_t count,
                               uint8_t rows, uint8_t cols);

/* Abandon an unfinished frame and repaint after external terminal edits. */
CC_EXTERN void tui_screen_invalidate(tui_screen_t *screen);

/* Measure a bounded RAM or AVR flash span. Stop at a partial or invalid
 * scalar, a control character, or the 255-column limit. */
CC_EXTERN uint8_t tui_screen_width(const char *text, uint8_t bytes, bool in_flash);

/* Render at most one row. Keep the layout, text and scroll buffers stable
 * until DONE. With no synchronous mcurses drain, wait for pipe space on
 * WAIT_TX and call again. Use a single writer. After a transport error,
 * repair the pipe and clear tx_dropped before restarting the frame. */
CC_EXTERN tui_screen_result_t tui_screen_step(tui_screen_t *screen, tui_context_t *ctx,
                                              mcurses_t *scr);

#ifdef __cplusplus
}
#endif
#endif /* buffered */
#endif
