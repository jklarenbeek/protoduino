/* One byte per turn. Two copies of each preset, containing a commit
 * marker, generation, module number, sketch schema, arguments and CRC-8.
 * The newest complete copy remains untouched until its successor verifies. */
enum { SHELL_NV_FIRST, SHELL_NV_SECOND, SHELL_NV_WRITE, SHELL_NV_READ, SHELL_NV_VERIFY };

static uint8_t shell_crc(uint8_t crc, uint8_t byte)
{
  crc ^= byte;
  for (uint8_t i = 0; i < 8; ++i)
    crc = (uint8_t)((crc << 1) ^ ((crc & 128) ? 7 : 0));
  return crc;
}

static bool shell_preset(process_shell_t *s, bool save)
{
  const char *word;
  uint16_t preset = 0;
  if (shell_word(s, save ? 3 : 2, &word)) return false;
  uint8_t n = shell_word(s, save ? 2 : 1, &word);
  if (n && (!shell_uint(word, n, &preset) || preset >= SHELL_CONF_PRESETS)) return false;
  shell_nv_t *w = &s->nv;
  memset(w, 0, sizeof(*w));
  w->at = SHELL_CONF_EEPROM_AT + 2U * preset * SHELL_NV_BYTES;
  w->save = save;
  if (save) {
    shell_slot_t *slot = shell_live(shell_process(s, 1), &w->index);
    if (!slot) return false;
    memset(s->line, 0, sizeof(s->line));
    size_t off = 0;
#if SHELL_CONF_INSTANCES
    if (slot->alias[0]) {
      size_t len = strlen(slot->alias);
      if (len + 2 >= sizeof(s->line)) return false;
      s->line[off++] = '@';
      memcpy(s->line + off, slot->alias, len);
      off += len;
      s->line[off++] = ' ';
    }
#endif
    if (!shell_format(s->line + off, sizeof(s->line) - off, &slot->args)) return false;
  }
  return true;
}

static bool shell_restore(process_shell_t *s)
{
  uint8_t i = s->nv.index;
  if (i >= shell_module_count || !shell_slot(i) || s->line[sizeof(s->line)-1]) return false;
  struct process *p;
  shell_module(i, &p);
  if (p->state == PROCESS_STATE_NONE) return shell_launch(i + SHELL_SLOTS, s->line);
  shell_slot_t *slot = shell_live(p, &i);
  if (!slot) return false;
  char *args = s->line;
#if SHELL_CONF_INSTANCES
  if (*args == '@') {
    char *end = strchr(++args, ' ');
    if (!end || shell_lookup(args, (uint8_t)(end - args)) != p) return false;
    args = end + 1;
  } else if (slot->alias[0]) return false;
#endif
  return shell_set(i, p, slot, args);
}

static void shell_nv_step(process_shell_t *s)
{
  shell_nv_t *w = &s->nv;
  if (!SHELL_CONF_STORE_READY()) return;
  uint16_t pos = w->pos++;
  uint16_t at = w->at + pos;
  if (w->phase == SHELL_NV_WRITE) {
    if (pos == SHELL_NV_BYTES) {
      SHELL_CONF_STORE_WRITE(w->at, 0xa6);
      w->pos = 0;
      w->phase = SHELL_NV_VERIFY;
      return;
    }
    uint8_t byte = 0;
    if (!pos) w->crc = (uint8_t)SHELL_CONF_LINE;
    else if (pos == SHELL_NV_BYTES - 1) byte = w->crc;
    else {
      byte = pos == 1 ? w->newest : pos == 2 ? w->index :
             pos == 3 ? SHELL_CONF_SCHEMA : (uint8_t)s->line[pos - 4];
      w->crc = shell_crc(w->crc, byte);
    }
    SHELL_CONF_STORE_WRITE(at, byte);
    return;
  }

  uint8_t byte = SHELL_CONF_STORE_READ(at);
  if (!pos) {
    w->valid = byte == 0xa6;
    w->crc = (uint8_t)SHELL_CONF_LINE;
  } else if (pos < SHELL_NV_BYTES - 1) {
    w->crc = shell_crc(w->crc, byte);
    if (pos == 1) w->generation = byte;
    if (pos == 2 && w->phase == SHELL_NV_READ) w->index = byte;
    if (pos == 3 && byte != SHELL_CONF_SCHEMA) w->valid = false;
    if (pos >= 4 && w->phase == SHELL_NV_READ) s->line[pos - 4] = byte;
  } else {
    w->valid = w->valid && byte == w->crc;
    w->pos = 0;
    if (w->phase == SHELL_NV_READ || w->phase == SHELL_NV_VERIFY) {
      s->list = w->valid && w->generation == w->newest &&
                (w->save || shell_restore(s)) ? SHELL_SAY_OK : SHELL_SAY_NO;
      return;
    }
    if (w->valid && (!w->selected || (uint8_t)(w->generation - w->newest) == 1)) {
      w->selected = w->phase + 1;
      w->newest = w->generation;
    }
    if (w->phase == SHELL_NV_FIRST) {
      w->phase = SHELL_NV_SECOND;
      w->at += SHELL_NV_BYTES;
    } else if (w->save) {
      if (w->selected != 1) w->at -= SHELL_NV_BYTES;
      ++w->newest;
      w->phase = SHELL_NV_WRITE;
    } else if (w->selected) {
      if (w->selected == 1) w->at -= SHELL_NV_BYTES;
      w->phase = SHELL_NV_READ;
    } else s->list = SHELL_SAY_NO;
  }
}
