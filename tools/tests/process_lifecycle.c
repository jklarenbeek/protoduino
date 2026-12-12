/* Exercise the public API without a timer, interrupts or a periodic tick. */
#include <stdio.h>
#include <sys/process.h>

static int failures;
#define CHECK(test) do { if (!(test)) { \
    fprintf(stderr, "%s:%d: %s\n", __func__, __LINE__, #test); ++failures; \
} } while (0)

enum { FINISH = 20, SELF, THROW, DONE, OLD, STOP };
PROCESS_DEFINE(worker, "worker", 2, unsigned init, steps, ordinary;);
PROCESS_POOL(worker, pool, 1);
DEVICE_DEFINE(device, "device", 1, unsigned calls;);

PROCESS_THREAD(device, ev, data)
{
    (void)ev; (void)data;
    ++PROCESS_SELF(device)->calls;
    return PT_WAITING;
}

PROCESS_THREAD(worker, ev, data)
{
    process_worker_t *self = PROCESS_SELF(worker);
    CHECK(PROCESS_CURRENT() == pt_process);
    PROCESS_BEGIN();
    ++self->init;
    while (1) {
        PROCESS_WAIT_EVENT();
        ++self->ordinary;
        if (ev == FINISH) break;
        if (ev == SELF) process_destroy(pt_process); /* next yield must not undo this */
        if (ev == THROW) PT_THROW(&pt_process->pt, PT_ERROR);
        if (ev == DONE) PROCESS_EXIT();
    }
    PT_FINALLY(&pt_process->pt)
    CHECK(ev == PROCESS_EVENT_EXIT && data == NULL);
    ++self->steps;
    PROCESS_WAIT_EVENT();
    CHECK(ev == PROCESS_EVENT_EXIT && data == NULL);
    ++self->steps;
    PT_WAIT_ONE(&pt_process->pt);
    CHECK(ev == PROCESS_EVENT_EXIT && data == NULL);
    ++self->steps;
    PROCESS_END();
}

static void cleanup(int reason)
{
    process_init(NULL);
    pool[0] = (process_worker_t){0};
    process_worker_t *w = pool_alloc();
    CHECK(w != NULL);
    if (!w) return;
    struct process *p = process_new(&process_type_worker, w);
    process_run();
    CHECK(w->init == 1 && process_is_idle());
    if (reason == STOP) {
        CHECK(process_pause(p));
        process_destroy(p);
    } else {
        CHECK(process_post(p, reason, NULL));
        CHECK(!process_is_idle());
        process_run();
    }
    for (unsigned i = 1; i <= 3; ++i) {
        CHECK(p->state == PROCESS_STATE_EXITING && pool_alloc() == NULL);
        process_destroy(p); /* repeated requests cannot restart cleanup */
        CHECK(!process_is_idle());
        process_run();
        CHECK(w->steps == i && PROCESS_CURRENT() == NULL);
    }
    CHECK(process_is_idle() && !process_next(NULL));
    CHECK(pool_alloc() == w);
}

static void reuse(void)
{
    process_init(NULL);
    pool[0] = (process_worker_t){0};
    process_worker_t *w = pool_alloc();
    struct process *p = process_new(&process_type_worker, w);
    /* Cancel even before INIT with a full queue and, optionally, inbox. */
    unsigned queued = 1;
    while (process_post(p, OLD, NULL)) ++queued;
    CHECK(queued >= PROCESS_CONF_EVENT_QUEUE_SIZE - 1);
    process_destroy(p);
    CHECK(!process_post(p, OLD, NULL));
    for (int i = 0; i < 3; ++i) process_run();
    CHECK(w->init == 0 && w->steps == 3 && pool_alloc() == w);
    CHECK(!process_post(p, OLD, NULL));
    if (pool_alloc() != w) return;
    CHECK(process_new(&process_type_worker, w) == p);
    for (unsigned i = 0; i < queued + 2; ++i) process_run();
    CHECK(w->init == 1 && w->ordinary == 0 && process_is_idle());
}

static void singleton(void)
{
    process_device_t a, b;
    process_init(NULL);
    struct process *p = process_new(&process_type_device, &a);
    process_run();
    process_destroy(p);
    CHECK(!process_new(&process_type_device, &b));
    process_poll(p);
    process_run();
    CHECK(a.calls == 2 && process_next(NULL) == p && !process_next(p));
}

PROCESS_DEFINE(member, "member", 2, unsigned calls; int finish; struct process *stop;);
PROCESS_THREAD(member, ev, data)
{
    (void)data;
    process_member_t *self = PROCESS_SELF(member);
    if (ev == PROCESS_EVENT_INIT) return PT_WAITING;
    ++self->calls;
    if (self->stop) process_destroy(self->stop);
    if (self->finish || ev == PROCESS_EVENT_EXIT) return PT_FINALIZED;
    return PT_WAITING;
}

static void sweep(int poll, unsigned at)
{
    process_member_t group[4];
    process_init(NULL);
    for (unsigned i = 0; i < 4; ++i) {
        CHECK(process_new(&process_type_member, &group[i]));
        process_run();
    }
    group[at].finish = 1;
    if (poll) {
        for (unsigned i = 0; i < 4; ++i) process_poll(&group[i].base);
    } else {
        CHECK(process_post(NULL, OLD, NULL));
    }
    process_run();
    for (unsigned i = 0; i < 4; ++i)
        CHECK(group[i].calls == 1 && !group[i].base.needs_poll);
    CHECK(!group[at].base.next && group[at].base.state == PROCESS_STATE_NONE);
    CHECK(process_is_idle());

    /* A callback also cancels a later recipient, before it gets this event. */
    process_member_t *head = &group[at == 0 ? 1 : 0];
    head->stop = &group[2].base;
    CHECK(process_post(NULL, OLD, NULL));
    process_run();
    CHECK(group[2].calls == 1 && group[3].calls == 2);
    process_run();
    CHECK(group[2].base.state == PROCESS_STATE_NONE && group[2].calls == 2);
}

PROCESS_DEFINE(plain, "plain", 2, unsigned init, polls, events; process_event_t last;);
PROCESS_THREAD(plain, ev, data)
{
    (void)data;
    process_plain_t *w = PROCESS_SELF(plain);
    PROCESS_BEGIN();
    ++w->init;
    for (;;) {
        PROCESS_WAIT_EVENT();
        if (ev == PROCESS_EVENT_POLL) {
            ++w->polls;
            process_poll(pt_process);
        } else {
            ++w->events;
            w->last = ev;
        }
    }
    PROCESS_END(); /* destruction is also valid without a PT_FINALLY */
}

static void fairness(void)
{
    process_plain_t a, b;
    process_init(NULL);
    CHECK(process_new(&process_type_plain, &a));
    process_run();
    process_poll(&a.base);
    CHECK(process_new(&process_type_plain, &b));
    process_run();
    CHECK(a.polls == 1 && b.init == 1);
    CHECK(process_post(&b.base, OLD, NULL));
    CHECK(process_post(NULL, OLD, NULL));
    process_run();
    CHECK(a.polls == 2 && b.events == 1 && a.events == 0);
    process_run();
    CHECK(a.polls == 3 && b.events == 2 && a.events == 1);
    process_destroy(&a.base);
    process_run();
    CHECK(a.base.state == PROCESS_STATE_NONE && process_is_idle());
}

/* A wrapped shared ring must keep all unrelated entries in FIFO order. */
#if !PROCESS_CONF_EVENT_INBOX
static void cancel_wrapped(void)
{
    process_plain_t a, b;
    process_init(NULL);
    CHECK(process_new(&process_type_plain, &a));
    process_run();
    CHECK(process_new(&process_type_plain, &b));
    process_run();
    CHECK(process_post(NULL, OLD, NULL));
    CHECK(process_post(&a.base, STOP, NULL));
    CHECK(process_post(&b.base, DONE, NULL));
    process_destroy(&a.base);
    process_run();
    CHECK(a.base.state == PROCESS_STATE_NONE && b.events == 1 && b.last == OLD);
    CHECK(process_new(&process_type_plain, &a));
    process_run();
    CHECK(b.events == 2 && b.last == DONE && a.init == 0);
    process_run();
    CHECK(a.events == 0 && a.init == 1 && process_is_idle());
}
#endif

int main(void)
{
    cleanup(STOP);
    cleanup(FINISH);
    cleanup(DONE);
    cleanup(THROW);
    cleanup(SELF);
    reuse();
    singleton();
    fairness();
#if !PROCESS_CONF_EVENT_INBOX
    cancel_wrapped();
#endif
    for (int poll = 0; poll < 2; ++poll)
        for (unsigned at = 0; at < 2; ++at) sweep(poll, at);
    if (failures) return 1;
    puts("PASS cleanup, pool reuse, devices, event progress and removal during sweeps");
}
