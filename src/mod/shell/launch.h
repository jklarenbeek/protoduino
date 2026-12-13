/* Private to mod/shell.h. Numeric indices include installed flash slots. */
static bool shell_id(const char *word, uint8_t len, uint8_t *id)
{
  uint16_t n;
  if (!len) return false;
  if (*word >= '0' && *word <= '9') {
    if (!shell_uint(word, len, &n) || n >= SHELL_SLOTS + shell_module_count)
      return false;
    *id = (uint8_t)n;
    return true;
  }
#if SHELL_CONF_NAMES
  for (uint8_t i = 0; i < shell_module_count; ++i) {
    struct process *p;
    const process_type_t *type = shell_module(i, &p);
    const char *name = (const char *)pgm_read_ptr(&type->name);
    if (name && strlen_P(name) == len && !strncmp_P(word, name, len)) {
      *id = i + SHELL_SLOTS;
      return true;
    }
  }
#endif
  return false;
}

static bool shell_launch(uint8_t id, const char *args)
{
#if SHELL_SLOTS
  if (id < SHELL_SLOTS)
    return !*args && module_is_installed(id) && module_start(id) != NULL;
#endif
  uint8_t index = id - SHELL_SLOTS;
  struct process *p;
  const process_type_t *type = shell_module(index, &p);
  if (p->state != PROCESS_STATE_NONE) return false;
#if SHELL_CONF_ARGS
  const shell_module_t *m = &shell_modules[index];
  shell_slot_t *slot = (shell_slot_t *)pgm_read_ptr(&m->slot);
  if (slot) {
    shell_config_fn configure = (shell_config_fn)pgm_read_ptr(&m->configure);
    if (!shell_parse_args(&slot->args, slot->text, sizeof(slot->text), args) ||
        (configure && !configure(NULL, &slot->args))) return false;
    if (!process_new_args(type, p, &slot->args)) return false;
    if (configure && !configure(p, &slot->args)) {
      process_destroy(p);
      return false;
    }
    return true;
  }
#endif
  return !*args && process_new(type, p) != NULL;
}
