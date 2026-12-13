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
#if SHELL_CONF_INSTANCES
      if (p->state != PROCESS_STATE_NONE) continue;
#endif
      *id = i + SHELL_SLOTS;
      return true;
    }
  }
#endif
  return false;
}

#if SHELL_CONF_INSTANCES
/* Prefer valid plain arguments. An explicit @name also works when a
 * module accepts arbitrary text, or when using the default arguments. */
static bool shell_named_args(const process_type_t *type, shell_slot_t *slot,
                             shell_config_fn configure, const char *args)
{
  slot->alias[0] = 0;
  if (*args != '@' && shell_parse_args(&slot->args, slot->text, sizeof(slot->text), args)
      && (!configure || configure(NULL, &slot->args))) {
    const char *name = (const char *)pgm_read_ptr(&type->name);
    for (struct process *p = process_next(NULL); p; p = process_next(p))
      if (p->name == name && !shell_alias(p)) return false;
    return true;
  }
  bool explicit_name = *args == '@';
  if (explicit_name) ++args;
  uint8_t n = 0;
  while (args[n] && args[n] != ' ') {
    char c = args[n];
    if (n >= sizeof(slot->alias) - 1 ||
        !((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
          c == '_' || (n && ((c >= '0' && c <= '9') || c == '-')))) return false;
    ++n;
  }
  if (!n || shell_lookup(args, n) || process_lookup_n(args, n)) return false;
  for (uint8_t i = 0; i < shell_module_count; ++i) {
    struct process *p;
    const process_type_t *t = shell_module(i, &p);
    const char *name = (const char *)pgm_read_ptr(&t->name);
    if (name && strlen_P(name) == n && !strncmp_P(args, name, n)) return false;
  }
  if (!shell_parse_args(&slot->args, slot->text, sizeof(slot->text), args + n)
      || (!explicit_name && !slot->args.argc)
      || (configure && !configure(NULL, &slot->args))) return false;
  memcpy(slot->alias, args, n);
  slot->alias[n] = 0;
  return true;
}
#endif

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
  shell_slot_t *slot = shell_slot(index);
  if (slot) {
    shell_config_fn configure = shell_config(index);
#if SHELL_CONF_INSTANCES
    if (!shell_named_args(type, slot, configure, args)) return false;
#else
    if (!shell_parse_args(&slot->args, slot->text, sizeof(slot->text), args) ||
        (configure && !configure(NULL, &slot->args))) return false;
#endif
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
