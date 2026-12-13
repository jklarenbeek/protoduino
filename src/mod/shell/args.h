#ifndef PROTODUINO_SHELL_ARGS_H
#define PROTODUINO_SHELL_ARGS_H

#include <sys/process.h>
#include <string.h>

/* Parse the entire token. In particular 10x, -1 and 65536 are errors. */
static inline bool shell_uint(const char *p, size_t n, uint16_t *value)
{
  uint16_t v = 0;
  if (!p || !n) return false;
  while (n--) {
    uint8_t digit = (uint8_t)(*p++ - '0');
    if (digit > 9 || v > 6553 || (v == 6553 && digit > 5)) return false;
    v = v * 10 + digit;
  }
  *value = v;
  return true;
}

static inline bool shell_arg_uint(const process_args_t *a, uint8_t i,
                                  uint16_t min, uint16_t max, uint16_t *value)
{
  if (!a || i >= a->argc || !a->argv[i]) return false;
  const char *p = (const char *)a->argv[i];
  uint16_t v;
  if (!shell_uint(p, strlen(p), &v) || v < min || v > max) return false;
  *value = v;
  return true;
}

/* The caller owns text and the pointer vector. Quotes group words.
 * Copy into final storage only once, preserving UTF-8 bytes. */
static inline bool shell_parse_args(process_args_t *a, char *text, size_t size,
                                    const char *input)
{
  a->argc = 0;
  while (*input) {
    if (*input == ' ') { ++input; continue; }
    if (a->argc >= PROCESS_CONF_MAX_ARGS || !size) return false;
    a->argv[a->argc++] = text;
    char quote = 0;
    while (*input && (quote || *input != ' ')) {
      char c = *input++;
      if (c == '\\') {
        if (!*input) return false;
        c = *input++;
      } else if (quote && c == quote) {
        quote = 0;
        continue;
      } else if (!quote && (c == '\'' || c == '"')) {
        quote = c;
        continue;
      }
      if (size <= 1) return false;
      *text++ = c;
      --size;
    }
    if (quote) return false;
    while (*input == ' ') ++input; /* text may alias input */
    *text++ = 0;
    --size;
  }
  return true;
}
#endif
