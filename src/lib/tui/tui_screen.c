/* Compose the final contents of one row before comparing with the terminal.
 * No frame allocation, element hashes or pointers into old text are needed. */
#include "tui_screen.h"

#if TUI_RENDER_MODE == TUI_RENDER_BUFFERED
#include "tui_box.h"
#include "tui_scroll.h"
#include "../text/utf8_feed.h"
#include <string.h>

#if TUI_SCREEN_REUSE
enum {
    LAYOUT_NONE,          /* No saved layout or the declaration changed. */
    LAYOUT_SAVED,         /* Scratch holds the last completed layout. */
    LAYOUT_MATCH,         /* Same geometry, scratch still intact. */
    LAYOUT_MATCH_USED     /* Same geometry, scratch used to compose a row. */
};
#endif

bool tui_screen_init(tui_screen_t *s, tui_cell_t *cells, size_t count,
                     uint8_t rows, uint8_t cols)
{
    size_t need = TUI_SCREEN_CELLS(rows, cols);
    if (!s || !cells || !rows || !cols || need > SIZE_MAX / sizeof(*cells) || count < need)
        return false;
    *s = (tui_screen_t){ .cells = cells, .rows = rows, .cols = cols };
    return true;
}

void tui_screen_invalidate(tui_screen_t *s)
{
    if (!s) return;
    s->known = false;
#if TUI_SCREEN_REUSE
    s->layout_state = LAYOUT_NONE;
#endif
    s->x = s->y = 0;
}

/* Compact fixed-width terminal policy. Keep ambiguous symbols and box
 * drawing narrow. This deliberately does not shape emoji ZWJ sequences. */
static uint8_t columns(rune32_t r)
{
    if ((r >= 0x300 && r <= 0x36f) || (r >= 0x1ab0 && r <= 0x1aff) ||
        (r >= 0x1dc0 && r <= 0x1dff) || (r >= 0x20d0 && r <= 0x20ff) ||
        (r >= 0xfe00 && r <= 0xfe0f) || (r >= 0xfe20 && r <= 0xfe2f))
        return 0;
    if ((r >= 0x1100 && r <= 0x115f) || (r >= 0x2e80 && r <= 0xa4cf && r != 0x303f) ||
        (r >= 0xac00 && r <= 0xd7a3) || (r >= 0xf900 && r <= 0xfaff) ||
        (r >= 0xfe10 && r <= 0xfe19) || (r >= 0xfe30 && r <= 0xfe6f) ||
        (r >= 0xff01 && r <= 0xff60) || (r >= 0xffe0 && r <= 0xffe6) ||
        (r >= 0x1f300 && r <= 0x1faff) || (r >= 0x20000 && r <= 0x3fffd))
        return 2;
    return 1;
}

static void blank(tui_cell_t *cell, uint16_t attr)
{
    *cell = (tui_cell_t){ .attr = attr, .utf8 = {' '} };
}

/* A later element can cover just one half of a wide glyph. Erase the
 * uncovered half as well, retaining its original background. */
static void detach(tui_cell_t *row, uint8_t cols, uint8_t x, uint8_t w)
{
    if (x && !row[x].utf8[0]) blank(&row[x-1], row[x-1].attr);
    if (x + w < cols && !row[x+w].utf8[0]) blank(&row[x+w], row[x+w].attr);
}

#if TUI_SCREEN_WIDTH_PROFILE != TUI_WIDTH_SCALAR
#include "tui_glyph.h"
#else
/* Both layout and painting use this bounded walk. Only the current
 * scalar is decoded. Copy its original bytes directly to the final cell. */
static uint8_t text_span(tui_cell_t *row, uint8_t cols, uint8_t x, uint8_t limit,
                         const char *text, uint8_t bytes, bool flash, uint16_t attr)
{
    uint8_t used = 0, pos = 0, glyph_bytes = 0;
    tui_cell_t *glyph = NULL;
    if (!text) return 0;
    while (pos < bytes) {
        uint8_t start = pos;
        utf8_feed_t decoder = {0};
        int8_t status;
        do {
            uint8_t b = flash ? pgm_read_byte(text + pos) : (uint8_t)text[pos];
            ++pos;
            status = utf8_feed_byte(&decoder, b);
        } while (status == UTF8_RET_INCOMPLETE && pos < bytes);
        rune32_t r = decoder.value;
        if (status != UTF8_RET_SUCCESS || r < 32 || (r >= 0x7f && r < 0xa0)) break;
        uint8_t w = r < 0x300 ? 1 : columns(r);
        if (w > limit - used) break;
        if (row) {
            uint8_t n = pos - start;
            if (w) {
                uint8_t at = x + used;
                detach(row, cols, at, w);
                glyph = &row[at];
                *glyph = (tui_cell_t){ .attr = attr };
                if (w == 2) row[at+1] = *glyph;
                glyph_bytes = 0;
            }
            /* A leading mark has no base. A mark that would overflow
             * the slot is omitted whole, even at the right margin. */
            if (glyph && glyph_bytes + n <= sizeof(glyph->utf8)) {
                char *out = glyph->utf8 + glyph_bytes;
                if (flash) memcpy_P(out, text + start, n);
                else memcpy(out, text + start, n);
                glyph_bytes += n;
            }
        }
        used += w;
    }
    return used;
}

#endif

uint8_t tui_screen_width(const char *text, uint8_t bytes, bool in_flash)
{
    return text_span(NULL, 0, 0, UINT8_MAX, text, bytes, in_flash, 0);
}

#if TUI_SCREEN_REUSE
/* The scratch row is free between frames. Save the exact paint order,
 * bounds and styles. No borrowed pointers, text or dirty bits are saved.
 * Use byte fields so comparing the record never depends on ABI padding. */
typedef struct {
    uint8_t type, flags, x, y, w, h, attr_lo, attr_hi, border;
} paint_key_t;

static bool layout_cache(const tui_context_t *ctx, tui_cell_t *row, bool save)
{
    uint8_t *p = (uint8_t *)row;
    if (1 + ctx->elem_count * sizeof(paint_key_t) > ctx->root_w * sizeof(*row))
        return false;
    if (save) *p = ctx->elem_count;
    else if (*p != ctx->elem_count) return false;
    ++p;
    for (uint8_t i = 0; i < ctx->elem_count; ++i) {
        const tui_element_t *e = &ctx->elements[i];
        const paint_key_t key = {
            e->type, e->flags & (TUI_FLAG_VISIBLE | TUI_FLAG_HAS_BORDER),
            e->x, e->y, e->w, e->h, (uint8_t)e->style, (uint8_t)(e->style >> 8),
            e->border
        };
        if (save) memcpy(p, &key, sizeof(key));
        else if (memcmp(p, &key, sizeof(key))) return false;
        p += sizeof(key);
    }
    return true;
}

/* For an unobscured text span the saved cells are already valid UTF-8
 * boundaries. Compare the live bytes directly, including combining marks.
 * A wide glyph's continuation contributes no bytes. Clipping, incomplete
 * input and any mismatch fall back to the normal bounded decoder. */
static bool same_span(const tui_element_t *e, uint8_t dy, const tui_cell_t *old)
{
    bool scroll = e->type == TUI_ELEM_SCROLL_AREA;
    bool flash = !scroll && (e->flags & TUI_FLAG_PROGMEM);
    const char *text;
    uint16_t attr = e->style;
    uint8_t left;
    if (scroll) {
        const tui_scrollbuf_t *sb = e->data.scroll.sb;
        text = tui_scroll_get_line(sb, dy, e->h);
        left = text ? (uint8_t)strlen(text) : 0;
        if (left) attr = tui_scroll_get_attr(sb, dy, e->h);
    } else {
        text = e->data.text.str;
        if (!text) return false;
        left = e->data.text.len;
    }

    for (uint8_t x = 0; x < e->w; ++x) {
        const tui_cell_t *cell = old + x;
        if (!left && scroll && cell->utf8[0]) {
            if (cell->attr != e->style || cell->utf8[0] != ' ' || cell->utf8[1])
                return false;
            continue;
        }
        if (cell->attr != attr) return false;
        for (uint8_t i = 0; i < sizeof(cell->utf8) && cell->utf8[i]; ++i) {
            if (!left || (uint8_t)cell->utf8[i] !=
                    (flash ? pgm_read_byte(text) : (uint8_t)*text)) return false;
            ++text;
            --left;
        }
    }
    return !left;
}

/* Once geometry matches, containers alone have identical output. Compare
 * left-to-right text and scroll spans on top of them. A later fill or
 * overlapping spans need composition, including the wide-glyph rules. */
static bool same_row(const tui_context_t *ctx, uint8_t y, const tui_cell_t *old)
{
    uint8_t end = 0;
    for (uint8_t i = 0; i < ctx->elem_count; ++i) {
        const tui_element_t *e = &ctx->elements[i];
        if (!(e->flags & TUI_FLAG_VISIBLE) || !e->w || e->x >= ctx->root_w ||
            y < e->y || y - e->y >= e->h) continue;
        if (e->type == TUI_ELEM_CONTAINER) {
            if (end) return false;
            continue;
        }
        if (e->type == TUI_ELEM_TEXT) {
            if (y != e->y) continue;
        } else if (e->type != TUI_ELEM_SCROLL_AREA) return false;
        if (e->x < end || e->w > ctx->root_w - e->x ||
            !same_span(e, y - e->y, old + e->x)) return false;
        end = e->x + e->w;
    }
    return true;
}
#endif

static void compose_row(const tui_context_t *ctx, uint8_t y, tui_cell_t *row)
{
    uint8_t cols = ctx->root_w;
    /* A full-width opaque background hides everything before it. This
     * also avoids clearing the row twice for the usual full-screen root. */
    uint8_t first = ctx->elem_count;
    while (first) {
        const tui_element_t *e = &ctx->elements[first-1];
        if (e->type == TUI_ELEM_CONTAINER && (e->flags & TUI_FLAG_VISIBLE) &&
            !e->x && e->w >= cols && y >= e->y && y - e->y < e->h) break;
        --first;
    }
    if (first) --first;
    else for (uint8_t x = 0; x < cols; ++x) blank(&row[x], MCURSES_ATTR_NORMAL);

    for (uint8_t i = first; i < ctx->elem_count; ++i) {
        const tui_element_t *e = &ctx->elements[i];
        if (!(e->flags & TUI_FLAG_VISIBLE) || !e->w || e->x >= cols ||
            y < e->y || y - e->y >= e->h) continue;
        uint8_t dy = y - e->y;
        uint8_t w = e->w < cols - e->x ? e->w : cols - e->x;
        if (e->type == TUI_ELEM_TEXT) {
            if (!dy)
                text_span(row, cols, e->x, w, e->data.text.str, e->data.text.len,
                          (e->flags & TUI_FLAG_PROGMEM) != 0, e->style);
            continue;
        }
        if (e->type != TUI_ELEM_CONTAINER && e->type != TUI_ELEM_SCROLL_AREA) continue;
        detach(row, cols, e->x, w);
        tui_cell_t *line = row + e->x;
        tui_cell_t fill;
        blank(&fill, e->style);
        bool border = e->type == TUI_ELEM_CONTAINER && (e->flags & TUI_FLAG_HAS_BORDER)
                   && e->border && e->w >= 2 && e->h >= 2;
        bool edge = !dy || dy == e->h - 1;
        const uint16_t *box = _tui_box_chars[e->border && e->border <= 3 ? e->border - 1 : 0];
        if (border && edge) utf8_fromrune16(fill.utf8, box[_TBOX_HL]);
        for (uint8_t x = 0; x < w; ++x) line[x] = fill;
        if (e->type == TUI_ELEM_SCROLL_AREA) {
            tui_scrollbuf_t *sb = e->data.scroll.sb;
            const char *str = sb ? tui_scroll_get_line(sb, dy, e->h) : NULL;
            if (str)
                text_span(row, cols, e->x, w, str, (uint8_t)strlen(str), false,
                          tui_scroll_get_attr(sb, dy, e->h));
        } else if (border) {
            uint8_t left = !edge ? _TBOX_VL : dy ? _TBOX_LL : _TBOX_UL;
            uint8_t right = !edge ? _TBOX_VL : dy ? _TBOX_LR : _TBOX_UR;
            utf8_fromrune16(line[0].utf8, box[left]);
            if (w == e->w) utf8_fromrune16(line[w-1].utf8, box[right]);
        }
    }
}

static bool same_cell(const tui_cell_t *a, const tui_cell_t *b)
{
    return a->attr == b->attr && !memcmp(a->utf8, b->utf8, sizeof(a->utf8));
}

/* A forward CUP costs at least six bytes. If already positioned here,
 * bridge up to five unchanged ASCII cells without introducing extra SGRs.
 * The bounded lookahead never crosses a row or a wide character. */
static bool bridge(const tui_cell_t *row, const tui_cell_t *old, uint8_t remaining)
{
    for (uint8_t i = 0; i < 5 && i + 1 < remaining; ++i) {
        if (!row[i].utf8[0] || row[i].utf8[1] || row[i+1].attr != row->attr)
            break;
        if (!same_cell(row + i + 1, old + i + 1)) return true;
    }
    return false;
}

/* No drain means the producer must be able to finish a cell atomically.
 * Reserve the longest possible CUP (10), SGR (22) and the UTF-8 bytes.
 * Only the consumer may touch this pipe between the check and writes. */
static tui_screen_result_t flush_row(tui_screen_t *s, mcurses_t *scr)
{
    tui_cell_t *row = s->cells + (size_t)s->rows * s->cols;
    tui_cell_t *old = s->cells + (size_t)s->y * s->cols;
    if (s->known && !s->x && !memcmp(row, old, s->cols * sizeof(*row))) s->x = s->cols;
    while (s->x < s->cols) {
        uint8_t x = s->x;
        tui_cell_t *cell = &row[x];
        uint8_t w = x + 1 < s->cols && !row[x+1].utf8[0] ? 2 : 1;
        bool here = !scr->cursor_dirty && scr->curx == x && scr->cury == s->y;
        if (!s->known || !same_cell(cell, &old[x]) ||
            (here && scr->last_attr == cell->attr && bridge(cell, old + x, s->cols - x))) {
            uint8_t n = sizeof(cell->utf8);
            while (n && !cell->utf8[n-1]) --n;
            size_t room = SIZE_MAX;
            if (!scr->tx_drain) {
                size_t need = n;
                if (!here) need += 10;
                if (scr->last_attr != cell->attr) need += 22;
                if (need >= scr->txpipe->size) return TUI_SCREEN_ERROR;
                CC_ATOMIC_SHARED() { room = ipc_pipe_space(scr->txpipe); }
                if (room < need) return TUI_SCREEN_WAIT_TX;
                room -= need - n;
            }
            /* mcurses coalesces consecutive cells by tracking cursor and SGR. */
            if (!here) move_ex(scr, s->y, x);
            if (scr->attr != cell->attr) attrset_ex(scr, cell->attr);
            if (n == 1 && cell->utf8[0] == ' ') {
                /* Send background runs in one IPC write. No text staging. */
                static const char spaces[] = "                ";
                while (w < sizeof(spaces) - 1 && w < room && x + w < s->cols &&
                       cell[w].utf8[0] == ' ' && !cell[w].utf8[1] &&
                       cell[w].attr == cell->attr &&
                       (!s->known || !same_cell(cell+w, &old[x+w]))) ++w;
                addnstr_ex(scr, spaces, w);
            } else {
                addcell_utf8_ex(scr, cell->utf8, n, w);
            }
            if (scr->tx_dropped) return TUI_SCREEN_ERROR;
            memcpy(old + x, cell, w * sizeof(*cell));
        }
        s->x += w;
    }
    s->x = 0;
    ++s->y;
    refresh_ex(scr);
    return s->y == s->rows ? TUI_SCREEN_DONE : TUI_SCREEN_MORE;
}

#if TUI_CONF_CANVAS
#include "tui_canvas_impl.h"
#endif

tui_screen_result_t tui_screen_step(tui_screen_t *s, tui_context_t *ctx, mcurses_t *scr)
{
    if (!s || !s->cells || !ctx || !scr || !scr->txpipe ||
        ctx->root_h != s->rows || ctx->root_w != s->cols ||
        scr->rows != s->rows || scr->cols != s->cols || scr->tx_dropped) {
        tui_screen_invalidate(s);
        return TUI_SCREEN_ERROR;
    }
    tui_cell_t *row = s->cells + (size_t)s->rows * s->cols;
    if (!s->x) {
        if (!s->y && !s->known) {
            scr->cursor_dirty = 1;
            scr->last_attr = UINT16_MAX;
        }
#if TUI_SCREEN_REUSE
        /* Read the saved layout only once. Even a stall at column zero
         * can leave composed cells in the scratch row on retry. */
        if (s->layout_state == LAYOUT_SAVED)
            s->layout_state = layout_cache(ctx, row, false) ? LAYOUT_MATCH : LAYOUT_NONE;
        if (s->layout_state != LAYOUT_NONE) {
            if (same_row(ctx, s->y, s->cells + (size_t)s->y * s->cols))
                s->x = s->cols;
            else
                s->layout_state = LAYOUT_MATCH_USED;
        }
#endif
        if (!s->x) compose_row(ctx, s->y, row);
    }
    tui_screen_result_t result = flush_row(s, scr);
    if (result == TUI_SCREEN_ERROR) tui_screen_invalidate(s);
    if (result != TUI_SCREEN_DONE) return result;

    s->known = true;
    s->y = 0;
#if TUI_SCREEN_REUSE
    /* A fully reused frame left the previous layout intact. */
    bool saved = s->layout_state == LAYOUT_MATCH || layout_cache(ctx, row, true);
    s->layout_state = saved ? LAYOUT_SAVED : LAYOUT_NONE;
#endif
    for (uint8_t i = 0; i < ctx->elem_count; ++i) {
        tui_element_t *e = &ctx->elements[i];
        if (!(e->flags & TUI_FLAG_VISIBLE)) continue;
        e->flags &= (uint8_t)~TUI_FLAG_DIRTY;
        if (e->type == TUI_ELEM_SCROLL_AREA && e->data.scroll.sb) {
            tui_scrollbuf_t *sb = e->data.scroll.sb;
            sb->shown_rows = e->h;
            sb->shown_at = 0;  /* direct rendering must rebuild its row signatures */
            sb->dirty = 0;
        }
    }
    ctx->dirty_any = 0;
    return TUI_SCREEN_DONE;
}
#endif
