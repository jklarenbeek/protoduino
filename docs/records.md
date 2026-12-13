# Bounded UTF-8 records

Open [39-records](../examples/4-modules/39-records/39-records.ino) and
send lines to UART0 at 9600 baud. The sketch replies with one byte per
line. A blank line gives `0`, `🌍` gives `4`, malformed input gives `!`
and a line over eight bytes gives `+`. Try another short line after an
error. The reader resumes at the next line without a restart.

## Choose a reader

| Include | Use |
|---|---|
| [lib/text/records.h](../src/lib/text/records.h) | Read a span in C99 or C++11. No scheduler, heap or regex engine is required. |
| [lib/text/records_pipe.h](../src/lib/text/records_pipe.h) | Borrow and release one [pipe prefix](ipc.md#borrowing-bytes-in-place) per call. |
| [mod/regex.h](../src/mod/regex.h) | Apply a [streaming regex](regex.md#streaming-and-ipc) and optionally forward matching lines verbatim. |

The standalone reader accepts LF and CRLF, including a CR and LF in
separate calls. A CR followed by any other byte belongs to the payload.
The byte limit excludes the line ending. Embedded NUL is valid UTF-8.

## Read a span

Zero-initialize one `utf8_record_t` per stream. To validate and count
bytes in place, pass `NULL` as the output. To keep the payload, supply
a writable buffer and its capacity. This example collects one line at
a time and leaves any later bytes for the next call.

```c
#include <lib/text/records.h>

static utf8_record_t reader;
static uint8_t line[24];

static utf8_record_status_t read_line(const uint8_t *data, size_t n, size_t *used)
{
    return utf8_record_feed(&reader, data, n, used, line, sizeof(line));
}
```

Advance the source by `*used` after each call. Keep the same buffer and
limit through the record. The reader keeps no pointer into the source.
Use `reader.length` only on success and consume the result before the next
call. The bytes have no added NUL terminator.

| Result | Action |
|---|---|
| `UTF8_RECORD_MORE` | Supply more bytes. A partial character, CR or rejected line can span calls. |
| `UTF8_RECORD_END` | Use the validated payload, including an empty one. |
| `UTF8_RECORD_INVALID` | Discard the partial result. UTF-8 was malformed or incomplete at the line ending. |
| `UTF8_RECORD_LIMIT` | Discard the partial result. The next payload byte would exceed the limit. |

After the first error the reader drains to LF and reports the error once.
An unterminated line stays pending. Call `utf8_record_reset(&reader)`
when abandoning a stream, then restart at a known boundary. A limit of
zero accepts only empty lines in this API.

## Use a pipe

```c
utf8_record_status_t status = utf8_record_read(&reader, in, 4, NULL, 8);
```

This reads up to four source bytes or one line from `ipc_pipe_t *in`,
whichever comes first. The reader accepts up to eight payload bytes.
A ring wrap can shorten a call. One saved CR lets a ring with only one
usable slot receive the next byte. No borrowed pointer survives the call.
Use a single consumer. Finish sending a pending reply before reading
another line and arrange a new turn if the pipe still contains data.

The reader needs 6 bytes on AVR and 8 on RP2 without a payload buffer.
For raw streams that only need UTF-8 validation,
[utf8_validate_byte](../src/lib/text/utf8_feed.h) uses two bytes of state.
Start with a zeroed `utf8_validator_t`, reject `UTF8_RET_CORRUPT` and check
that `need` is zero at the end of the stream.

## Match a line

The regex pipe keeps its existing single-byte delimiter by default.
For LF and CRLF with a 16-byte maximum, build example 34 with
`-DREGEX_CONF_ENABLED=1 -DIPC_CONF_FAST_BYTE=1 -DREGEX_PIPE_CONF_CRLF=1 -DREGEX_PIPE_CONF_MAX_BYTES=16`.
The engine already validates UTF-8, so it only uses the shared boundary
scanner. The scanner can retry an unconsumed byte or delimiter after a
yield. The regex pipe preserves the original LF or CRLF when forwarding.

## Checks

```sh
bash tools/test_records.sh host
bash tools/test_records.sh avr rp2
bash tools/test_regex.sh avr rp2
```

The [library campaign](library-campaign.md#04-evidence-13-december-2026)
records target sizes, timing and simulator results.

## Selecting fields

[48-streams](../examples/5-systems/48-streams/48-streams.ino) uses
`lib/text/fields.h`. Start one reader per requested value. Pass borrowed
input spans to `field_feed` and release them immediately. Keep the key and
output buffer until `field_finish`. Only `FIELD_OK` commits the selected
bytes. They can contain zero and have no trailing terminator.

```c
field_reader_t reader;
uint8_t out[16];
field_begin(&reader, FIELD_JSON, "x", 0, out, sizeof(out));
field_feed(&reader, (const uint8_t *)"{\"x\":4", 6);
field_feed(&reader, (const uint8_t *)"2}", 2);
int32_t value;
if (field_finish(&reader) == FIELD_OK && field_i32(out, reader.length, &value)) {
    /* value is 42 */
}
```

* `FIELD_KV` reads `key=value&other=next`. Backslash escapes the next
  byte. `FIELD_CSV` uses zero-based column numbers and doubled quotes
  within quoted fields. Pass a complete logical record without its final
  line break. A quoted field can contain a newline.
* `FIELD_JSON` selects the first scalar matching an object key at any
  depth. It checks the complete document, decodes escapes and surrogate
  pairs, and preserves the spelling of numbers, booleans and null.
  `FIELD_CONF_DEPTH` defaults to four container levels. The stack takes
  one byte per level. Link the library UTF-8 codec for Unicode escapes.
* `FIELD_MISSING`, `FIELD_INVALID` and `FIELD_LIMIT` distinguish an absent
  field, malformed input and a full output buffer or depth limit. Call
  `field_begin` for the next record. `field_i32` leaves its destination
  alone on overflow or invalid syntax.
* Set any of `FIELD_CONF_KV`, `FIELD_CONF_CSV` and `FIELD_CONF_JSON` to
  zero to omit a parser. Bound the work per turn by passing a limited
  span. The example uses `STREAM_BUDGET=4`.

### NMEA sentences

Include `lib/text/nmea.h` and initialize a reader with
`nmea_begin(&decoder, column, buffer, sizeof(buffer))`. Feed each byte
and its arrival time in microseconds to `nmea_byte`. Only `NMEA_OK`
commits the chosen field. Column 0 is the sentence identifier.
The reader checks dollar-prefixed ASCII with two checksum digits and
CRLF, following the [Garmin sentence format](https://static.garmincdn.com/pumac/GPS_16x_tech_specs.pdf#page=14).
It checks the frame and leaves sentence-specific interpretation to the sketch.
A new dollar sign restarts reception. The default `NMEA_CONF_BYTES` limit
is 82 bytes and `NMEA_CONF_GAP_US` is 100000 µs. Set the latter to zero
to remove timeout tracking. Set `STREAM_NMEA=0` to omit the example's replay.
