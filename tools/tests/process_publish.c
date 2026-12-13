/* Host-only interleaving. Stop a producer at the barrier immediately
 * before it publishes the entry. No timing assumptions or test hooks
 * in the target scheduler. */
#include <assert.h>
#include <stdio.h>
#include <protoduino.h>

static uint8_t core;
static void interleave(void);
#undef PROCESS_CONF_CORES
#undef PROCESS_CORE
#undef CC_MEMORY_BARRIER
#define PROCESS_CONF_CORES 2
#define PROCESS_CORE() core
#ifndef PROCESS_CONF_MAILBOX_SIZE
#define PROCESS_CONF_MAILBOX_SIZE 3
#endif
#define CC_MEMORY_BARRIER() interleave()
#include <sys/process.c>

PROCESS_DEFINE(job, "job", 1, unsigned starts, exits, stale;);
PROCESS_POOL(job, jobs, 1);

PROCESS_THREAD(job, ev, data)
{
    (void)data;
    process_job_t *j = PROCESS_SELF(job);
    if (ev == PROCESS_EVENT_EXIT) {
        ++j->exits;
        return PT_FINALIZED;
    }
    if (ev == PROCESS_EVENT_INIT) ++j->starts;
    else ++j->stale;
    return PT_WAITING;
}

static int armed;
static void interleave(void)
{
    if (!armed || core != 1) return;
    struct mailbox *box = mailbox_for(1, 0);
    if (box->slot[box->head].dest != &jobs[0].base) return;
    armed = 0;
    core = 0;
    process_destroy(&jobs[0].base);
    for (unsigned i = 0; i < 3; ++i) {
        process_run();
        assert(jobs[0].exits == 1 && !jobs_alloc() && !process_is_idle());
    }
    core = 1;
}

int main(void)
{
    process_init(NULL);
    struct process *p = process_new(&process_type_job, jobs_alloc());
    process_run();
    assert(p && jobs[0].starts == 1);
    core = 1;
    process_init(NULL);
    armed = 1;
    assert(process_post_from_isr(p, EVENT_DATA_RECV, NULL) && !armed);
    assert(!process_post(p, EVENT_DATA_RECV, NULL));
    core = 0;
    process_run();
    assert(jobs_alloc() && jobs[0].exits == 1 && !jobs[0].stale && process_is_idle());
    core = 1;
    assert(!process_post(p, EVENT_DATA_RECV, NULL));
    core = 0;
    assert(process_new(&process_type_job, jobs_alloc()) == p);
    process_run();
    assert(jobs[0].starts == 1 && !jobs[0].stale && !jobs[0].exits && process_is_idle());
    puts("PASS publication overlapping unlink");
}
