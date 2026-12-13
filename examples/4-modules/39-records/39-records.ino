/* Send LF or CRLF lines to UART0 at 9600 baud. The reply is the UTF-8 byte
 * count (0..8), ! for malformed UTF-8 or + for an oversized line.
 * For example, "🌍" gives 4. No line buffer or regex engine is needed. */
#include <protoduino.h>
#include <sys/process/serial.h>
#include <sys/idle.h>
#include <lib/text/records_pipe.h>

PROCESS_DEFINE(lines, "lines", 3,
  utf8_record_t reader;
  uint8_t reply;
);
PROCESS_INSTANCE(lines, counter);

PROCESS_THREAD(lines, ev, data)
{
  process_lines_t *self = PROCESS_SELF(lines);
  (void)ev;
  (void)data;
  PROCESS_BEGIN();
  SERIAL_PROCESS0_CONNECT(pt_process);
  for (;;) {
    PROCESS_WAIT_UNTIL(PROCESS_PIPE_AVAILABLE());
    {
      utf8_record_status_t status = utf8_record_read(&self->reader, PROCESS_PIPEIN(), 4, NULL, 8);
      self->reply = status == UTF8_RECORD_END ? '0' + self->reader.length :
                    status == UTF8_RECORD_INVALID ? '!' :
                    status == UTF8_RECORD_LIMIT ? '+' : 0;
    }
    if (self->reply) PROCESS_PIPE_WRITE(&self->reply, 1);
    /* A pipe wakes its reader only when it goes from empty to nonempty. */
    if (PROCESS_PIPE_AVAILABLE()) process_poll(pt_process);
    PROCESS_WAIT_EVENT();
  }
  PROCESS_FINALLY()
  PROCESS_END();
}

void setup()
{
  process_init(NULL);
  process_new(&process_type_serial_process0, &serial_process0_proc);
  serial_process0_proc.baud = 9600;
  process_new(&process_type_lines, &counter);
}

void loop() { process_loop(); }
