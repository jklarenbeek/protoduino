/* Host checks use the real layout, mcurses encoder and IPC ring. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <lib/tui/tui.h>

static tui_context_t ui;
static tui_screen_t screen;
static tui_cell_t cells[TUI_SCREEN_CELLS(3, 80)];
static mcurses_t term;
static ipc_pipe_t tx;
static uint8_t ring[128];
static char wire[2048];
static size_t received;

static void drain(void *unused)
{
    (void)unused;
    const uint8_t *span;
    size_t n;
    while ((n = ipc_pipe_peek(&tx, &span))) {
        assert(received + n < sizeof(wire));
        memcpy(wire + received, span, n);
        received += n;
        assert(ipc_pipe_discard(&tx, n) == n);
    }
    wire[received] = 0;
}

static void start(uint8_t rows, uint8_t cols, size_t capacity)
{
    received = 0;
    assert(ipc_pipe_init(&tx, ring, capacity, NULL, NULL) == ERR_SUCCESS);
    mcurses_init(&term, &tx, NULL, rows, cols);
    tui_init(&ui, rows, cols);
    memset(cells, 0x55, sizeof(cells));
    size_t n = TUI_SCREEN_CELLS(rows, cols);
    assert(n <= sizeof(cells) / sizeof(*cells));
    assert(!tui_screen_init(&screen, cells, n - 1, rows, cols));
    assert(tui_screen_init(&screen, cells, n, rows, cols));
}

static void text(uint8_t index, uint8_t x, uint8_t w, const char *s, uint8_t len)
{
    ui.elements[index] = (tui_element_t){
        .type = TUI_ELEM_TEXT, .flags = TUI_FLAG_VISIBLE, .x = x, .w = w, .h = 1,
        .data.text = { .str = s, .len = len }
    };
    ui.elem_count = index + 1;
}

static void frame(void)
{
    received = 0;
    for (unsigned y = 0; y < ui.root_h; y++)
        assert(tui_screen_step(&screen, &ui, &term) ==
               (y + 1 == ui.root_h ? TUI_SCREEN_DONE : TUI_SCREEN_MORE));
    assert(!term.tx_dropped);
    drain(NULL);
}

static void widths(void)
{
    const char s[] = "A界😀e\xcc\x81";
    const uint8_t expected[] = {0, 1, 1, 1, 3, 3, 3, 3, 5, 6, 6, 6};
    for (size_t n = 0; n < sizeof(s); ++n)
        assert(tui_screen_width(s, n, n & 1) == expected[n]);
    const char partial[] = {'a', (char)0xf0, (char)0x9f};
    assert(tui_screen_width(partial, sizeof(partial), false) == 1);
    assert(tui_screen_width("x\xed\xa0\x80", 4, false) == 1);
    assert(tui_screen_width("x\x1b[2J", 5, false) == 1);
    assert(tui_screen_width("x\xc0\xaf", 3, false) == 1);
    assert(tui_screen_width("─Ａ", 6, false) == 3);

    /* Each of the four possible ring starts splits different UTF-8 bytes.
       A synchronous drain allows even a three-byte payload. */
    for (unsigned offset = 0; offset < 4; ++offset) {
        start(1, 6, 4);
        tx.head = tx.tail = offset;
        mcurses_set_drain(&term, drain, NULL);
        text(0, 0, 6, s, sizeof(s) - 1);
        frame();
        assert(!strcmp(wire, "\033[1;1H\033[0mA界😀e\xcc\x81"));
        assert(term.cursor_dirty && !cells[2].utf8[0] && !cells[4].utf8[0]);
        frame();
        assert(!received);
        text(0, 0, 6, "A界😀z", 9);
        frame();
        assert(!strcmp(wire, "\033[1;6Hz"));
        /* A wide character cannot start in the last column. */
        text(0, 0, 6, "A界😀界", 11);
        frame();
        assert(!strcmp(wire, "\033[1;6H "));
        /* The next element covers just the right half of 界. */
        text(1, 2, 1, "!", 1);
        frame();
        assert(!strcmp(wire, "\033[1;2H !"));
        assert(cells[1].utf8[0] == ' ' && cells[2].utf8[0] == '!');
        text(0, 0, 6, "A界", 3);  /* incomplete three-byte suffix */
        frame();
        assert(!strcmp(wire, "\b   "));
        tui_screen_invalidate(&screen);
        frame();
        assert(!strcmp(wire, "\033[1;1H\033[0mA     "));
    }

    start(1, 3, 64);
    text(0, 0, 3, "界\xcc\x81!", 6);
    frame();
#if TUI_SCREEN_GLYPH_BYTES >= 5
    assert(!strcmp(wire, "\033[1;1H\033[0m界\xcc\x81!"));
#else
    assert(!strcmp(wire, "\033[1;1H\033[0m界!"));
#endif
    text(0, 0, 3, "界!", 4);
    text(1, 0, 1, "b", 1);
    frame();
    assert(!strcmp(wire, "\033[1;1Hb "));
}

static void fit_and_style(void)
{
    start(1, 8, 64);
    tui_begin_layout(&ui);
    tui_layout_config_t layout = {
        .direction = TUI_DIR_LEFT_TO_RIGHT, .width = TUI_SIZING_GROW(),
        .height = TUI_SIZING_GROW()
    };
    tui_open_element(&ui, 1, &layout, NULL);
    tui_text_element_P(&ui, PSTR("界e\xcc\x81"), 0, MCURSES_ATTR_NORMAL);
    tui_text_element(&ui, "xy", 2, MCURSES_ATTR_BOLD);
    tui_close_element(&ui);
    tui_end_layout(&ui);
    tui_compute_layout(&ui);
    assert(ui.elements[1].w == 3 && ui.elements[2].x == 3);
    frame();
    assert(!strcmp(wire, "\033[1;1H\033[0m界e\xcc\x81\033[0;1mxy\033[0m   "));
    ui.elements[2].style = MCURSES_ATTR_REVERSE;
    frame();
    assert(!strcmp(wire, "\033[1;4H\033[0;7mxy"));
    ui.elem_count = 0;
    frame();
    assert(!strcmp(wire, "\r\033[0m     "));
}

static void positions(void)
{
    /* A diff can jump directly to a three-digit column after a clean run. */
    start(1, 120, 64);
    mcurses_set_drain(&term, drain, NULL);
    frame();
    text(0, 100, 1, "!", 1);
    frame();
    assert(!strcmp(wire, "\033[1;101H!"));

    /* Check every 1-based position, including 100–109 and 200–209. */
    mcurses_init(&term, &tx, NULL, 255, 255);
    for (unsigned i = 0; i < 255; ++i) {
        char expected[16];
        snprintf(expected, sizeof(expected), "\033[%u;%uH", i + 1, 255 - i);
        received = 0;
        move_ex(&term, i, 254 - i);
        drain(NULL);
        assert(!strcmp(wire, expected));
    }
}

static void stalled(void *unused) { (void)unused; }

static void idle_and_edits(void)
{
    tui_scrollbuf_t log;
    char label[] = "A界B";
    start(4, 16, sizeof(ring));
    mcurses_set_drain(&term, drain, NULL);
    text(0, 0, 4, label, sizeof(label) - 1);
    text(1, 5, 2, "XY", 2);
    tui_scroll_init(&log);
    tui_scroll_add_line(&log, "😀", MCURSES_ATTR_BOLD);
    ui.elements[2] = (tui_element_t){
        .type = TUI_ELEM_SCROLL_AREA, .flags = TUI_FLAG_VISIBLE,
        .y = 1, .w = 16, .h = 2, .data.scroll.sb = &log
    };
    text(3, 10, 1, "Z", 1);
    ui.elements[3].y = 3;
    frame();
    assert(cells[16].attr == MCURSES_ATTR_BOLD && !cells[17].utf8[0]);
    frame();
    assert(!received && !ui.dirty_any && !log.dirty);

    /* No new layout pass, changed pointers, lengths or dirty marks. */
    memcpy(label, "A語B", sizeof(label));
    memcpy(log.lines[0], "😁", sizeof("😁"));
    frame();
    assert(strstr(wire, "語") && strstr(wire, "😁"));
    log.line_attrs[0] = MCURSES_ATTR_REVERSE;
    frame();
    assert(received && cells[16].attr == MCURSES_ATTR_REVERSE);
    frame();
    assert(!received);
    tui_scroll_add_line(&log, "second", 0);
    frame();
    assert(strstr(wire, "second"));
    tui_scroll_clear(&log);
    frame();
    for (unsigned i = 16; i < 48; ++i)
        assert(cells[i].utf8[0] == ' ' && !cells[i].attr);

    /* A moved or removed last element need not dirty the remaining tree. */
    ui.elements[3].x = 8;
    frame();
    assert(cells[56].utf8[0] == 'Z' && cells[58].utf8[0] == ' ');
    ui.elements[3].flags = 0;
    frame();
    assert(cells[56].utf8[0] == ' ');
    ui.elements[3].flags = TUI_FLAG_VISIBLE;
    frame();
    assert(cells[56].utf8[0] == 'Z');
    --ui.elem_count;
    frame();
    assert(cells[56].utf8[0] == ' ');
    frame();
    assert(!received);

    /* Two records cannot fit a one-cell scratch row. */
    start(2, 1, sizeof(ring));
    text(0, 0, 1, "a", 1);
    text(1, 0, 1, "b", 1);
    ui.elements[1].y = 1;
    frame();
    frame();
    assert(!received);
    ui.elements[1].data.text.str = "c";
    frame();
    assert(received && cells[1].utf8[0] == 'c');
}

static void idle_retry(void)
{
    char label[] = "ab";
    start(2, 16, sizeof(ring));
    text(0, 0, 2, label, 2);
    frame();
    frame();
    assert(!received);
    /* A blocked first cell leaves the scratch row in use for composition. */
    label[0] = 'z';
    uint8_t full[sizeof(ring) - 1] = {0};
    assert(ipc_pipe_write(&tx, full, sizeof(full)) == sizeof(full));
    assert(tui_screen_step(&screen, &ui, &term) == TUI_SCREEN_WAIT_TX);
    assert(!screen.x && !screen.y && cells[0].utf8[0] == 'a');
    drain(NULL);
    assert(received == sizeof(full));
    received = 0;
    assert(tui_screen_step(&screen, &ui, &term) == TUI_SCREEN_MORE);
    assert(tui_screen_step(&screen, &ui, &term) == TUI_SCREEN_DONE);
    drain(NULL);
    assert(!strcmp(wire, "\033[1;1Hz") && cells[0].utf8[0] == 'z');
    assert(tui_screen_step(&screen, &ui, &term) == TUI_SCREEN_MORE);
    tui_screen_invalidate(&screen);
    frame();
    assert(strstr(wire, "\033[1;1H\033[0mzb"));
}

static void backgrounds(void)
{
    start(3, 10, sizeof(ring));
    mcurses_set_drain(&term, drain, NULL);
    ui.elem_count = 1;
    ui.elements[0] = (tui_element_t){
        .type = TUI_ELEM_CONTAINER, .flags = TUI_FLAG_VISIBLE | TUI_FLAG_HAS_BORDER,
        .w = 10, .h = 3, .border = TUI_BORDER_SINGLE
    };
    frame();
    frame();
    assert(!received);
    ui.elements[0].border = TUI_BORDER_DOUBLE;
    frame();
    assert(strstr(wire, "╔") && strstr(wire, "╝"));
    ui.elements[0].flags &= (uint8_t)~TUI_FLAG_HAS_BORDER;
    ui.elements[0].style = MCURSES_BG_BLUE;
    frame();
    for (unsigned i = 0; i < 30; ++i)
        assert(cells[i].utf8[0] == ' ' && cells[i].attr == MCURSES_BG_BLUE);
    ui.elem_count = 0;
    frame();
    assert(received && !cells[0].attr && !cells[29].attr);
}

static void pressure(void)
{
    /* With 36 usable bytes, the first cell leaves one byte too little
     * for the next SGR and four-byte glyph. Retry at every ring offset. */
    for (unsigned offset = 0; offset < 37; ++offset) {
        start(1, 3, 37);
        tx.head = tx.tail = offset;
        text(0, 0, 1, "A", 1);
        text(1, 1, 2, "😀", 4);
        ui.elements[1].style = MCURSES_ATTR_BOLD | MCURSES_ATTR_DIM |
            MCURSES_ATTR_UNDERLINE | MCURSES_ATTR_BLINK | MCURSES_ATTR_REVERSE |
            MCURSES_ATTR_INVISIBLE | MCURSES_FG_WHITE | MCURSES_BG_BLACK;
        assert(tui_screen_step(&screen, &ui, &term) == TUI_SCREEN_WAIT_TX);
        assert(screen.x == 1 && cells[1].utf8[0] == 0x55 && !term.tx_dropped);
        drain(NULL);
        assert(!strcmp(wire, "\033[1;1H\033[0mA"));
        assert(tui_screen_step(&screen, &ui, &term) == TUI_SCREEN_DONE);
        drain(NULL);
        assert(!strcmp(wire, "\033[1;1H\033[0mA\033[0;1;2;4;5;7;8;37;40m😀"));
        assert(!term.tx_dropped);
        frame();
        assert(!received);
    }

    start(2, 80, 48);
    /* A full pipe must not change the shadow or emit a partial CUP. */
    uint8_t initial[47] = {0};
    assert(ipc_pipe_write(&tx, initial, sizeof(initial)) == sizeof(initial));
    assert(tui_screen_step(&screen, &ui, &term) == TUI_SCREEN_WAIT_TX);
    assert(!screen.known && !screen.x && !screen.y && cells[0].utf8[0] == 0x55);
    assert(ipc_pipe_discard(&tx, sizeof(initial)) == sizeof(initial));
    unsigned waits = 0, rows = 0;
    for (;;) {
        tui_screen_result_t rc = tui_screen_step(&screen, &ui, &term);
        drain(NULL);
        if (rc == TUI_SCREEN_DONE) break;
        assert(rc == TUI_SCREEN_MORE || rc == TUI_SCREEN_WAIT_TX);
        if (rc == TUI_SCREEN_MORE) ++rows;
        else ++waits;
        assert(rows + waits < 10 && !term.tx_dropped);
    }
    assert(rows == 1 && waits >= 2 && !term.tx_dropped);
    assert(received == 176 && !memcmp(wire, "\033[1;1H\033[0m", 10));
    assert(!memcmp(wire + 90, "\033[2;1H", 6));
    for (int i = 0; i < 80; ++i) assert(wire[10+i] == ' ' && wire[96+i] == ' ');
    frame();
    assert(!received);
    tui_screen_invalidate(&screen);
    mcurses_set_drain(&term, stalled, NULL);
    assert(tui_screen_step(&screen, &ui, &term) == TUI_SCREEN_ERROR);
    assert(term.tx_dropped && !screen.known && !screen.y);
    drain(NULL);
    term.tx_dropped = 0;
    mcurses_set_drain(&term, drain, NULL);
    frame();
    assert(received == 176);
    term.cols = 79;
    assert(tui_screen_step(&screen, &ui, &term) == TUI_SCREEN_ERROR);
    start(1, 1, 4);
    assert(tui_screen_step(&screen, &ui, &term) == TUI_SCREEN_ERROR);
    assert(!ipc_pipe_available(&tx));
}

int main(void)
{
    widths();
    fit_and_style();
    positions();
    idle_and_edits();
    idle_retry();
    backgrounds();
    pressure();
    puts("PASS UTF-8 widths, wrapping, overlap, idle edits, scroll, bounded rows and back-pressure");
    return 0;
}
