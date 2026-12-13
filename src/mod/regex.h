#ifndef PROTODUINO_MOD_REGEX_H
#define PROTODUINO_MOD_REGEX_H

#include <sys/process.h>
#include <lib/text/regex/regex.h>
#include <lib/text/records.h>

#if !REGEX_CONF_ENABLED || !REGEX_CONF_STREAM || !PROCESS_CONF_PIPELINES
#error "mod/regex needs regex, streaming and process pipelines enabled"
#endif

/* A record ends at an ASCII delimiter (LF by default). Output is one
 * status byte per record: '1' match, '0' miss, '!' invalid or over limit.
 * To forward matching records verbatim, enable FORWARD and supply record
 * and capacity after process_new(). With backtracking, the matcher already
 * retains one record. Its buffer can be reused for forwarding. */
#ifndef REGEX_PIPE_CONF_BUDGET
#define REGEX_PIPE_CONF_BUDGET 128
#endif
#ifndef REGEX_PIPE_CONF_DELIMITER
#define REGEX_PIPE_CONF_DELIMITER '\n'
#endif
#ifndef REGEX_PIPE_CONF_CRLF
#define REGEX_PIPE_CONF_CRLF 0
#endif
#ifndef REGEX_PIPE_CONF_MAX_BYTES
#define REGEX_PIPE_CONF_MAX_BYTES 0
#endif
#ifndef REGEX_PIPE_CONF_FORWARD
#define REGEX_PIPE_CONF_FORWARD 0
#endif
#ifndef REGEX_PIPE_CONF_SIZE
#define REGEX_PIPE_CONF_SIZE 16
#endif
#if REGEX_PIPE_CONF_BUDGET < 1 || REGEX_PIPE_CONF_BUDGET > 65535 || REGEX_PIPE_CONF_SIZE < 2
#error "regex pipe: invalid budget or ring size"
#endif
#if REGEX_PIPE_CONF_DELIMITER < 0 || REGEX_PIPE_CONF_DELIMITER > 127
#error "regex pipe: delimiter must be ASCII"
#endif
#if REGEX_PIPE_CONF_CRLF && REGEX_PIPE_CONF_DELIMITER != '\n'
#error "regex pipe: CRLF requires an LF delimiter"
#endif
#if REGEX_PIPE_CONF_MAX_BYTES < 0 || REGEX_PIPE_CONF_MAX_BYTES > 65535
#error "regex pipe: invalid record limit"
#endif

PROCESS_DEFINE(regex, "regex", 3,
    ipc_pipe_t in;
    uint8_t buf[REGEX_PIPE_CONF_SIZE];
    regex_t *matcher;
    uint8_t last_result, error, reply;
    bool posted;
#if REGEX_PIPE_CONF_CRLF
    uint8_t cr;
#endif
#if REGEX_PIPE_CONF_MAX_BYTES > 255
    uint16_t bytes;
#elif REGEX_PIPE_CONF_MAX_BYTES
    uint8_t bytes;
#endif
#if REGEX_PIPE_CONF_FORWARD
    uint8_t *record;
    size_t capacity, length, sent;
    uint16_t dropped;
#endif
);

/* Return true for a runnable continuation. Full outputs retry on the tick.
 * A borrowed prefix is released before returning to the scheduler. */
static bool regex_pipe_step(process_regex_t *self)
{
    uint16_t budget = REGEX_PIPE_CONF_BUDGET;
    ipc_pipe_t *in = self->base.pipein;
    ipc_pipe_t *out = self->base.has_pipeout ? self->base.pipeout : NULL;
#if REGEX_PIPE_CONF_CRLF
    uint8_t *cr = &self->cr;
#else
    uint8_t *cr = NULL;
#endif
    while (budget) {
        if (self->reply) {
#if REGEX_PIPE_CONF_FORWARD
            if (self->record && self->sent < self->length) {
                size_t n = self->length - self->sent;
                if (n > budget) n = budget;
                if (out) n = ipc_pipe_write(out, self->record + self->sent, n);
                if (!n) return false;
                self->sent += n;
                budget -= n;
                continue;
            }
#endif
            uint8_t byte = self->reply;
#if REGEX_PIPE_CONF_FORWARD
            /* In forwarding mode reply counts pending delimiter bytes. */
            if (self->record)
                byte = REGEX_PIPE_CONF_CRLF && self->reply == 2 ? '\r' : REGEX_PIPE_CONF_DELIMITER;
#endif
            if (out && !ipc_pipe_write(out, &byte, 1)) return false;
            --budget;
#if REGEX_PIPE_CONF_FORWARD && REGEX_PIPE_CONF_CRLF
            if (self->reply == 2) {
                self->reply = 1;
                continue;
            }
#endif
            self->reply = 0;
#if REGEX_PIPE_CONF_FORWARD
            self->sent = self->length = 0;
#endif
            continue;
        }

        const uint8_t *data;
        size_t n = ipc_pipe_peek(in, &data);
        if (!n) return false;
        /* Bound the delimiter scan even for a long ring. */
        if (n > budget) n = budget;
        if (n > 32) n = 32;
        text_record_part_t part = text_record_peek(data, n, REGEX_PIPE_CONF_DELIMITER, cr);
        if (part.kind == TEXT_RECORD_HOLD_CR) {
            ipc_pipe_discard(in, text_record_advance(part, 1, cr));
            --budget;
            continue;
        }
        if (part.kind != TEXT_RECORD_END) {
            data = part.data;
            n = part.length;
#if REGEX_PIPE_CONF_MAX_BYTES
            if (!self->error) {
                size_t room = REGEX_PIPE_CONF_MAX_BYTES - self->bytes;
                if (!room) self->error = REGEX_LIMIT;
                else if (n > room) n = room;
            }
#endif
            size_t used = n;
            if (self->error) {
                budget -= n; /* resynchronize at the next delimiter */
            } else {
                regex_status_t s = regex_feed(self->matcher, data, n, &used, &budget);
                if (s != REGEX_NEED_INPUT && s != REGEX_YIELD) self->error = s;
#if REGEX_PIPE_CONF_MAX_BYTES
                self->bytes += used;
#endif
#if REGEX_PIPE_CONF_FORWARD
                if (self->record) {
                    if (used > self->capacity - self->length)
                        self->error = REGEX_LIMIT;
                    else {
#if REGEX_CONF_BACKTRACK
                        if (self->record != regex_record_buffer(self->matcher))
#endif
                            memcpy(self->record + self->length, data, used);
                        self->length += used;
                    }
                }
#endif
            }
            ipc_pipe_discard(in, text_record_advance(part, used, cr));
            continue;
        }

        /* Leave the delimiter in the pipe until EOF processing completes. */
        if (self->error) {
            self->last_result = self->error;
            self->error = 0;
            --budget;
        } else {
            regex_status_t s = regex_finish(self->matcher, &budget);
            if (s == REGEX_YIELD) return true;
            self->last_result = s;
        }
#if REGEX_PIPE_CONF_FORWARD
        uint8_t ending = cr && *cr ? 2 : 1;
#endif
        ipc_pipe_discard(in, text_record_advance(part, 1, cr));
#if REGEX_PIPE_CONF_MAX_BYTES
        self->bytes = 0;
#endif
        regex_reset(self->matcher);
#if REGEX_PIPE_CONF_FORWARD
        if (self->record) {
            if (self->last_result == REGEX_MATCH) {
                self->reply = ending;
            } else {
                if (self->last_result != REGEX_NO_MATCH) ++self->dropped;
                self->length = 0;
            }
            continue;
        }
#endif
        self->reply = self->last_result == REGEX_MATCH ? '1' :
                      self->last_result == REGEX_NO_MATCH ? '0' : '!';
    }
    return self->reply || ipc_pipe_available(in);
}

PROCESS_THREAD(regex, ev, data)
{
    process_regex_t *self = PROCESS_SELF(regex);
    if (ev == PROCESS_EVENT_PIPE && data == self) self->posted = false;
    PROCESS_BEGIN();
    if (!pt_process->has_pipein) {
        ipc_pipe_init(&self->in, self->buf, sizeof(self->buf), process_ipc_wake, pt_process);
        PROCESS_SET_PIPEIN(&self->in);
    }
    while (1) {
        PROCESS_WAIT_UNTIL(self->matcher && (self->reply || PROCESS_PIPE_AVAILABLE()));
        if (regex_pipe_step(self) && !self->posted) {
            /* The global queue shares turns with other processes. Repeated
             * polls or private-inbox posts could starve the tick. A full
             * queue or private inbox therefore uses the next tick. */
#if !PROCESS_CONF_EVENT_INBOX
            self->posted = process_post(pt_process, PROCESS_EVENT_PIPE, self) != 0;
#endif
        }
        PROCESS_WAIT_EVENT();
    }
    PT_FINALLY(&pt_process->pt)
    PROCESS_END();
    return PT_FINALIZED;
}
#endif
