#include "mem.h"

#if defined(CC_ARCH_AVR)

/* A sketch with no allocator should not pull in malloc.o just to read
 * its bookkeeping. Undefined weak objects have address zero on AVR. */
extern char __heap_start;
extern char __heap_end __attribute__((weak));
extern char *__brkval __attribute__((weak));
extern char *__malloc_heap_start __attribute__((weak));
extern char *__malloc_heap_end __attribute__((weak));

int32_t free_mem(void)
{
  uintptr_t next, limit;
  if (!&__brkval) {
    next = (uintptr_t)&__heap_start;
    limit = (uintptr_t)&__heap_end;
  } else {
    next = (uintptr_t)__brkval;
    if (!next)
      next = (uintptr_t)(&__malloc_heap_start ? __malloc_heap_start : &__heap_start);
    limit = (uintptr_t)(&__malloc_heap_end ? __malloc_heap_end : &__heap_end);
  }
  if (!limit) {
    /* No concurrent allocation. Only mask interrupts for the SP read. */
    CC_ATOMIC_RESTORE() { limit = SP; }
  }
  /* Do the subtraction as an unsigned address difference, then widen. */
  return limit > next ? (int32_t)(limit - next) : 0;
}

#elif defined(CC_ARCH_RP2) && defined(LIB_PICO_NEWLIB_INTERFACE) && LIB_PICO_NEWLIB_INTERFACE

/* Pico SDK newlib grows the heap from end to __StackLimit. A local
 * variable can live on either core's separate stack in scratch RAM. */
extern char end, __StackLimit;
extern void *_sbrk(int increment);

int32_t free_mem(void)
{
  uintptr_t next = (uintptr_t)_sbrk(0);
  uintptr_t limit = (uintptr_t)&__StackLimit;
  if (next < (uintptr_t)&end || next > limit)
    return FREE_MEM_UNAVAILABLE;
  return (int32_t)(limit - next);
}

#else

int32_t free_mem(void)
{
  return FREE_MEM_UNAVAILABLE;
}

#endif
