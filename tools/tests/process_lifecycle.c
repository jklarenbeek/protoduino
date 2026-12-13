/* Exercise the public API without a timer, interrupts or a periodic tick. */
#include <stdio.h>
#include <string.h>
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

PROCESS_DEFINE(reporter, "reporter", 1, unsigned reports; struct error_info last;);
PROCESS_THREAD(reporter, ev, data)
{
    process_reporter_t *self = PROCESS_SELF(reporter);
    if (ev == PROCESS_EVENT_ERROR) {
        ++self->reports;
        self->last = *(struct error_info *)data;
    }
    return PT_WAITING;
}

/* Retain PT_SPAWN's support for a child with its own fields and lc.
 * The ordinary wait sleeps. Only raise and rethrow need polls. */
struct fault_child { unsigned starts; lc_t lc; };
static ptstate_t child_fault(struct fault_child *pt)
{
    PT_BEGIN(pt);
    ++pt->starts;
    PT_WAIT_ONE(pt);
    PT_RAISE(pt, 254);
    PT_CATCHANY(pt)
    PT_RETHROW(pt);
    PT_END(pt);
}

PROCESS_DEFINE(fault, "fault", 2,
    struct fault_child child;
    unsigned attempts, caught;
    int spawn;
);
PROCESS_THREAD(fault, ev, data)
{
    (void)data;
    process_fault_t *self = PROCESS_SELF(fault);
    PROCESS_BEGIN();
    if (self->spawn) {
        PROCESS_SPAWN(&self->child, child_fault(&self->child));
        CHECK(0);
    }
    PROCESS_RAISE(++self->attempts == 1 ? 42 : PT_ERROR);
    PROCESS_CATCH(254)
    {
        CHECK(self->spawn && PT_ERROR_STATE == 254 && ev == PROCESS_EVENT_POLL);
        ++self->caught;
        PROCESS_RETHROW();
    }
    PROCESS_CATCHANY()
    {
        CHECK(!self->spawn && PT_ERROR_STATE == 42 && ev == PROCESS_EVENT_POLL);
        ++self->caught;
        PROCESS_RETHROW();
    }
    /* No FINALLY. Cleanup must bypass the catch-all case. */
    PROCESS_END();
}

static void raised(int spawn)
{
    process_reporter_t log;
    process_fault_t f;
    process_init(&log.base);
    CHECK(process_new(&process_type_reporter, &log));
    struct process *p = process_new(&process_type_fault, &f);
    f.spawn = spawn;
    process_run();
    if (spawn) {
        CHECK(process_is_idle()); /* ordinary child wait */
        CHECK(process_post(p, OLD, NULL));
        process_run(); /* child raises */
        CHECK(!process_is_idle() && !f.caught && !log.reports);
        process_run(); /* child rethrows */
    }
    CHECK(!process_is_idle() && !f.caught && !log.reports);
    process_run();
    CHECK(f.child.starts == (unsigned)spawn && f.attempts == (unsigned)!spawn);
    CHECK(f.caught == 1);
    CHECK(log.reports == 1 && log.last.source == p && log.last.severity == 6);
    CHECK(log.last.event == PROCESS_EVENT_POLL && log.last.error == (spawn ? 254 : 42));
    CHECK(p->state == PROCESS_STATE_EXITING && !process_is_idle());
    process_run();
    CHECK(f.caught == 1 && log.reports == 1);
    CHECK(p->state == PROCESS_STATE_NONE && process_is_idle());
}

static void raised_under_load(void)
{
    process_device_t other;
    process_fault_t f;
    process_init(NULL);
    CHECK(process_new(&process_type_device, &other));
    struct process *p = process_new(&process_type_fault, &f);
    while (process_post(&other.base, OLD, NULL)) {}
    process_run(); /* INIT raises while the queues are full */
    CHECK(other.calls == 2 && !f.caught);
    process_run();
    CHECK(other.calls == 3 && f.caught == 1);
    process_run();
    CHECK(p->state == PROCESS_STATE_NONE && f.caught == 1);

    process_init(NULL);
    CHECK(process_new(&process_type_fault, &f) == p);
    process_run();
    process_destroy(p); /* cancel between raise and catch */
    process_run();
    CHECK(!f.caught && p->state == PROCESS_STATE_NONE && process_is_idle());
}

static void reuse(void)
{
    process_init(NULL);
    pool[0] = (process_worker_t){0};
    process_worker_t *w = pool_alloc();
    struct process *p = process_new(&process_type_worker, w);
    /* Cancel even before INIT with a full queue and, optionally, inbox. */
    unsigned queued = 0;
    while (process_post(p, OLD, NULL)) ++queued;
    CHECK(queued == PROCESS_CONF_EVENT_QUEUE_SIZE - 1 +
                    (PROCESS_CONF_EVENT_INBOX ? PROCESS_CONF_INBOX_SIZE - 1 : 0));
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
    /* INIT no longer moves either index. Force the next three entries
     * across the boundary for every configured ring size. */
    for (unsigned i = 0; i < PROCESS_CONF_EVENT_QUEUE_SIZE - 2; ++i) {
        CHECK(process_post(NULL, OLD, NULL));
        process_run();
    }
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
    /* INIT now shares the poll pass with the existing FIFO event. */
    CHECK(b.events == 2 && b.last == DONE && a.init == 1 && a.events == 0);
    process_run();
    CHECK(a.events == 0 && a.init == 1 && process_is_idle());
}
#endif

/* A bare entry point records its real first event. A PT_BEGIN alone
 * would hide a missing INIT by running the same code on the first tick. */
PROCESS_DEFINE(starter, "starter", 2,
    unsigned init, polls, events, early;
    process_data_t args;
);
PROCESS_THREAD(starter, ev, data)
{
    process_starter_t *s = PROCESS_SELF(starter);
    if (ev == PROCESS_EVENT_EXIT) return PT_FINALIZED;
    if (ev == PROCESS_EVENT_INIT) {
        ++s->init;
        s->args = data;
    } else {
        if (!s->init) ++s->early;
        if (ev == PROCESS_EVENT_POLL) ++s->polls;
        else ++s->events;
    }
    return PT_WAITING;
}

static void startup(void)
{
    process_starter_t a = {0}, group[5] = {0};
    struct process_args args = {0};
    process_init(NULL);
    a.base.thread = process_thread_starter;
    CHECK(process_post(NULL, OLD, NULL));
    CHECK(!process_start(NULL, NULL));
    CHECK(!process_start(&group[0].base, NULL)); /* missing thread */
    CHECK(process_start(&a.base, &args));
    CHECK(!process_start(&a.base, NULL));
    process_poll(&a.base);
    process_poll(&a.base);
    CHECK(!a.init && !process_is_idle());
    for (unsigned i = 0; i < 5; ++i) process_run();
    CHECK(a.init == 1 && a.args == &args && !a.early && a.polls == 1 && a.events == 1);
    CHECK(!process_post(NULL, PROCESS_EVENT_INIT, NULL));
    CHECK(!process_post_from_isr(&a.base, PROCESS_EVENT_INIT, NULL));
    CHECK(process_is_idle());

    /* A full, wrapped ring and more registrations than free slots.
     * Keep an older recipient to check broadcasts are not sacrificed. */
    unsigned queued = 0;
    while (process_post_from_isr(NULL, OLD, NULL)) ++queued;
    CHECK(queued == PROCESS_CONF_EVENT_QUEUE_SIZE - 1);
    for (unsigned i = 0; i < 5; ++i) {
        if (i == 4) {
            group[i].base.thread = process_thread_starter;
            CHECK(process_start(&group[i].base, &args));
        } else {
            CHECK(process_new(&process_type_starter, &group[i]));
        }
        CHECK(!group[i].init);
    }
    process_poll(&group[2].base);
    process_destroy(&group[1].base);
    unsigned old_events = a.events;
    for (unsigned i = 0; i < queued + 12; ++i) process_run();
    CHECK(a.events == old_events + queued);
    for (unsigned i = 0; i < 5; ++i) {
        CHECK(group[i].init == (i != 1) && !group[i].early);
        CHECK(group[i].polls == (i == 2));
    }
    CHECK(group[4].args == &args);
    CHECK(group[1].base.state == PROCESS_STATE_NONE && process_is_idle());
}

/* A child started from the last poll misses that sweep. Its first
 * directed event must wait for INIT, even at the head of the queue. */
PROCESS_DEFINE(parent, "parent", 1, process_starter_t *child;);
PROCESS_THREAD(parent, ev, data)
{
    (void)data;
    if (ev == PROCESS_EVENT_POLL) {
        struct process *child = process_new(&process_type_starter, PROCESS_SELF(parent)->child);
        CHECK(child);
        CHECK(process_post(child, OLD, NULL));
        process_poll(child);
    }
    return PT_WAITING;
}

static void nested_start(void)
{
    process_parent_t a;
    process_starter_t b;
    process_init(NULL);
    CHECK(process_new(&process_type_parent, &a));
    a.child = &b;
    process_run();
    process_poll(&a.base);
    process_run();
    CHECK(!b.init && !b.events && !process_is_idle());
    process_run();
    CHECK(b.init == 1 && b.events == 1 && !b.early && !b.polls);
    process_run();
    CHECK(b.init == 1 && b.polls == 1 && process_is_idle());
}

#if PROCESS_CONF_PIPELINES
struct wake_probe {
    ipc_pipe_t *other;
    unsigned calls;
};

static void check_pair(void *ctx)
{
    struct wake_probe *probe = ctx;
    ++probe->calls;
    CHECK(ipc_pipe_available(probe->other) == 3);
}

static void paired_write(void)
{
    ipc_pipe_t a, b;
    uint8_t x[5], y[5], out[4];
    const uint8_t first[] = {0, 0xc3, 0xa9}, second[] = {3, 2, 1};
    struct wake_probe left = {&b, 0}, right = {&a, 0};
    ipc_pipe_init(&a, x, sizeof x, NULL, NULL);
    ipc_pipe_init(&b, y, sizeof y, NULL, NULL);
    /* Put both writes across the wrap. Leave two slots free on b. */
    CHECK(ipc_pipe_write(&a, first, 3) == 3 && ipc_pipe_discard(&a, 3) == 3);
    CHECK(ipc_pipe_write(&b, second, 3) == 3 && ipc_pipe_discard(&b, 1) == 1);
    a.wake_cb = b.wake_cb = check_pair;
    a.wake_ctx = &left;
    b.wake_ctx = &right;
    CHECK(!ipc_pipe_write_pair(&a, first, 3, &b, second, 3));
    CHECK(!ipc_pipe_write_pair(&b, second, 3, &a, first, 3));
    CHECK(!ipc_pipe_write_pair(&a, first, 1, &a, second, 1));
    CHECK(!ipc_pipe_available(&a) && ipc_pipe_available(&b) == 2);
    CHECK(!left.calls && !right.calls);
    CHECK(ipc_pipe_discard(&b, 2) == 2);
    CHECK(ipc_pipe_write_pair(&a, first, 3, &b, second, 3));
    CHECK(ipc_pipe_write_pair(&a, second, 1, &b, first, 1));
    CHECK(left.calls == 1 && right.calls == 1);
    CHECK(ipc_pipe_read(&a, out, 4) == 4 && !memcmp(out, first, 3) && out[3] == second[0]);
    CHECK(ipc_pipe_read(&b, out, 4) == 4 && !memcmp(out, second, 3) && out[3] == first[0]);
}
#endif

int main(void)
{
#if PROCESS_CONF_PIPELINES
    paired_write();
#endif
    startup();
    nested_start();
    raised(0);
    raised(1);
    raised_under_load();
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
    puts("PASS startup, deferred errors, cleanup, pool reuse, devices, event progress and removal during sweeps");
}
