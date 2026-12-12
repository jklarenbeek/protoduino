// Simulator-only wrapper. These kernels use static storage and no heap.
#if defined(__AVR_ATtiny85__)
#include "../../examples/6-attiny/50-port/50-port.ino"
#else
#include "../../examples/5-systems/42-shell-loader/42-shell-loader.ino"
#endif

extern "C" uint8_t __heap_start[];

// After .bss initialization, before main enables interrupts. Stay below
// our own frame and return address. The simulator reads the pattern back
// at process_new, without any extra calls on the measured stack.
static void __attribute__((constructor, used)) paint_stack()
{
  uintptr_t top = SP;
  for (uintptr_t p = (uintptr_t)__heap_start; p < top; ++p)
    *(volatile uint8_t *)p = 0xa5;
}
