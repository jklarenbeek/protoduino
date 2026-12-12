#ifndef PROTODUINO_SYS_MEM_H
#define PROTODUINO_SYS_MEM_H

#include <stdint.h>
#include <cc.h>

#define FREE_MEM_UNAVAILABLE (-INT32_C(1))

/* Uncommitted bytes at the top of the heap, or FREE_MEM_UNAVAILABLE.
 * AVR uses the current stack pointer unless the heap has a fixed end.
 * Pico SDK newlib uses its linker limit, independent of either core's stack.
 * This snapshot excludes freed blocks below the break. It makes no
 * allowance for future calls, interrupts, allocator headers or margins.
 * Sample in foreground code while both cores are idle with respect to
 * allocation. The SDK's _sbrk(0) can write the break back. */
CC_EXTERN int32_t free_mem(void);

#endif
