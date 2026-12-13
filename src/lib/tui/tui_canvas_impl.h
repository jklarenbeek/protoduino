/* Independent canvas for the buffered renderer. Private to tui_screen.c. */
bool tui_canvas_init(tui_canvas_t *c, tui_cell_t *cells, size_t count, uint8_t rows, uint8_t cols)
{
    size_t need = (size_t)rows * cols;
    if (!c || !cells || !need || need > count || need > SIZE_MAX / sizeof(*cells))
        return false;
    *c = (tui_canvas_t){cells, rows, cols};
    tui_canvas_clear(c, 0);
    return true;
}

void tui_canvas_clear(tui_canvas_t *c, uint16_t attr)
{
    for (size_t n = (size_t)c->rows * c->cols; n; --n)
        blank(&c->cells[n-1], attr);
}

uint8_t tui_canvas_text(tui_canvas_t *c, uint8_t x, uint8_t y, const char *text,
                        uint8_t bytes, bool flash, uint16_t attr)
{
    if (x >= c->cols || y >= c->rows) return 0;
    return text_span(c->cells + (size_t)y * c->cols, c->cols, x, c->cols - x,
                     text, bytes, flash, attr);
}

/* Inclusive Bresenham line. Reject the entire operation for a bad endpoint. */
bool tui_canvas_line(tui_canvas_t *c, uint8_t x, uint8_t y, uint8_t x2, uint8_t y2,
                     char pen, uint16_t attr)
{
    if (x >= c->cols || x2 >= c->cols || y >= c->rows || y2 >= c->rows ||
        pen < ' ' || (uint8_t)pen > 126) return false;
    int dx = x2 > x ? x2 - x : x - x2, dy = y2 > y ? y - y2 : y2 - y;
    int sx = x < x2 ? 1 : -1, sy = y < y2 ? 1 : -1, err = dx + dy;
    for (;;) {
        tui_cell_t *row = c->cells + (size_t)y * c->cols;
        detach(row, c->cols, x, 1);
        blank(&row[x], attr);
        row[x].utf8[0] = pen;
        if (x == x2 && y == y2) return true;
        int twice = 2 * err;
        if (twice >= dy) { err += dy; x += sx; }
        if (twice <= dx) { err += dx; y += sy; }
    }
}

/* Positive rows scroll up, negative rows down. Move only complete rows. */
void tui_canvas_scroll(tui_canvas_t *c, int16_t rows, uint16_t attr)
{
    if (!rows) return;
    if (rows >= c->rows || rows <= -(int16_t)c->rows) {
        tui_canvas_clear(c, attr);
        return;
    }
    size_t skip = (size_t)(rows > 0 ? rows : -rows) * c->cols;
    size_t keep = (size_t)c->rows * c->cols - skip;
    tui_cell_t *p = c->cells;
    memmove(p + (rows > 0 ? 0 : skip), p + (rows > 0 ? skip : 0), keep * sizeof(*p));
    if (rows > 0) p += keep;
    while (skip--) blank(p++, attr);
}

tui_screen_result_t tui_canvas_step(tui_screen_t *s, const tui_canvas_t *c, mcurses_t *scr)
{
    if (!s || !s->cells || !c || !c->cells || c->cells == s->cells ||
        s->rows != c->rows || s->cols != c->cols || !scr || !scr->txpipe ||
        scr->rows != s->rows || scr->cols != s->cols || scr->tx_dropped) {
        tui_screen_invalidate(s);
        return TUI_SCREEN_ERROR;
    }
#if TUI_SCREEN_REUSE
    s->layout_state = LAYOUT_NONE;
#endif
    if (!s->x) {
        if (!s->known && !s->y) {
            scr->cursor_dirty = 1;
            scr->last_attr = UINT16_MAX;
        }
        memcpy(s->cells + (size_t)s->rows * s->cols,
               c->cells + (size_t)s->y * s->cols, s->cols * sizeof(*c->cells));
    }
    tui_screen_result_t rc = flush_row(s, scr);
    if (rc == TUI_SCREEN_ERROR) tui_screen_invalidate(s);
    if (rc == TUI_SCREEN_DONE) {
        s->known = true;
        s->y = 0;
    }
    return rc;
}
