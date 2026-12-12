/* The timed loop never allocates. The separate heap tests run afterwards
 * on one core with no other allocator users. */
#include <sys/mem.h>
#include <sys/uart.h>

#if defined(__AVR__)
#include <stdlib.h>
#include <avr/eeprom.h>
#include <avr/fuse.h>
// Simulator only. Retain fuse, EEPROM and .noinit bytes for the size check.
FUSES = { 0xff, 0xff, 0xff };
static volatile uint8_t EEMEM saved[7];
static volatile uint8_t retained[5] __attribute__((section(".noinit")));
#elif defined(TEST_BAD_BREAK)
// Exercise data copied out to both scratch banks, separate from the
// stack reservations and the heap in main RAM.
static volatile uint32_t x __attribute__((section(".scratch_x.test"))) = 17;
static volatile uint32_t y __attribute__((section(".scratch_y.test"))) = 23;
static uintptr_t fake_break;
extern "C" char __StackLimit;
extern "C" void *_sbrk(int) { return (void *)fake_break; }
#else
extern "C" void *_sbrk(int);
#endif

static void send(const char *text)
{
  while (*text) {
    while (!uart0_tx_is_available()) {}
    uart0_tx_write8((uint8_t)*text++);
  }
}

static void number(uint32_t n)
{
  char buf[11], *p = buf + sizeof(buf);
  *--p = 0;
  do {
    *--p = '0' + n % 10;
    n /= 10;
  } while (n);
  send(p);
}

static bool check_memory()
{
#if defined(__AVR__)
  retained[0] = eeprom_read_byte((const uint8_t *)&saved[0]);
  // Both entry states must survive the snapshot.
  cli();
  int32_t masked = free_mem();
  bool restored = !CC_IRQ_ENABLED();
  sei();
  if (!restored || masked <= 0 || free_mem() <= 0 || !CC_IRQ_ENABLED())
    return false;
#elif defined(TEST_BAD_BREAK)
  if (x != 17 || y != 23) return false;
  fake_break = UINTPTR_MAX;
  if (free_mem() != FREE_MEM_UNAVAILABLE) return false;
  fake_break = 0;
  if (free_mem() != FREE_MEM_UNAVAILABLE) return false;
  fake_break = (uintptr_t)&__StackLimit;
  return free_mem() == 0;
#endif

  const int32_t first = free_mem();
  uint32_t sum = 0, start = micros();
  for (unsigned i = 0; i < 512; ++i) {
    __asm__ volatile ("" ::: "memory");
    sum += free_mem();
  }
  uint32_t us = micros() - start;
  send("gap ");
  number(first);
  send(" us/512 ");
  number(us);
  send("\n");
  if (first <= 0 || sum != (uint32_t)first * 512u) return false;

#if defined(__AVR__) && defined(TEST_ALLOCATOR)
  // Simulate an external heap. Never access a byte of the fake range.
  char *base = __malloc_heap_start, *limit = __malloc_heap_end;
  __malloc_heap_start = (char *)0x3000;
  __malloc_heap_end = (char *)0xc000;
  if (free_mem() != 36864L) return false;
  __malloc_heap_end = __malloc_heap_start;
  if (free_mem() != 0) return false;
  __malloc_heap_start = base;
  __malloc_heap_end = limit;
  void *p = malloc(24);
  if (!p) return false;
  __asm__ volatile ("" :: "r"(p) : "memory");
  int32_t left = free_mem();
  free(p);
  return left > 0 && first - left >= 24;
#elif defined(__AVR__)
  return first < (int32_t)RAMEND;
#elif !defined(TEST_BAD_BREAK)
  // Newlib's break is below the separate scratch-bank stacks.
  if (first <= 65535 || _sbrk(32) == (void *)-1) return false;
  int32_t left = free_mem();
  return _sbrk(-32) != (void *)-1 && left == first - 32 && free_mem() == first;
#endif
}

void setup()
{
  uart0_open(UART_BAUD_9600);
  send(check_memory() ? "PASS\n<DONE>" : "FAIL\n<DONE>");
}

void loop() {}
