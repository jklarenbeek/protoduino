/* Extended commands always require their full spelling. */
#define SHELL_MATCH(word, n, literal) \
  ((n) == sizeof(literal) - 1 && !strncmp_P(word, PSTR(literal), sizeof(literal) - 1))

#if SHELL_CONF_SETTINGS && !SHELL_CONF_READONLY
#define SHELL_SAY_VALUES 'v'
static shell_slot_t *shell_live(struct process *p, uint8_t *index)
{
  if (!p || (p->state != PROCESS_STATE_CALLED && p->state != PROCESS_STATE_PAUSED))
    return NULL;
#if PROCESS_CONF_CORES > 1
  if (p->core != PROCESS_CORE()) return NULL;
#endif
  *index = shell_index(p);
  return *index == UINT8_MAX ? NULL : shell_slot(*index);
}

/* Parse in the command buffer. The process keeps its previous settings
 * and pointers until the complete replacement passes validation. */
static bool shell_set(uint8_t i, struct process *p, shell_slot_t *slot, char *args)
{
  process_args_t next;
  shell_config_fn apply = shell_config(i);
  if (!apply || !shell_parse_args(&next, args, sizeof(slot->text), args)
      || !apply(NULL, &next) || !apply(p, &next)) return false;
  char *dst = slot->text;
  slot->args.argc = next.argc;
  for (uint8_t k = 0; k < next.argc; ++k) {
    const char *value = (const char *)next.argv[k];
    size_t bytes = strlen(value) + 1;
    memcpy(dst, value, bytes);
    slot->args.argv[k] = dst;
    dst += bytes;
  }
  return true;
}

/* Re-quote only when necessary. Never emit a truncated configuration. */
static bool shell_format(char *line, size_t cap, const process_args_t *a)
{
  size_t used = 0;
  for (uint8_t i = 0; i < a->argc; ++i) {
    const char *arg = (const char *)a->argv[i];
    bool quote = !*arg;
    for (const char *v = arg; *v; ++v)
      if (*v == ' ' || *v == '|' || *v == '\'') quote = true;
    if (used + 2 >= cap) return false;
    if (i) line[used++] = ' ';
    if (quote) line[used++] = '"';
    while (*arg) {
      if (used + 2 >= cap) return false;
      if (*arg == '"' || *arg == '\\') line[used++] = '\\';
      line[used++] = *arg++;
    }
    if (quote) line[used++] = '"';
  }
  if (used >= cap) return false;
  line[used] = 0;
  return true;
}
#endif

#if SHELL_CONF_HELP
static const char *shell_usage(const char *word, uint8_t n)
{
  uint16_t number = 0;
  bool numeric = shell_uint(word, n, &number);
  for (uint8_t i = 0; i < shell_module_count; ++i) {
    struct process *p;
    const process_type_t *type = shell_module(i, &p);
    const char *name = (const char *)pgm_read_ptr(&type->name);
    if ((numeric && number == i + SHELL_SLOTS) ||
        (name && strlen_P(name) == n && !strncmp_P(word, name, n)))
      return (const char *)pgm_read_ptr(&shell_modules[i].usage);
  }
  return NULL;
}
#endif

#ifdef SHELL_SAY_NV
#include "storage.h"
#endif

static inline bool shell_extended(process_shell_t *s)
{
  const char *word;
  uint8_t n = shell_word(s, 0, &word);
  (void)n;
#if SHELL_SCRIPTS && defined(SHELL_CONF_SCRIPT)
  if (SHELL_MATCH(word, n, "script")) {
    if (s->script || shell_word(s, 1, &word)) s->list = SHELL_SAY_NO;
    else {
      s->script = shell_script;
      s->list = SHELL_SAY_PROMPT;
    }
    return true;
  }
#endif
#ifdef SHELL_SAY_NV
  bool save = SHELL_MATCH(word, n, "save");
  if (save || SHELL_MATCH(word, n, "load")) {
    s->list = shell_preset(s, save) ? SHELL_SAY_NV : SHELL_SAY_NO;
    return true;
  }
#endif
#if SHELL_CONF_HELP
  if (SHELL_MATCH(word, n, "help") && (n = shell_word(s, 1, &word))) {
    s->text = shell_usage(word, n);
    s->list = s->text && !shell_word(s, 2, &word) ? SHELL_SAY_HELP : SHELL_SAY_NO;
    return true;
  }
#endif
#if SHELL_CONF_SETTINGS && !SHELL_CONF_READONLY
  bool set = SHELL_MATCH(word, n, "set");
  if (set || SHELL_MATCH(word, n, "show")) {
    struct process *p = shell_process(s, 1);
    uint8_t i;
    shell_slot_t *slot = shell_live(p, &i);
    s->list = SHELL_SAY_NO;
    if (!slot) return true;
    shell_word(s, 2, &word);
    if (set) {
      if (shell_set(i, p, slot, (char *)word)) s->list = SHELL_SAY_OK;
    } else if (!*word && shell_format(s->line, sizeof(s->line) - 1, &slot->args))
      s->list = SHELL_SAY_VALUES;
    return true;
  }
#endif
  return false;
}
