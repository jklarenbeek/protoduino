/*
 * 21-process-ncurses.ino  –  mcurses rendering and routing on protoduino
 * ======================================================================
 *
 * Demonstrates a completely asynchronous, non-blocking ncurses 
 * application running over the hardware UART using the OS pipelines. 
 * Supports multi-terminal rendering (newterm/set_term model).
 */

#include <protoduino.h>
#include <autostart.h>
#include <sys/process.h>
#include <sys/uart.h>
#include <sys/ipc.h>
#include <lib/text/vt_ncurses.h>
#include <lib/text/vterm.h>

static uint8_t msg_pool_buf[sizeof(ipc_msg_t) * 8];
static ipc_pool_t msg_pool;

static uint8_t   rx_buf[64];
static ipc_pipe_t rx_pipe;

static uint8_t   tx_buf[64];
static ipc_pipe_t tx_pipe;

static void on_rx_complete(uint_fast8_t ch)
{
  uint8_t b = (uint8_t)ch;
  ipc_pipe_write(&rx_pipe, &b, 1);
}

static void on_rx_error(uint_fast8_t err)
{
  (void)err;
  uart0_rx_clear_errors();
}

static int_fast16_t on_tx_complete(void)
{
  uint8_t data;
  return (ipc_pipe_read(&tx_pipe, &data, 1) > 0) ? (int_fast16_t)data : -1;
}

static void tx_wake_cb(void *ctx)
{
  (void)ctx;
  uart0_tx_enable_int();
}

/* User Application Process */

PROCESS(app, "app", 2);

static vt_cell_t ui_mem[40 * 10]; // 40x10 logical terminal constraint
static vt_window_t ui_win;
static vtncurses_process_t *term;

PROCESS_THREAD(app, ev, data)
{
  PROCESS_BEGIN();

  if (ev == PROCESS_EVENT_INIT) {
    // Set the target terminal to draw onto
    vt_ncurses_set_term(term);
    
    // Ncurses-style painting
    clear();
    mvaddstr(0, 0, "=== Protoduino Ncurses ===");
    mvaddstr(2, 0, "Type a key: ");
    refresh();
  } 
  else if (ev == EVENT_VT_KEY) {
    ipc_msg_t *msg = (ipc_msg_t*)data;
    vt_key_event_t *ke = (vt_key_event_t*)msg->argv;
    
    // Switch to our assigned terminal context
    vt_ncurses_set_term(term);
    
    if (ke->key == KEY_ENTER || ke->key == '\r') {
      // Just print a newline and text 
      mcurses_cury++;
      mvaddstr(mcurses_cury, 0, "Type a key: ");
    } 
    else if (ke->key == KEY_UP || ke->key == KEY_DOWN || ke->key == KEY_LEFT || ke->key == KEY_RIGHT) {
      mvaddstr(mcurses_cury + 1, 0, "Arrow key pressed!  ");
    }
    else if (ke->key < 0x7F) {
      // Safe ASCII echo
      addch(ke->key);
    }
    
    refresh();
    
    // Return message block to IPC pool safely
    ipc_msg_free_to_pool(&msg_pool, msg);
  }

  PROCESS_END();
}

void setup(void)
{
  protoduino_start();

  // 1. Initialize IPC resources
  ipc_pool_init(&msg_pool, msg_pool_buf, sizeof(ipc_msg_t), 8);

  // 2. Initialize ncurses multi-terminal subsystem
  // Allocates an ncurses rendering pipeline to our UI process
  term = vt_ncurses_newterm(&ui_win, 40, 10, ui_mem, 
                            &rx_pipe, &tx_pipe, 
                            &app.base, &msg_pool);

  // 3. Connect the UART pipeline to the terminal subsystem
  // Native waking is directed to term->base to wake the UI parser
  ipc_pipe_init(&rx_pipe, rx_buf, sizeof(rx_buf),
                process_ipc_wake, &term->base);
  ipc_pipe_init(&tx_pipe, tx_buf, sizeof(tx_buf),
                tx_wake_cb, NULL);

  // 4. Hook up hardware
  uart0_on_rx_complete(on_rx_complete);
  uart0_on_rx_error(on_rx_error);
  uart0_on_tx_complete(on_tx_complete);
  uart0_open(9600);
  
  // 5. Boot user process 
  // (The vtncurses_process was already booted recursively inside newterm)
  process_start(&app.base);
}

void loop(void)
{
  process_run();
}
