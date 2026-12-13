#ifndef PROTODUINO_MOD_PI_H
#define PROTODUINO_MOD_PI_H

#include <lib/math/pi_control.h>
#include <sys/process.h>

#if !PROCESS_CONF_PIPELINES
#error "mod/pi needs pipes. Use lib/math/pi_control.h for standalone control."
#endif

#ifndef PI_CONF_NOW_MS
#if defined(CC_ARCH_RP2)
#include <lib/math/time_units.h>
#include "hardware/timer.h"
#define PI_CONF_NOW_MS() time_ms32_from_us64(time_us_64())
#else
#define PI_CONF_NOW_MS() millis()
#endif
#endif

/* Configure after process_new(). The clock measures service time.
 * For timestamped samples, call pi_step() directly at the source. */
PROCESS_DEFINE(pi, "pi", 3,
  ipc_pipe_t in;
  uint8_t bytes[2];
  pi_config_t config;
  pi_state_t state;
  uint32_t last_ms;
  bool primed;
);

PROCESS_THREAD(pi, ev, data)
{
  process_pi_t *self = PROCESS_SELF(pi);
  if (ev == PROCESS_EVENT_EXIT) return PT_FINALIZED;
  if (ev == PROCESS_EVENT_INIT && !pt_process->has_pipein) {
    ipc_pipe_init(&self->in, self->bytes, sizeof(self->bytes), process_ipc_wake, pt_process);
    PROCESS_SET_PIPEIN(&self->in);
  }
  if (ev != PROCESS_EVENT_INIT && ev != PROCESS_EVENT_POLL &&
      !(ev == EVENT_INTERVAL && !data)) return PT_WAITING;

  ipc_pipe_t *input = PROCESS_PIPEIN();
  const uint8_t *sample;
  if (!ipc_pipe_peek(input, &sample)) return PT_WAITING;
  if (PROCESS_PIPE_SPACE()) {
    uint32_t now = PI_CONF_NOW_MS();
    pi_state_t next = self->state;
    uint8_t command = pi_step(&next, &self->config, *sample,
                              self->primed ? now - self->last_ms : 0);
    /* Another writer could have taken the last slot. Only commit
     * the input and integral after the command has been accepted. */
    if (ipc_pipe_write(PROCESS_PIPEOUT(), &command, 1)) {
      self->state = next;
      self->last_ms = now;
      self->primed = true;
      ipc_pipe_discard(input, 1);
      if (ipc_pipe_available(input)) process_poll(pt_process);
      return PT_WAITING;
    }
  }

  /* Keep the input queued. A tick or an explicit poll retries it.
   * Do not integrate the time spent waiting for a stalled output. */
  self->primed = false;
  return PT_WAITING;
}

#endif
