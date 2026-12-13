/* Compiled into a flash slot by module.mjs. The kernel reads the counters
 * in that slot's fixed RAM after unregistering and restarting the module. */
PROCESS_DEFINE(slot_probe, "probe", 2, uint8_t starts, exits, stale;);
PROCESS_THREAD(slot_probe, ev, data)
{
    (void)data;
    process_slot_probe_t *p = PROCESS_SELF(slot_probe);
    if (ev == PROCESS_EVENT_EXIT) {
        ++p->exits;
        return PT_FINALIZED;
    }
    if (ev == PROCESS_EVENT_INIT) ++p->starts;
    if (ev == EVENT_DATA_RECV) ++p->stale;
    return PT_WAITING;
}
