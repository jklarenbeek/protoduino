/* A configurable shell with two independently named sources.
 * At 9600 baud, enter
 *   help ticker
 *   run ticker slow 1000
 *   ticker fast 100 | upper | serial:0
 *   show fast
 *   set fast 250
 *   ipc
 *   kill fast
 *   kill upper
 */
#include <protoduino.h>
#include <sys/process.h>
#include <sys/process/serial.h>
#include <sys/tick.h>
#include <sys/idle.h>
#ifndef SHELL_CONF_LINE
#define SHELL_CONF_LINE 56
#endif
#ifndef SHELL_CONF_NAMES
#define SHELL_CONF_NAMES 1
#endif
#ifndef SHELL_CONF_ARGS
#define SHELL_CONF_ARGS 1
#endif
#ifndef SHELL_CONF_INSTANCES
#define SHELL_CONF_INSTANCES SHELL_CONF_ARGS
#endif
#ifndef SHELL_CONF_PIPELINES
#define SHELL_CONF_PIPELINES 1
#endif
#ifndef SHELL_CONF_HELP
#define SHELL_CONF_HELP 1
#endif
#ifndef SHELL_CONF_SETTINGS
#define SHELL_CONF_SETTINGS SHELL_CONF_ARGS
#endif
#if defined(__AVR__) && !defined(SHELL_CONF_STORAGE)
#define SHELL_CONF_STORAGE SHELL_CONF_SETTINGS
#define SHELL_CONF_EEPROM_AT 64
#define SHELL_CONF_PRESETS 2
#endif
#ifndef SHELL_CONF_SCRIPTING
#define SHELL_CONF_SCRIPTING SHELL_CONF_INSTANCES
#endif
#ifndef SHELL_CONF_SCRIPT
#define SHELL_CONF_SCRIPT "run ticker demo 1000\nset demo 500\nshow demo\n"
#endif
#ifndef SHELL_CONF_HISTORY
#define SHELL_CONF_HISTORY 2
#endif
#ifndef SHELL_CONF_COMPLETION
#define SHELL_CONF_COMPLETION 1
#endif
#define TICKER_CONF_RUNTIME SHELL_CONF_ARGS
#include <mod/ticker.h>
#include <mod/upper.h>
#include <mod/smooth.h>
#include <mod/curve.h>
#include <mod/shell.h>
#include <mod/shell/bindings.h>

PROCESS_INSTANCE(shell, console);
#if SHELL_CONF_HISTORY
static shell_history_t history;
#endif
PROCESS_INSTANCE(ticker, a);
PROCESS_INSTANCE(ticker, b);
PROCESS_INSTANCE(upper, upper_filter);
PROCESS_INSTANCE(smooth, average_filter);
PROCESS_INSTANCE(curve, mapper);

#if SHELL_CONF_HELP
static const char ticker_help[] CC_PROGMEM = "ticker [@name] [ms 1..65535]\r\n";
static const char upper_help[] CC_PROGMEM = "upper (no arguments)\r\n";
static const char smooth_help[] CC_PROGMEM = "smooth [shift 1..8]\r\n";
static const char curve_help[] CC_PROGMEM = "curve lo hi min max (0..255, lo<hi, min<=max)\r\n";
#endif
#if SHELL_CONF_ARGS
static shell_slot_t left_args, right_args, smooth_args, curve_args;
#endif
SHELL_MODULES_BEGIN
#if SHELL_CONF_ARGS
  SHELL_MODULE_ARGS_HELP(ticker, a, left_args, shell_ticker, ticker_help)
  SHELL_MODULE_ARGS_HELP(ticker, b, right_args, shell_ticker, ticker_help)
  SHELL_MODULE_ARGS_HELP(smooth, average_filter, smooth_args, shell_smooth, smooth_help)
  SHELL_MODULE_ARGS_HELP(curve, mapper, curve_args, shell_curve, curve_help)
#else
  SHELL_MODULE(ticker, a)
  SHELL_MODULE(smooth, average_filter)
#endif
  SHELL_MODULE_HELP(upper, upper_filter, upper_help)
SHELL_MODULES_END

void setup(void)
{
  process_init(&console.base);
  process_new(&process_type_serial_process0, &serial_process0_proc);
  serial_process0_proc.baud = 115200;
  process_new(&process_type_shell, &console);
#if SHELL_CONF_HISTORY
  console.history = &history;
#endif
}

void loop(void) { process_loop(); }
