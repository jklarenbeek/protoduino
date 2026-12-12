/* Exercise descriptor sizes, zero-init and resumable writes to a tiny ring. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <sys/process.h>
#include <sys/pt/pipe.h>

#ifdef CC_ARCH_AVR
#define PAYLOAD_SIZE (255 - sizeof(struct process))
_Static_assert(sizeof(process_type_t) == 7, "AVR module ABI changed");
#else
#define PAYLOAD_SIZE 300
_Static_assert(sizeof(process_type_t) == 3 * sizeof(void *), "descriptor grew");
#endif

PROCESS_DEFINE(large, "large", 2, uint8_t bytes[PAYLOAD_SIZE];);
DEVICE_DEFINE(single, "single", 1, uint8_t bytes[PAYLOAD_SIZE];);
PROCESS_INSTANCE(large, instance);
PROCESS_INSTANCE(single, device);

PROCESS_THREAD(large, ev, data)
{
    (void)pt_process; (void)ev; (void)data;
    return PT_WAITING;
}
PROCESS_THREAD(single, ev, data)
{
    (void)pt_process; (void)ev; (void)data;
    return PT_WAITING;
}

static const uint8_t payload[] = "abcdefghijklmnopqrstuvwxyz😀";
static uint8_t first[2];
static size_t received;

static void count_wake(void *ctx)
{
    ++*(unsigned *)ctx;
}

/* Exercise exact-end transfers and both halves of a wrapped copy at every
 * starting offset. Include sizes that cannot use a power-of-two mask. */
static void check_ring(void)
{
    uint8_t buf[17], result[sizeof(buf)];
    for (size_t size = 2; size <= sizeof(buf); ++size) {
        ipc_pipe_t p;
        unsigned wakes = 0;
        assert(ipc_pipe_init(&p, buf, size, count_wake, &wakes) == ERR_SUCCESS);
        for (size_t start = 0; start < size; ++start) {
            for (size_t split = 1; split < size; ++split) {
                unsigned before = wakes;
                p.head = p.tail = start;
                assert(ipc_pipe_write(&p, payload, split) == split);
                assert(ipc_pipe_write(&p, payload + split, size - split) == size - split - 1);
                assert(!ipc_pipe_write(&p, payload, 1));
                assert(wakes == before + 1 && ipc_pipe_available(&p) == size - 1);
                assert(ipc_pipe_read(&p, result, split) == split);
                assert(ipc_pipe_read(&p, result + split, size - split) == size - split - 1);
                assert(!memcmp(result, payload, size - 1));
                assert(p.tail == (start + size - 1) % size && p.head == p.tail);
                assert(ipc_pipe_space(&p) == size - 1);
            }
        }
    }
}

static PT_THREAD(copy(struct ipc_pt *pt))
{
    PT_BEGIN(pt);
    PT_PIPE_READ(pt, first, sizeof(first), &received);
    PT_PIPE_WRITE_ATOMIC(pt, first, received);
    PT_PIPE_WRITE(pt, payload, 3);
    PT_PIPE_WRITE_BATCH(pt, payload + 3, sizeof(payload) - 3);
    PT_END(pt);
    return PT_ERROR; /* unrecognized continuation */
}

int main(void)
{
    check_ring();
    process_init(NULL);
    memset(&instance, 0x55, sizeof(instance));
    memset(&device, 0x55, sizeof(device));
    assert(process_instance_size(&process_type_large) == sizeof(instance));
    assert(process_instance_size(&process_type_single) == sizeof(device));
    assert(process_new(&process_type_large, &instance));
    assert(process_new(&process_type_single, &device));
    for (size_t i = 0; i < PAYLOAD_SIZE; ++i)
        assert(!instance.bytes[i] && !device.bytes[i]);

    struct ipc_pt pt = {0};
    uint8_t in[4], out[4], result[2 + sizeof(payload)];
    size_t n = 0;
    assert(!ipc_pipe_write(PT_STDOUT(&pt), payload, 1));
    PT_INIT(&pt);
    assert(ipc_pipe_init(PT_STDIN(&pt), in, sizeof(in), NULL, NULL) == ERR_SUCCESS);
    assert(ipc_pipe_init(PT_STDOUT(&pt), out, sizeof(out), NULL, NULL) == ERR_SUCCESS);
    assert(!PT_PIPE_AVAILABLE(&pt) && PT_PIPE_SPACE(&pt));
    assert(copy(&pt) == PT_WAITING);
    assert(ipc_pipe_write(PT_STDIN(&pt), (const uint8_t *)"ab", 2) == 2);
    for (unsigned i = 0; i < 80; ++i) {
        ptstate_t state = copy(&pt);
        if (n < sizeof(result)) n += ipc_pipe_read(PT_STDOUT(&pt), result + n, 1);
        if (state == PT_FINALIZED && !ipc_pipe_available(PT_STDOUT(&pt))) break;
    }
    assert(n == sizeof(result));
    assert(!memcmp(result, "ab", 2) && !memcmp(result + 2, payload, sizeof(payload)));
    puts("PASS process storage and protothread pipes");
}
