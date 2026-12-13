/* Private to tui_screen.c. A bounded terminal-width policy for common
 * emoji, variation selectors, flags and combining marks. */
static bool scalar_at(const char *text, uint8_t bytes, bool flash,
                      uint8_t *pos, rune32_t *r)
{
    utf8_feed_t decoder = {0};
    while (*pos < bytes) {
        uint8_t b = flash ? pgm_read_byte(text + *pos) : (uint8_t)text[*pos];
        ++*pos;
        int8_t status = utf8_feed_byte(&decoder, b);
        if (status == UTF8_RET_INCOMPLETE) continue;
        *r = decoder.value;
        return status == UTF8_RET_SUCCESS && *r >= 32 && (*r < 0x7f || *r >= 0xa0);
    }
    return false;
}

static bool regional(rune32_t r)
{
    return r >= 0x1f1e6 && r <= 0x1f1ff;
}

static uint8_t text_span(tui_cell_t *row, uint8_t cols, uint8_t x, uint8_t limit,
                         const char *text, uint8_t bytes, bool flash, uint16_t attr)
{
    uint8_t pos = 0, used = 0;
    while (text && pos < bytes && used < limit) {
        uint8_t start = pos;
        rune32_t base;
        if (!scalar_at(text, bytes, flash, &pos, &base)) break;
        uint8_t w = columns(base);
        if (!w || base == 0x200d) continue;
        bool flag = regional(base);
        while (pos < bytes) {
            uint8_t end = pos;
            rune32_t mark;
            if (!scalar_at(text, bytes, flash, &end, &mark)) break;
            if (flag && regional(mark)) {
                w = 2;
                flag = false;
            } else if (mark == 0x200d) {
#if TUI_SCREEN_WIDTH_PROFILE == TUI_WIDTH_KONSOLE
                rune32_t next;
                if (!scalar_at(text, bytes, flash, &end, &next) || next < 0x2300) break;
                w = 2;
#endif
#if TUI_SCREEN_WIDTH_PROFILE == TUI_WIDTH_KONSOLE
            } else if ((mark >= 0x1f3fb && mark <= 0x1f3ff) || mark == 0xfe0f || mark == 0x20e3) {
                w = 2;
#endif
            } else if (columns(mark)) break;
            pos = end;
        }
        uint8_t n = pos - start;
        bool replace = n > TUI_SCREEN_GLYPH_BYTES;
        if (replace) w = 1;
        if (w > limit - used) break;
        if (row) {
            uint8_t at = x + used;
            detach(row, cols, at, w);
            row[at] = (tui_cell_t){ .attr = attr };
            if (w == 2) row[at + 1] = row[at];
            if (replace) row[at].utf8[0] = '?';
            else if (flash) memcpy_P(row[at].utf8, text + start, n);
            else memcpy(row[at].utf8, text + start, n);
        }
        used += w;
    }
    return used;
}
