#ifndef PROTODUINO_SHELL_BINDINGS_H
#define PROTODUINO_SHELL_BINDINGS_H
/* Include after shell.h and the module headers selected by the sketch. */
#if SHELL_CONF_ARGS
#if defined(__MOD_TICKER_H__) && defined(TICKER_CONF_RUNTIME) && TICKER_CONF_RUNTIME && !defined(TICKER_CONF_TICKS)
static inline bool shell_ticker(struct process *p, const process_args_t *a)
{
  uint16_t ms = TICKER_CONF_MILLIS;
  if (a->argc && (a->argc != 1 || !shell_arg_uint(a, 0, 1, UINT16_MAX, &ms)))
    return false;
  if (p) timer_set(&((process_ticker_t *)p)->period, clock_from_millis(ms));
  return true;
}
#endif
#ifdef __MOD_SMOOTH_H__
static inline bool shell_smooth(struct process *p, const process_args_t *a)
{
  uint16_t shift = SMOOTH_CONF_SHIFT;
  if (a->argc && (a->argc != 1 || !shell_arg_uint(a, 0, 1, 8, &shift))) return false;
  if (p) ((process_smooth_t *)p)->smooth.shift = (uint8_t)shift;
  return true;
}
#endif
#ifdef __MOD_CURVE_H__
static inline bool shell_curve(struct process *p, const process_args_t *a)
{
  uint16_t v[4];
  if (a->argc != 4) return false;
  for (uint8_t i = 0; i < 4; ++i)
    if (!shell_arg_uint(a, i, 0, 255, &v[i])) return false;
  if (v[0] >= v[1] || v[2] > v[3]) return false;
  if (p) {
    curve_t *c = &((process_curve_t *)p)->curve;
    c->lo = v[0]; c->hi = v[1]; c->min = v[2]; c->max = v[3];
  }
  return true;
}
#endif
#endif
#endif
