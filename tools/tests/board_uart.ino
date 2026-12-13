/* TUI 08 and optimization 10. Run this same ELF on a board and in
 * Protosim. Keep timing records off the UART until all frames finish. */
#include <protoduino.h>
#include <sys/process/serial.h>
#include <lib/tui/tui.h>
#include <lib/text/utf8.h>
#if defined(CC_ARCH_RP2)
#include <hardware/clocks.h>
#endif

#ifndef BOARD_BAUD
#define BOARD_BAUD 9600
#endif
#ifndef BOARD_PEER
#define BOARD_PEER 0
#endif
#if BOARD_PEER && !defined(CC_ARCH_RP2)
#error "BOARD_PEER requires an RP2"
#endif

static tui_context_t ui;
static mcurses_t term;
static tui_screen_t screen;
static tui_cell_t cells[TUI_SCREEN_CELLS(12, 40)];
static char status[] = "Count 0";
static uint32_t posted, longest, waits, events;
static bool pending;
static ipc_pipe_t *const tx = &serial_process0_proc.tx_pipe;

PROCESS_DEFINE(observer, "event", 2, uint8_t reserved;);
PROCESS_INSTANCE(observer, target);
PROCESS_THREAD(observer, ev, data)
{
  (void)data;
  if (ev == EVENT_DATA_RECV && pending) {
    uint32_t us = micros() - posted;
    if (us > longest) longest = us;
    ++events;
    pending = false;
  }
  return PT_WAITING;
}

/* Vary the starting address while both cores read the same immutable
 * bytes. One pass exercises every word alignment without a copy. */
alignas(4) static char sample[] = "abc0123456789abcdef0123456789abcdefé水🌱";
static bool scans()
{
  for (uint8_t i = 0; i < 4; ++i) {
    const char *s = sample + i;
    if (utf8_strlen32(s) != 38 - i || !utf8_validn(s, sizeof(sample) - 1 - i) ||
        utf8_strchr32(s, 0x1f331) != sample + 40) return false;
  }
  return true;
}

#if BOARD_PEER
static uint32_t passes;
void loop1()
{
  static uint32_t n;
  __asm__ volatile ("" ::: "memory");
  if (!scans()) n = UINT32_MAX;
  else if (n != UINT32_MAX) ++n;
  __atomic_store_n(&passes, n, __ATOMIC_RELEASE);
}
static uint32_t peer() { return __atomic_load_n(&passes, __ATOMIC_ACQUIRE); }
#else
static uint32_t peer() { return 0; }
#endif

/* Markers and the final report share the device queue. Never drain it
 * directly or allow a marker to overtake an unfinished frame. */
static void send(const char *text)
{
  while (*text) {
    if (ipc_pipe_write(tx, (const uint8_t *)text, 1)) ++text;
    process_run();
  }
}

static void number(uint32_t n)
{
  char buf[12], *p = buf + sizeof(buf);
  *--p = 0;
  do { *--p = '0' + n % 10; n /= 10; } while (n);
  *--p = ' ';
  send(p);
}

static bool render(uint8_t frame)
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
  for (;;) {
    posted = micros();
    pending = true;
    if (!process_post(&target.base, EVENT_DATA_RECV, NULL)) return false;
    tui_screen_result_t rc = tui_screen_step(&screen, &ui, &term);
    process_run();
    if (pending || term.tx_dropped || rc == TUI_SCREEN_ERROR) return false;
    if (rc == TUI_SCREEN_WAIT_TX) ++waits;
    if (rc == TUI_SCREEN_DONE) return true;
  }
}

void setup()
{
  process_init(NULL);
  process_new(&process_type_serial_process0, &serial_process0_proc);
  serial_process0_proc.baud = BOARD_BAUD;
  process_new(&process_type_observer, &target);
  process_run();
  mcurses_init(&term, tx, NULL, 12, 40);
  tui_init(&ui, 12, 40);
  bool ok = tui_screen_init(&screen, cells, TUI_SCREEN_CELLS(12, 40), 12, 40);
  uint32_t start = micros(), before = peer();
  for (unsigned i = 0; i < 32; ++i) {
    __asm__ volatile ("" ::: "memory");
    ok &= scans();
  }
  uint32_t after = peer(), scan_us = micros() - start;
  // A slow UART can keep the peer busy long after the scans finished.
  if (BOARD_PEER && (after == UINT32_MAX || after <= before)) ok = false;
  for (uint8_t i = 0; i < 3 && ok; ++i) {
    ok = render(i);
    send(i == 0 ? "<A>" : i == 1 ? "<B>" : "<C>");
  }
  if (peer() == UINT32_MAX) ok = false;
#if defined(CC_ARCH_RP2)
#if PICO_RP2350
  send("\nUART2 rp2350");
#elif PICO_RP2040
  send("\nUART2 rp2040");
#else
#error "Unknown RP2 target"
#endif
  number(clock_get_hz(clk_sys));
#elif defined(__AVR_ATmega2560__)
  send("\nUART2 atmega2560");
  number(F_CPU);
#else
#error "Add this board to the UART capture matrix"
#endif
  number(BOARD_BAUD);
  number(events);
  number(waits);
  number(longest);
  number(scan_us);
  number(after - before);
  send(ok ? "\nPASS\n<DONE>" : "\nFAIL\n<DONE>");
}

void loop() { process_run(); }
