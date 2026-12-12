// file: examples/21-process-mcurses/21-process-mcurses.ino

/*
 * 21-process-mcurses.ino  –  mcurses TUI demo for protoduino
 * ===========================================================
 *
 * What this sketch demonstrates
 * ------------------------------
 *  1. Wiring mcurses_t to a UART via ipc_pipe_t.
 *  2. Sharing one screen between two processes. The input process
 *     lends its command to the dashboard until the reply is queued.
 *  3. Using PROGMEM strings (addstr_P_ex) to save SRAM on AVR.
 *  4. Attributes: bold, reverse, colour.
 *  5. Scroll region + scroll().
 *  6. Line editing with getch_ex() and KEY_* echo.
 *  7. Cursor visibility control.
 *  8. Cooperative scheduling: neither process blocks process_run().
 *
 * Terminal requirements: VT100-compatible, 80×24, UTF-8.
 * Open e.g. `screen /dev/ttyUSB0 9600` or PuTTY in VT100 mode.
 *
 * The 96-byte TX pipe holds at most 95 bytes. The drawing process
 * yields between short writes. It needs no copy of a line or frame.
 * The 32-byte RX pipe holds keys while the dashboard is drawing.
 *
 * Layout (80×24):
 *
 *   ┌──────────────────────────────────────────────────────────────────────────────┐
 *   │ row 0    : title bar (reverse)                                               │
 *   │ row 1    : blank                                                             │
 *   │ rows 2-9 : stats panel (uptime, heap gap, error counter, …)                 │
 *   │ row 10   : blank separator                                                   │
 *   │ rows 11-19: event log (scroll region, newest at bottom)                      │
 *   │ row 20   : separator line                                                    │
 *   │ row 21   : input prompt  "Cmd: [               ]"                            │
 *   │ row 22   : command output / response                                         │
 *   │ row 23   : status bar (reverse, bottom)                                      │
 *   └──────────────────────────────────────────────────────────────────────────────┘
 */

#include <protoduino.h>
#include <autostart.h>
#include <sys/mem.h>
#include <sys/uart.h>
#include <lib/text/mcurses.h>

/* =========================================================================
 * Screen dimensions
 * ========================================================================= */

#define SCR_ROWS        24
#define SCR_COLS        80

/* Log scroll region */
#define LOG_TOP         11
#define LOG_BOT         19

/* Input row */
#define INPUT_ROW       21
#define INPUT_COL       6    /* after "Cmd: " */
#define INPUT_MAXLEN    32

/* =========================================================================
 * UART and IPC pipes
 * ========================================================================= */

static uint8_t    tx_buf[96];
static ipc_pipe_t tx_pipe;

static uint8_t    rx_buf[32];
static ipc_pipe_t rx_pipe;

/* Forward declaration – the dashboard process owns the screen instance */
struct process;
PROCESS_DEFINE(dashboard, "dashboard", 2,
  mcurses_t  scr;          /* ← entire terminal state, no globals */
  uint32_t   uptime_s;     /* seconds since boot, updated in loop()            */
  uint16_t   log_line;     /* total log lines written (for numbering)          */
  uint8_t    waiting;      /* waiting for the UART to drain the TX pipe        */
  uint8_t    step;         /* next separator segment or row to clear           */
  uint8_t    dirty;        /* non-zero when stats need a redraw                */
);

PROCESS_DEFINE(cmdline, "cmdline", 3,  /* lower prio number = higher prio */
  char        buf[INPUT_MAXLEN + 1];
  const char *command;     /* borrowed until the dashboard clears this         */
);

typedef process_dashboard_t dashboard_t;
typedef process_cmdline_t cmdline_t;

PROCESS_INSTANCE(dashboard, dashboard_proc);
PROCESS_INSTANCE(cmdline,   cmdline_proc);

/* =========================================================================
 * UART callbacks
 * ========================================================================= */

// Only the RX callbacks write this counter. Count overflow as well as
// hardware errors while the screen is busy. One byte is atomic on AVR.
static volatile uint8_t rx_error_count;

static void on_rx_byte(uint_fast8_t ch)
{
  uint8_t b = (uint8_t)ch;
  if (!ipc_pipe_write(&rx_pipe, &b, 1) && rx_error_count != UINT8_MAX)
    ++rx_error_count;
}

static void on_rx_error(uint_fast8_t err)
{
  (void)err;
  if (rx_error_count != UINT8_MAX)
    ++rx_error_count;
  uart0_rx_clear_errors();
}

static int_fast16_t on_tx_complete(void)
{
  uint8_t data;
  return (ipc_pipe_read(&tx_pipe, &data, 1) > 0)
       ? (int_fast16_t)data : -1;
}

static void tx_wake_cb(void *ctx)
{
  (void)ctx;
  uart0_tx_enable_int();
}

/* =========================================================================
 * PROGMEM string constants  (save SRAM on AVR)
 * ========================================================================= */

static const char P_TITLE[]   CC_PROGMEM = " protoduino mcurses demo  |  press ENTER to run a command  |  ESC = quit";
static const char P_SEP[]     CC_PROGMEM = "────────────────────";
static const char P_STATS[]   CC_PROGMEM = " Stats";
static const char P_UPTIME[]  CC_PROGMEM = "  Uptime  : ";
static const char P_SRAM[]    CC_PROGMEM = "  Heap gap: ";
static const char P_ERRS[]    CC_PROGMEM = "  RxErrors: ";
static const char P_LOGHEAD[] CC_PROGMEM = " Event log";
static const char P_PROMPT[]  CC_PROGMEM = "Cmd: ";
static const char P_STATUS[]  CC_PROGMEM = " Type sram for the heap gap  |  help lists commands  |  ESC = quit";

static const char P_CMD_HELP[]   CC_PROGMEM = "Commands: help  clear  reset  sram";
static const char P_CMD_SRAM[]   CC_PROGMEM = "Heap gap: ";
static const char P_CMD_RESET[]  CC_PROGMEM = "Resetting...";
static const char P_CMD_UNKNOWN[]CC_PROGMEM = "Unknown command. Try: help";
static const char P_CMD_CLEAR[]  CC_PROGMEM = "(log cleared)";

static const char P_LOG_BOOT[]   CC_PROGMEM = "System boot";
static const char P_LOG_READY[]  CC_PROGMEM = "mcurses ready";
static const char P_LOG_CMD[]    CC_PROGMEM = "Command: ";

/* =========================================================================
 * Tiny helpers
 * ========================================================================= */

/** Keep one decimal converter for the dashboard and the command line. */
static CC_NO_INLINE void put_u32(mcurses_t *scr, uint32_t v)
{
  char buf[11], *p = buf + sizeof(buf);
  *--p = 0;
  do {
    *--p = '0' + v % 10;
    v /= 10;
  } while (v);
  addstr_ex(scr, p);
}

static CC_NO_INLINE void put_heap_gap(mcurses_t *scr)
{
  int32_t gap = free_mem();
  if (gap == FREE_MEM_UNAVAILABLE)
    addstr_P_ex(scr, PSTR("n/a"));
  else {
    put_u32(scr, (uint32_t)gap);
    addstr_P_ex(scr, PSTR(" B"));
  }
}

/* =========================================================================
 * Dashboard drawing helpers
 * ========================================================================= */

static CC_NO_INLINE void draw_bar(mcurses_t *scr, uint8_t row, uint_fast16_t attr,
                                  const char *label)
{
  move_ex(scr, row, 0);
  attrset_ex(scr, attr);
  addstr_P_ex(scr, label);
  uint8_t len = (uint8_t)strlen_P(label);
  while (len++ < SCR_COLS)
    addch_ex(scr, ' ');
}

static void draw_stats_labels(mcurses_t *scr)
{
  attrset_ex(scr, MCURSES_ATTR_BOLD | MCURSES_FG_CYAN);
  move_ex(scr, 2, 0);  addstr_P_ex(scr, P_STATS);
  attrset_ex(scr, MCURSES_ATTR_NORMAL);
  move_ex(scr, 4, 0);  addstr_P_ex(scr, P_UPTIME);
  move_ex(scr, 5, 0);  addstr_P_ex(scr, P_SRAM);
  move_ex(scr, 6, 0);  addstr_P_ex(scr, P_ERRS);
}

static void draw_prompt(mcurses_t *scr)
{
  attrset_ex(scr, MCURSES_ATTR_BOLD | MCURSES_FG_CYAN);
  move_ex(scr, 9, 0);  addstr_P_ex(scr, P_LOGHEAD);
  attrset_ex(scr, MCURSES_ATTR_BOLD);
  move_ex(scr, INPUT_ROW, 0);
  addstr_P_ex(scr, P_PROMPT);
  attrset_ex(scr, MCURSES_ATTR_NORMAL);
}

static void park_cursor(mcurses_t *scr)
{
  move_ex(scr, INPUT_ROW, INPUT_COL);
  curs_set_ex(scr, 1);
  refresh_ex(scr);
}

static void draw_stats_values(mcurses_t *scr, dashboard_t *self)
{

  attrset_ex(scr, MCURSES_ATTR_BOLD | MCURSES_FG_GREEN);

  move_ex(scr, 4, 12);
  put_u32(scr, self->uptime_s);
  addstr_ex(scr, "s   ");  /* trailing spaces clear old digits */

  move_ex(scr, 5, 12);
  put_heap_gap(scr);
  clrtoeol_ex(scr);

  move_ex(scr, 6, 12);
  put_u32(scr, rx_error_count);
  addstr_ex(scr, "   ");

  attrset_ex(scr, MCURSES_ATTR_NORMAL);
}

/**
 * Append one line to the event log scroll region.
 * The region (rows LOG_TOP..LOG_BOT) scrolls up automatically when full.
 */
static CC_NO_INLINE void log_begin(mcurses_t *scr, dashboard_t *self, const char *msg_P)
{
  /* Activate scroll region and move to its bottom row */
  setscrreg_ex(scr, LOG_TOP, LOG_BOT);
  move_ex(scr, LOG_BOT, 0);

  /* Scroll up to create a blank line at the bottom */
  scroll_ex(scr);

  /* Write log entry number + message */
  attrset_ex(scr, MCURSES_FG_YELLOW);
  addch_ex(scr, '[');
  put_u32(scr, self->log_line++);
  addch_ex(scr, ']');
  addch_ex(scr, ' ');

  attrset_ex(scr, MCURSES_ATTR_NORMAL);
  addstr_P_ex(scr, msg_P);
}

static CC_NO_INLINE void log_end(mcurses_t *scr)
{
  clrtoeol_ex(scr); /* clear rest of line */

  /* Reset scroll region to full screen so other drawing isn't clipped */
  setscrreg_ex(scr, 0, SCR_ROWS - 1);
}

/* =========================================================================
 * PROCESS: dashboard
 * =========================================================================
 *
 * Keep a single writer while the UART drains. Each group between waits
 * fits the existing TX pipe, including cursor and attribute escapes.
 * loop() polls us again when the pipe is empty. No wait spins here.
 */
#define WAIT_FOR_TX() do {              \
  self->waiting = 1;                   \
  PROCESS_WAIT_UNTIL(!self->waiting);  \
} while (0)

PROCESS_THREAD(dashboard, ev, data)
{
  dashboard_t *self = PROCESS_SELF(dashboard);
  mcurses_t *scr = &self->scr;

  PROCESS_BEGIN();

  PROCESS_SET_PIPEOUT(&tx_pipe);
  mcurses_init(scr, &tx_pipe, &rx_pipe, SCR_ROWS, SCR_COLS);
  initscr_ex(scr);
  curs_set_ex(scr, 0);

  WAIT_FOR_TX();
  draw_bar(scr, 0, MCURSES_ATTR_REVERSE | MCURSES_ATTR_BOLD, P_TITLE);
  WAIT_FOR_TX();
  draw_bar(scr, SCR_ROWS - 1, MCURSES_ATTR_REVERSE, P_STATUS);
  WAIT_FOR_TX();
  draw_stats_labels(scr);
  WAIT_FOR_TX();
  draw_prompt(scr);

  // Three rules, four chunks each. Split only between UTF-8 characters.
  for (self->step = 0; self->step < 12; ++self->step) {
    WAIT_FOR_TX();
    if (self->step % 4 == 0)
      move_ex(scr, self->step == 0 ? 3 : self->step == 4 ? 10 : 20, 0);
    addstr_P_ex(scr, P_SEP);
  }
  WAIT_FOR_TX();
  log_begin(scr, self, P_LOG_BOOT);
  log_end(scr);
  WAIT_FOR_TX();
  log_begin(scr, self, P_LOG_READY);
  log_end(scr);
  self->dirty = 1;

  while (1) {
    WAIT_FOR_TX();
    PROCESS_WAIT_UNTIL(self->dirty || cmdline_proc.command);
    WAIT_FOR_TX();  // finish any key echo
    curs_set_ex(scr, 0);
    if (self->dirty) {
      self->dirty = 0;
      draw_stats_values(scr, self);
    } else {
      log_begin(scr, self, P_LOG_CMD);
      WAIT_FOR_TX();
      addstr_ex(scr, cmdline_proc.command);
      log_end(scr);
      WAIT_FOR_TX();
      move_ex(scr, 22, 0);
      clrtoeol_ex(scr);
      attrset_ex(scr, MCURSES_FG_GREEN | MCURSES_ATTR_BOLD);
      if (strcmp_P(cmdline_proc.command, PSTR("help")) == 0) {
        addstr_P_ex(scr, P_CMD_HELP);
      } else if (strcmp_P(cmdline_proc.command, PSTR("clear")) == 0) {
        for (self->step = LOG_TOP; self->step <= LOG_BOT; ++self->step) {
          WAIT_FOR_TX();
          move_ex(scr, self->step, 0);
          clrtoeol_ex(scr);
        }
        WAIT_FOR_TX();
        move_ex(scr, 22, 0);
        self->log_line = 0;
        addstr_P_ex(scr, P_CMD_CLEAR);
      } else if (strcmp_P(cmdline_proc.command, PSTR("sram")) == 0) {
        addstr_P_ex(scr, P_CMD_SRAM);
        put_heap_gap(scr);
      } else if (strcmp_P(cmdline_proc.command, PSTR("reset")) == 0) {
        attrset_ex(scr, MCURSES_ATTR_BOLD | MCURSES_FG_RED);
        addstr_P_ex(scr, P_CMD_RESET);
        endwin_ex(scr);
        refresh_ex(scr);
#ifdef __AVR__
        void (*reset_fn)(void) = NULL;
        reset_fn(); /* jump to address 0 – soft reset on AVR */
#endif

      } else {
        attrset_ex(scr, MCURSES_FG_RED);
        addstr_P_ex(scr, P_CMD_UNKNOWN);
      }

      if (cmdline_proc.command == cmdline_proc.buf)
        cmdline_proc.buf[0] = '\0';
      cmdline_proc.command = NULL;
      attrset_ex(scr, MCURSES_ATTR_NORMAL);
    }
    park_cursor(scr);
  }
  PROCESS_END();
}
#undef WAIT_FOR_TX

/* Read at most one key per poll. The dashboard owns the command string
 * until its response has been queued. Further bytes stay in the RX pipe. */
PROCESS_THREAD(cmdline, ev, data)
{
  cmdline_t *self = PROCESS_SELF(cmdline);

  /* Borrow the screen from the dashboard – valid because dashboard_proc
   * is a static instance that outlives everything. */
  mcurses_t *scr = &dashboard_proc.scr;

  PROCESS_BEGIN();

  PROCESS_SET_PIPEIN(&rx_pipe);
  PROCESS_SET_PIPEOUT(&tx_pipe);

  self->buf[0] = '\0';

  /* Enable nodelay: getch_ex returns KEY_ERR immediately when pipe empty */
  nodelay_ex(scr, MCURSES_NODELAY_ON);

  while (1) {
    PROCESS_WAIT_EVENT_UNTIL(ev == PROCESS_EVENT_POLL);
    uint_fast8_t ch = getch_ex(scr);
    if (ch == MCURSES_KEY_ERR)
      continue;

    if (ch == KEY_ESCAPE) {
      endwin_ex(scr);
      process_destroy(&dashboard_proc.base);
      process_destroy(&cmdline_proc.base);
      break;
    }

    if (ch == KEY_ENTER || ch == '\r') {
      if (self->buf[0])
        self->command = self->buf;
      move_ex(scr, INPUT_ROW, INPUT_COL);
      clrtoeol_ex(scr);
      continue;
    }

    if (ch == KEY_BACKSPACE || ch == KEY_DELETE || ch == '\b') {
      uint8_t len = (uint8_t)strlen(self->buf);
      if (len > 0) {
        self->buf[len - 1] = '\0';
        /* Erase one character on screen */
        move_ex(scr, INPUT_ROW, (uint8_t)(INPUT_COL + len - 1));
        addch_ex(scr, ' ');
        move_ex(scr, INPUT_ROW, (uint8_t)(INPUT_COL + len - 1));
      }
      continue;
    }

    /* Printable ASCII – echo and buffer */
    if (ch >= 0x20u && ch < 0x7Fu) {
      uint8_t len = (uint8_t)strlen(self->buf);
      if (len < INPUT_MAXLEN) {
        self->buf[len]     = (char)ch;
        self->buf[len + 1] = '\0';
        /* Echo at the correct column */
        move_ex(scr, INPUT_ROW, (uint8_t)(INPUT_COL + len));
        attrset_ex(scr, MCURSES_ATTR_BOLD);
        addch_ex(scr, ch);
        attrset_ex(scr, MCURSES_ATTR_NORMAL);
      }
      continue;
    }

    if (ch == KEY_UP)   self->command = "[UP]";
    if (ch == KEY_DOWN) self->command = "[DOWN]";
  }
  PROCESS_END();
}

/* =========================================================================
 * setup / loop
 * ========================================================================= */

void setup(void)
{
  protoduino_start();

  /* Pipes */
  ipc_pipe_init(&tx_pipe, tx_buf, sizeof(tx_buf), tx_wake_cb,        NULL);
  ipc_pipe_init(&rx_pipe, rx_buf, sizeof(rx_buf), NULL,              NULL);

  /* UART callbacks */
  uart0_on_rx_complete(on_rx_byte);
  uart0_on_rx_error(on_rx_error);
  uart0_on_tx_complete(on_tx_complete);
  uart0_open(UART_BAUD_9600);

  /* Start processes – dashboard must start first (it owns mcurses_t) */
  process_new(&process_type_dashboard, &dashboard_proc);
  process_new(&process_type_cmdline, &cmdline_proc);
}

void loop(void)
{
  // Unsigned elapsed time survives counter wrap. Staying in microseconds
  // avoids a 64-bit divide in the Pico SDK implementation of millis().
  static uint32_t last;
  if ((uint32_t)(micros() - last) >= 1000000UL) {
    last += 1000000UL;
    ++dashboard_proc.uptime_s;
    dashboard_proc.dirty = 1;
  }
  // Nothing writes into the command buffer during a dashboard update.
  // Reserve room for cursor movement, attributes and echo for one key.
  if (dashboard_proc.waiting) {
    if (ipc_pipe_available(&tx_pipe) == 0) {
      dashboard_proc.waiting = 0;
      process_poll(&dashboard_proc.base);
    }
  } else if (cmdline_proc.command || dashboard_proc.dirty) {
    process_poll(&dashboard_proc.base);
  } else if (ipc_pipe_available(&rx_pipe) && ipc_pipe_space(&tx_pipe) >= 32) {
    process_poll(&cmdline_proc.base);
  }
  process_run();
}
