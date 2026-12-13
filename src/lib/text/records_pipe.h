#ifndef PROTODUINO_TEXT_RECORDS_PIPE_H
#define PROTODUINO_TEXT_RECORDS_PIPE_H

#include <sys/ipc.h>
#include "records.h"

/* One reader, one contiguous prefix, at most budget source bytes and one
 * record per call. No borrowed pointer survives a return to the scheduler. */
static inline utf8_record_status_t utf8_record_read(utf8_record_t *r,
    ipc_pipe_t *in, size_t budget, uint8_t *out, size_t limit)
{
    const uint8_t *data;
    size_t n = ipc_pipe_peek(in, &data);
    if (n > budget) n = budget;
    if (!n) return UTF8_RECORD_MORE;

    size_t used;
    utf8_record_status_t result = utf8_record_feed(r, data, n, &used, out, limit);
    ipc_pipe_discard(in, used);
    return result;
}

#endif
