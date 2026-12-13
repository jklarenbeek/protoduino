#if SHELL_CONF_HISTORY
static void shell_remember(process_shell_t *s)
{
  shell_history_t *h = s->history;
  if (!h) return;
  h->back = 0;
  if (!s->len) return;
  memcpy(h->lines[h->head], s->line, s->len + 1);
  h->head = (h->head + 1) % SHELL_CONF_HISTORY;
  if (h->count < SHELL_CONF_HISTORY) ++h->count;
}

static void shell_recall(process_shell_t *s, bool older)
{
  shell_history_t *h = s->history;
  if (!h) return;
  if (older) {
    if (h->back == h->count) return;
    if (!h->back) {
      memcpy(h->lines[SHELL_CONF_HISTORY], s->line, s->len);
      h->lines[SHELL_CONF_HISTORY][s->len] = 0;
    }
    ++h->back;
  } else {
    if (!h->back) return;
    --h->back;
  }
  uint8_t i = h->back ? (h->head + SHELL_CONF_HISTORY - h->back) % SHELL_CONF_HISTORY :
                         SHELL_CONF_HISTORY;
  s->len = s->cursor = strlen(h->lines[i]);
  memcpy(s->line, h->lines[i], s->len);
}
#endif

#if SHELL_CONF_COMPLETION
static void shell_complete(process_shell_t *s)
{
  uint8_t from = s->cursor;
  while (from && s->line[from - 1] != ' ' && s->line[from - 1] != '|') --from;
  uint8_t prefix = s->cursor - from;
  if (!prefix || (s->cursor < s->len && s->line[s->cursor] != ' ')) return;
  const char *entry = shell_help, *match = NULL;
  uint8_t common = 0, i = 0;
  for (;;) {
    size_t n = 0;
    const char *candidate;
    if (!from && pgm_read_byte(entry) > ' ') {
      candidate = entry;
      while (pgm_read_byte(entry) > ' ') { ++entry; ++n; }
      if (pgm_read_byte(entry) == ' ') ++entry;
    } else {
      if (i == shell_module_count || (!from && !SHELL_CHAINS)) break;
      struct process *p;
      const process_type_t *type = shell_module(i++, &p);
      candidate = (const char *)pgm_read_ptr(&type->name);
      if (!candidate) continue;
      n = strlen_P(candidate);
    }
    if (n < prefix || n >= SHELL_CONF_LINE ||
        strncmp_P(s->line + from, candidate, prefix)) continue;
    if (!match) { match = candidate; common = n; }
    else {
      uint8_t k = prefix;
      while (k < common && k < n && pgm_read_byte(match + k) == pgm_read_byte(candidate + k)) ++k;
      common = k;
    }
  }
  if (!match) return;
  while (common > prefix && (pgm_read_byte(match + common) & 0xc0) == 0x80) --common;
  uint8_t add = common - prefix;
  if (!add || s->len + add >= sizeof(s->line)) return;
  memmove(s->line + s->cursor + add, s->line + s->cursor, s->len - s->cursor);
  for (uint8_t k = 0; k < add; ++k)
    s->line[s->cursor++] = pgm_read_byte(match + prefix + k);
  s->len += add;
}
#endif

static uint8_t shell_prev(const char *text, uint8_t pos)
{
  if (pos) --pos;
  while (pos && (text[pos] & 0xc0) == 0x80) --pos;
  return pos;
}

static uint8_t shell_next(const process_shell_t *s)
{
  uint8_t pos = s->cursor;
  if (pos < s->len) ++pos;
  while (pos < s->len && (s->line[pos] & 0xc0) == 0x80) ++pos;
  return pos;
}

static void shell_edit(process_shell_t *s, uint8_t c)
{
  uint8_t left = s->cursor, right = left;
  if (s->input.need && c < 0x80) {
    s->len = UINT8_MAX;
    return;
  }
  if (s->escape) {
    uint8_t esc = s->escape;
    s->escape = 0;
    if (esc == 1) {
      if (c == '[' || c == 'O') s->escape = 2;
      return;
    }
    if (esc == 3 && c == '~') right = shell_next(s);
    else if (c == '3') { s->escape = 3; return; }
    else if (c == 'D') s->cursor = shell_prev(s->line, left);
    else if (c == 'C') s->cursor = shell_next(s);
    else if (c == 'H') s->cursor = 0;
    else if (c == 'F') s->cursor = s->len;
#if SHELL_CONF_HISTORY
    else if (c == 'A' || c == 'B') shell_recall(s, c == 'A');
#endif
  } else if (c == 27) { s->escape = 1; return; }
  else if (c == 8 || c == 127) left = shell_prev(s->line, left);
#if SHELL_CONF_COMPLETION
  else if (c == '\t') shell_complete(s);
#endif
  else if (c == 1) s->cursor = 0;
  else if (c == 5) s->cursor = s->len;
  else if (c == 21) s->cursor = s->len = 0;
  else {
    if (c < ' ' || s->len == sizeof(s->line) - 1 ||
        utf8_validate_byte(&s->input, c) == UTF8_RET_CORRUPT) {
      s->len = UINT8_MAX;
      return;
    }
    memmove(s->line + left + 1, s->line + left, s->len - left);
    s->line[s->cursor++] = (char)c;
    ++s->len;
    if (s->cursor == s->len) {
#if SHELL_CONF_ECHO
      shell_put(s, c);
#endif
      return;
    }
    if (s->input.need) return;
  }
  if (left < right) {
    memmove(s->line + left, s->line + right, s->len - right);
    s->len -= right - left;
    s->cursor = left;
  }
#if SHELL_CONF_ECHO
  shell_text(s, PSTR("\r> "));
  s->list = 'E';
#endif
}

#if SHELL_CONF_ECHO
/* Replay the prefix to position the cursor using the terminal's own glyph
 * widths. Three writes keep even a completely full line within out[]. */
static void shell_redraw(process_shell_t *s, uint8_t state)
{
  if (state == 'K') {
    shell_text(s, PSTR("\x1b[K"));
    if (s->cursor < s->len) {
      shell_text(s, PSTR("\r> "));
      s->list = 'R';
    } else s->list = SHELL_SAY_NOTHING;
  } else {
    s->n = state == 'E' ? s->len : s->cursor;
    memcpy(s->out, s->line, s->n);
    s->list = state == 'E' ? 'K' : SHELL_SAY_NOTHING;
  }
}
#endif
