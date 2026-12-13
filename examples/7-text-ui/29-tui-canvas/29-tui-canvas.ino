/* Compile with -DTUI_RENDER_MODE=TUI_RENDER_BUFFERED -DTUI_MAX_ELEMENTS=4.
 * Add -DTUI_CONF_CANVAS=1 and/or -DTUI_CONF_MOUSE=1. The input fixture
 * replays a click on the second of two overlapping controls. */
#include <protoduino.h>
#include <lib/tui/tui.h>
#include <sys/uart.h>
#if TUI_RENDER_MODE != TUI_RENDER_BUFFERED
#error "This example requires TUI_RENDER_MODE=TUI_RENDER_BUFFERED"
#endif
#ifndef DEMO_HIT_MAP
#define DEMO_HIT_MAP 0
#endif
enum { ROWS = 3, COLS = 10 };
static tui_context_t ui;
static mcurses_t term;
static tui_screen_t screen;
static tui_cell_t visible[TUI_SCREEN_CELLS(ROWS, COLS)];
static ipc_pipe_t tx;
static uint8_t bytes[64];
static bool ok = true;
#if TUI_CONF_CANVAS
static tui_cell_t desired[ROWS * COLS];
static tui_canvas_t canvas;
#endif
#if TUI_CONF_MOUSE
static tui_mouse_t mouse;
#if DEMO_HIT_MAP
static uint8_t hit[ROWS][COLS];
#endif
#endif
static void send(const char *text)
{
    while (*text) {
        while (!uart0_tx_is_available()) {}
        uart0_tx_write8(*text++);
    }
}
static void number(uint32_t value)
{
    char buf[12], *p = buf + sizeof(buf);
    *--p = 0;
    do { *--p = '0' + value % 10; value /= 10; } while (value);
    send(" ");
    send(p);
}
static uint32_t setup_us, lookup_us, longest;
static volatile uint8_t selected;
void setup()
{
    uart0_open(UART_BAUD_9600);
    ipc_pipe_init(&tx, bytes, sizeof(bytes), NULL, NULL);
    mcurses_init(&term, &tx, NULL, ROWS, COLS);
    tui_init(&ui, ROWS, COLS);
    ok &= tui_screen_init(&screen, visible, TUI_SCREEN_CELLS(ROWS, COLS), ROWS, COLS);
    ui.elem_count = 2;
    for (uint8_t i = 0; i < 2; ++i) {
        tui_element_t *e = &ui.elements[i];
        e->type = TUI_ELEM_TEXT;
        e->flags = TUI_FLAG_VISIBLE | TUI_FLAG_FOCUSABLE;
        e->x = i * 3;
        e->y = 1;
        e->w = 5;
        e->h = 1;
        e->data.text.str = i ? "right" : "left";
        e->data.text.len = i ? 5 : 4;
    }
    uint32_t start = micros();
#if TUI_CONF_CANVAS
    ok &= tui_canvas_init(&canvas, desired, ROWS * COLS, ROWS, COLS);
    tui_canvas_line(&canvas, 0, 1, 9, 1, '-', 0);
    tui_canvas_scroll(&canvas, 1, 0);
    ok &= tui_canvas_text(&canvas, 0, 1, "left", 4, false, 0) == 4;
    ok &= tui_canvas_text(&canvas, 3, 1, "right", 5, false, 0) == 5;
#if TUI_SCREEN_WIDTH_PROFILE
    uint8_t width = tui_canvas_text(&canvas, 0, 2, "👩‍💻", 11, false, 0);
    ok &= width == (TUI_SCREEN_WIDTH_PROFILE == TUI_WIDTH_KONSOLE ? 2 : 4);
#endif
#endif
#if TUI_CONF_MOUSE
    ansi_csi_t click = {};
    click.private_marker = '<';
    click.final = 'M';
    click.nparams = 3;
    click.params[1] = 4;
    click.params[2] = 2;
    ok &= tui_mouse_decode(&click, &mouse);
#if DEMO_HIT_MAP
    for (uint8_t y = 0; y < ROWS; ++y) ok &= tui_hit_row(&ui, y, hit[y], COLS);
#endif
#endif
    setup_us = micros() - start;
#if TUI_CONF_MOUSE
    start = micros();
    for (uint8_t i = 0; i < 128; ++i) {
        uint8_t x = (mouse.x + i) % COLS;
#if DEMO_HIT_MAP
        selected = hit[mouse.y][x];
#else
        selected = tui_hit_test(&ui, x, mouse.y);
#endif
        ok &= selected == (x < 3 ? 0 : x < 8 ? 1 : TUI_INDEX_NONE);
    }
    lookup_us = micros() - start;
#endif
}
void loop()
{
    static bool done;
    if (done) return;
    uint32_t start = micros();
#if TUI_CONF_CANVAS
    tui_screen_result_t rc = tui_canvas_step(&screen, &canvas, &term);
#else
    tui_screen_result_t rc = tui_screen_step(&screen, &ui, &term);
#endif
    uint32_t elapsed = micros() - start;
    if (elapsed > longest) longest = elapsed;
    uint8_t c;
    while (ipc_pipe_read(&tx, &c, 1)) {
        while (!uart0_tx_is_available()) {}
        uart0_tx_write8(c);
    }
    if (rc == TUI_SCREEN_MORE || rc == TUI_SCREEN_WAIT_TX) return;
    done = true;
    send("\nsetup lookup128 row us");
    number(setup_us);
    number(lookup_us);
    number(longest);
    send(ok && rc == TUI_SCREEN_DONE ? "\nPASS\n<DONE>" : "\nFAIL\n<DONE>");
}
