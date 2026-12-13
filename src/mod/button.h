#ifndef PROTODUINO_MOD_BUTTON_H
#define PROTODUINO_MOD_BUTTON_H

#include <lib/input/button.h>
#include <sys/process.h>

#if !PROCESS_CONF_PIPELINES
#error "mod/button needs a pipe. Use lib/input/button.h for standalone sampling."
#endif

/* A source of one-byte button events. Configure read, context and
 * debounce_ms after process_new(). The sketch owns the pin and supplies
 * a nonblocking read that returns true for a pressed button. */
#ifndef BUTTON_CONF_NOW
#if defined(CC_ARCH_RP2)
#include "hardware/timer.h"
#define BUTTON_CONF_NOW() button_ms_from_us(time_us_64())
#else
#define BUTTON_CONF_NOW() millis()
#endif
#endif
#ifndef BUTTON_CONF_TIMING
#define BUTTON_CONF_TIMING 0
#endif

#if BUTTON_CONF_TIMING
#define BUTTON_INPUT_FIELDS button_timed_t state; uint16_t hold_ms, repeat_ms;
#else
#define BUTTON_INPUT_FIELDS button_t state;
#endif

PROCESS_DEFINE(button, "button", 3,
  bool (*read)(void *context);
  void *context;
  uint16_t debounce_ms;
  BUTTON_INPUT_FIELDS
  bool sent_pressed;
);
#undef BUTTON_INPUT_FIELDS

static inline uint16_t button_now(void)
{
  return (uint16_t)BUTTON_CONF_NOW();
}

static void button_sample(process_button_t *self)
{
  bool down = self->read(self->context);
  /* The stable level cancels a pending edge without needing a timestamp.
   * A timed key also needs the clock while pressed. */
#if BUTTON_CONF_TIMING
  uint16_t now = down || self->state.key.pressed ? button_now() : 0;
  uint8_t event = button_timed_step(&self->state, down, now, self->debounce_ms,
                                    self->hold_ms, self->repeat_ms);
  bool pressed = self->state.key.pressed;
#else
  uint16_t now = down != self->state.pressed && self->debounce_ms ? button_now() : 0;
  button_step(&self->state, down, now, self->debounce_ms);
  bool pressed = self->state.pressed;
#endif

  /* Keep sampling through backpressure. Retry only the latest stable
   * level, so a press and release entirely behind a full pipe cancel.
   * Hold and repeat notifications expire on the tick that produced them. */
  if (!self->base.has_pipeout) {
    self->sent_pressed = false;
    return;
  }
  if (pressed != self->sent_pressed) {
    uint8_t edge = pressed ? BUTTON_PRESS : BUTTON_RELEASE;
    if (ipc_pipe_write(self->base.pipeout, &edge, 1))
      self->sent_pressed = pressed;
  }
#if BUTTON_CONF_TIMING
  else if (event == BUTTON_HOLD || event == BUTTON_REPEAT) {
    ipc_pipe_write(self->base.pipeout, &event, 1);
  }
#endif
}

PROCESS_THREAD(button, ev, data)
{
  process_button_t *self = PROCESS_SELF(button);
  PROCESS_BEGIN();
  while (1) {
    /* sys/tick.h broadcasts EVENT_INTERVAL with no payload. */
    PROCESS_WAIT_EVENT_UNTIL(ev == EVENT_INTERVAL && data == NULL);
    if (self->read)
      button_sample(self);
  }
  PROCESS_FINALLY()
  PROCESS_END();
}

#endif
