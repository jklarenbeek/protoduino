/* Time the renderer with a counting sink. The UART only prints results. */
#include <protoduino.h>
#include <sys/uart.h>
#include <lib/tui/tui.h>

static tui_context_t ui;
static mcurses_t term;
static ipc_pipe_t tx;
static uint8_t ring[64];
static uint16_t sent;
static char status[] = "Count 0";
#if TUI_RENDER_MODE == TUI_RENDER_BUFFERED
static tui_screen_t screen;
static tui_cell_t cells[TUI_SCREEN_CELLS(12, 40)];
#else
static tui_render_queue_t commands;
#endif

static void sink(void *)
{
    /* A wrapped write can leave two contiguous spans. */
    while (ipc_pipe_available(&tx)) sent += ipc_pipe_discard(&tx, sizeof(ring));
}

static void send_text(const char *s)
{
    while (*s) {
        while (!uart0_tx_is_available()) {}
        uart0_tx_write8((uint8_t)*s++);
    }
}

static void number(uint32_t n)
{
    char buf[12], *p = buf + sizeof(buf);
    *--p = 0;
    do {
        *--p = '0' + n % 10;
        n /= 10;
    } while (n);
    send_text(" ");
    send_text(p);
}

static bool measure(unsigned frame)
{
    if (frame == 2) status[6] = '1';
    tui_style_config_t style = {};
    style.border = TUI_BORDER_DOUBLE;
    tui_begin_layout(&ui);
    TUI_CTX(&ui) {
        TUI(TUI_ID("root"),
            &(tui_layout_config_t){ .width = TUI_SIZING_GROW(), .height = TUI_SIZING_GROW() },
            &style) {
            TUI_TEXT_P(PSTR("Temperature °C"), MCURSES_ATTR_BOLD);
            TUI_TEXT(status, MCURSES_ATTR_NORMAL);
        }
    }
    tui_end_layout(&ui);
    tui_compute_layout(&ui);

    sent = 0;
    uint32_t longest = 0;
    uint32_t start = micros();
#if TUI_RENDER_MODE == TUI_RENDER_BUFFERED
    for (unsigned row = 0; row < 12; ++row) {
        uint32_t t = micros();
        tui_screen_result_t rc = tui_screen_step(&screen, &ui, &term);
        uint32_t us = micros() - t;
        if (us > longest) longest = us;
        if (rc != (row == 11 ? TUI_SCREEN_DONE : TUI_SCREEN_MORE)) return false;
    }
#else
    tui_render_frame(&ui, &commands, &term);
#endif
    uint32_t elapsed = micros() - start;
#if TUI_RENDER_MODE == TUI_RENDER_DAMAGE
    longest = elapsed;
#endif
    send_text(frame == 0 ? "first" : frame == 1 ? "same" : "digit");
    number(elapsed);
    number(longest);
    number(sent);
    send_text("\n");
    return !term.tx_dropped && (frame == 1 ? !sent : sent > 0);
}

void setup()
{
    uart0_open(UART_BAUD_115200);
    ipc_pipe_init(&tx, ring, sizeof(ring), sink, NULL);
    mcurses_init(&term, &tx, NULL, 12, 40);
    tui_init(&ui, 12, 40);
#if TUI_RENDER_MODE == TUI_RENDER_BUFFERED
    if (!tui_screen_init(&screen, cells, TUI_SCREEN_CELLS(12, 40), 12, 40) ||
        tui_screen_width(PSTR("界e\xcc\x81"), 6, true) != 3) {
        send_text("FAIL init\n<DONE>");
        return;
    }
#endif
    send_text("frame us longest_us bytes\n");
    bool ok = measure(0) && measure(1) && measure(2);
    send_text(ok ? "PASS\n<DONE>" : "FAIL\n<DONE>");
}

void loop() {}
