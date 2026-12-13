/* ATmega328P. Use the boot section page service to remove the module
 * table entry with the inbox and shared ring full of directed work. */
#include <protoduino.h>
#define MODULE_CONF_SUPPORT 2
#include <sys/module.h>
#include <sys/uart.h>
#include "slot_probe.h"

static uint8_t page[SPM_PAGESIZE];

static bool check_slot()
{
    process_init(NULL);
    module_init();
    if (!flash_is_writable() || module_check(0) != ERR_SUCCESS) return false;
    module_table_write(0, true, page);
    while (process_post(NULL, EVENT_INTERVAL, NULL)) {}
    if (module_autostart() != 1) return false;
    process_slot_probe_t *slot = (process_slot_probe_t *)module_process(0);
    for (unsigned i = 0; i <= PROCESS_CONF_EVENT_QUEUE_SIZE; ++i) process_run();
    if (slot->starts != 1 || !process_is_idle()) return false;
    unsigned queued = 0;
    while (process_post(&slot->base, EVENT_DATA_RECV, NULL)) ++queued;
    if (queued < 2) return false;
    module_table_write(0, false, page);
    process_destroy(&slot->base);
    if (module_is_installed(0) || module_start(0)) return false;
    process_run();
    if (slot->exits != 1 || slot->stale || slot->base.state != PROCESS_STATE_NONE)
        return false;
    module_table_write(0, true, page);
    if (module_autostart() != 1) return false;
    for (unsigned i = 0; i < queued + 2; ++i) process_run();
    return slot->starts == 1 && !slot->stale && !slot->exits && process_is_idle();
}

void setup()
{
    uart0_open(UART_BAUD_9600);
    const char *s = check_slot() ? "PASS module unload and reuse\n<DONE>" : "FAIL slot\n<DONE>";
    while (*s) {
        while (!uart0_tx_is_available()) {}
        uart0_tx_write8(*s++);
    }
}

void loop() {}
