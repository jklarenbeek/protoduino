/* One line owns a bounded prefix of newly launched writers. The final
 * reader may instead be an existing local endpoint, e.g. serial:0. */
static char *shell_separator(char *p)
{
  char quote = 0;
  for (; *p; ++p) {
    if (*p == '\\' && p[1]) ++p;
    else if (quote) { if (*p == quote) quote = 0; }
    else if (*p == '\'' || *p == '"') quote = *p;
    else if (*p == '|') return p;
  }
  return NULL;
}

static void shell_unwind(process_shell_t *s)
{
  while (s->owned) {
    struct process *p = s->stages[--s->owned];
    process_disconnect(p);
    process_destroy(p);
  }
  s->count = 0;
}

static bool shell_stage(process_shell_t *s, char *part, bool last)
{
  while (*part == ' ') ++part;
  uint8_t n = 0;
  while (part[n] && part[n] != ' ') ++n;
  if (!n || s->count == PROCESS_CONF_PIPELINES_MAX_STAGES) return false;
  char *args = part + n;
  while (*args == ' ') ++args;
  struct process *p = last && !*args ? shell_lookup(part, n) : NULL;
  if (p) {
    if (p == &s->base) return false;
#if PROCESS_CONF_CORES > 1
    if (p->core != PROCESS_CORE()) return false;
#endif
    for (uint8_t i = 0; i < s->count; ++i)
      if (s->stages[i] == p) return false;
  } else {
    uint8_t id;
    if (!shell_id(part, n, &id)) return false;
#if SHELL_SLOTS
    if (id < SHELL_SLOTS) return false;
#endif
    const process_type_t *type = shell_module(id - SHELL_SLOTS, &p);
    if (pgm_read_byte(&type->type) == PROCESS_TYPE_DEVICE || !shell_launch(id, args))
      return false;
    ++s->owned;
  }
  s->stages[s->count++] = p;
  return true;
}

static bool shell_chain_command(process_shell_t *s)
{
  const char *word;
  uint8_t n = shell_word(s, 0, &word);
  if ((n == 1 && *word == 'w') || (n == 5 && !strncmp_P(word, PSTR("write"), 5)))
    return false;
  char *part = s->line;
  char *bar = shell_separator(part);
  if (!bar) return false;
  if ((n == 1 && *word == 'r') || (n == 3 && !strncmp_P(word, PSTR("run"), 3)))
    part = (char *)word + n;
  s->count = s->owned = 0;
  for (;;) {
    if (bar) *bar = 0;
    if (!shell_stage(s, part, bar == NULL)) {
      shell_unwind(s);
      s->list = SHELL_SAY_NO;
      return true;
    }
    if (!bar) break;
    part = bar + 1;
    bar = shell_separator(part);
  }
  s->list = SHELL_SAY_CONNECT;
  return true;
}

/* A reader publishes its input pipe during INIT. The shell yields while
 * this is pending and connects downstream first, all in one turn. */
static void shell_link(process_shell_t *s)
{
  for (uint8_t i = 0; i < s->count; ++i) {
    const struct process *p = s->stages[i];
    if (p->state == PROCESS_STATE_INIT) return;
    if (p->state != PROCESS_STATE_CALLED || (i + 1 < s->count && p->has_pipeout))
      goto fail;
  }
  for (uint8_t i = s->count - 1; i; --i)
    if (!process_connect(s->stages[i-1], s->stages[i])) goto fail;
  s->list = SHELL_SAY_OK;
  s->owned = s->count = 0;
  return;
fail:
  shell_unwind(s);
  s->list = SHELL_SAY_NO;
}
