/* Shell names live in RAM. The process descriptor still names the type
 * in program memory, including on Harvard-architecture parts. */
#if SHELL_CONF_ARGS
static inline shell_slot_t *shell_slot(uint8_t i)
{
  return (shell_slot_t *)pgm_read_ptr(&shell_modules[i].slot);
}
static inline shell_config_fn shell_config(uint8_t i)
{
  return (shell_config_fn)pgm_read_ptr(&shell_modules[i].configure);
}
static inline uint8_t shell_index(const struct process *p)
{
  for (uint8_t i = 0; i < shell_module_count; ++i)
    if (pgm_read_ptr(&shell_modules[i].instance) == p) return i;
  return UINT8_MAX;
}
#endif

#if SHELL_CONF_INSTANCES
static const char *shell_alias(const struct process *p)
{
  uint8_t i = shell_index(p);
  shell_slot_t *slot = i == UINT8_MAX ? NULL : shell_slot(i);
  return slot && slot->alias[0] && p->state != PROCESS_STATE_NONE ? slot->alias : NULL;
}
static inline struct process *shell_lookup(const char *word, uint8_t len)
{
  for (struct process *p = process_next(NULL); p; p = process_next(p)) {
    const char *name = shell_alias(p);
    if (name ? (strlen(name) == len && !memcmp(name, word, len)) :
        (p->name && strlen_P(p->name) == len && !strncmp_P(word, p->name, len)))
      return p;
  }
  return NULL;
}
static void shell_name(process_shell_t *s, const struct process *p)
{
  const char *name = p ? shell_alias(p) : NULL;
  if (name) while (*name) shell_put(s, *name++);
  else shell_text(s, p ? p->name : NULL);
}
#else
#define shell_lookup process_lookup_n
static inline void shell_name(process_shell_t *s, const struct process *p)
{
  shell_text(s, p ? p->name : NULL);
}
#endif
