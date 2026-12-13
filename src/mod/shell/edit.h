/* Optional editing state belongs to this console. History lives outside
 * the AVR process descriptor so a sketch can choose its own ring depth. */
#ifndef SHELL_CONF_HISTORY
#define SHELL_CONF_HISTORY 0
#endif
#ifndef SHELL_CONF_COMPLETION
#define SHELL_CONF_COMPLETION 0
#endif
#ifndef SHELL_CONF_EDIT
#define SHELL_CONF_EDIT (SHELL_CONF_HISTORY || SHELL_CONF_COMPLETION)
#endif
#if SHELL_CONF_HISTORY < 0 || SHELL_CONF_HISTORY > 254
#error "SHELL_CONF_HISTORY counts 0..254 previous lines"
#endif
#if !SHELL_CONF_EDIT && (SHELL_CONF_HISTORY || SHELL_CONF_COMPLETION)
#error "History and completion require SHELL_CONF_EDIT"
#endif
#if SHELL_CONF_EDIT
#include <lib/text/utf8_feed.h>
#if SHELL_CONF_HISTORY
typedef struct {
  char lines[SHELL_CONF_HISTORY + 1][SHELL_CONF_LINE];
  uint8_t head, count, back;
} shell_history_t;
#define SHELL_HISTORY_FIELD shell_history_t *history;
#else
#define SHELL_HISTORY_FIELD
#endif
#define SHELL_EDIT_FIELDS uint8_t cursor, escape; utf8_validator_t input; SHELL_HISTORY_FIELD
#else
#define SHELL_EDIT_FIELDS
#endif
