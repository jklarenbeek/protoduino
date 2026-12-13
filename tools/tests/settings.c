/* Exercise the exact slot selector and byte writer used on AVR. */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#define SETTINGS_CONF_AT 5
enum { SETTINGS_COUNT = 3 };
static const uint8_t defaults[] = {11, 22, 33};
static uint8_t cells[24];
static bool ready = true;
static unsigned writes;
static uint16_t address;

static uint8_t settings_storage_read(uint16_t at)
{
  assert(ready && at < sizeof(cells));
  return cells[at];
}
static uint8_t settings_default(uint8_t i) { return defaults[i]; }
static bool settings_storage_ready(void) { return ready; }
static void settings_storage_update(uint16_t at, uint8_t value)
{
  assert(ready && at < sizeof(cells));
  address = at;
  ++writes;
  if (cells[at] == value) return;
  cells[at] = value;
  ready = false;
}

#include <sys/settings_journal.h>

static bool matches(const uint8_t *values)
{
  for (uint8_t i = 0; i < SETTINGS_COUNT; ++i)
    if (setting(i) != values[i]) return false;
  return true;
}

/* Model a reboot after each step, including every possible state of
 * the byte being programmed. Always compare the whole record. */
static void replace(const uint8_t *old, const uint8_t *next)
{
  uint8_t initial[sizeof(cells)];
  memcpy(initial, cells, sizeof(cells));
  for (unsigned cut = 0; cut <= SETTINGS_SLOT_BYTES + 2; ++cut) {
    memcpy(cells, initial, sizeof(cells));
    assert(matches(old));
    static settings_writer_t w, other;
    assert(settings_save(&w, next));
    assert(!settings_save(&w, old) && !settings_change(&other, 0, 0));
    assert(!settings_step(&other));
    settings_cancel(&other);
    for (unsigned i = 0; i < cut; ++i) {
      writes = 0;
      bool done = settings_step(&w);
      assert(done == (i == SETTINGS_SLOT_BYTES + 1));
      assert(writes <= 1);
      if (!ready) {
        uint16_t pos = w.next;
        for (int delay = 0; delay < 8; ++delay) {
          assert(!settings_step(&w) && pos == w.next && writes == 1);
          assert(!settings_save(&other, old));
        }
        ready = true;
        uint8_t actual = cells[address];
        for (unsigned torn = 0; torn <= 255; ++torn) {
          cells[address] = (uint8_t)torn;
          bool committed = i == SETTINGS_SLOT_BYTES && torn == SETTINGS_COMMIT;
          assert(matches(committed ? next : old));
        }
        cells[address] = actual;
      }
    }
    settings_cancel(&w);
    assert(!settings_owner && !w.values && !settings_step(&w));
    assert(matches(cut > SETTINGS_SLOT_BYTES ? next : old));
  }
}

int main(void)
{
  const uint8_t a[] = {40, 50, 60}, b[] = {1, 2, 3}, c[] = {255, 0, 77};
  static settings_writer_t w;
  memset(cells, 0xff, sizeof(cells));
  assert(SETTINGS_EEPROM_BYTES == 12);
  assert(!settings_save(NULL, a) && !settings_save(&w, NULL));
  assert(!settings_change(&w, SETTINGS_COUNT, 0));
  replace(defaults, a);
  replace(a, b);
  replace(b, c); /* invalidate and reuse the older copy */
  uint16_t current = settings_active();
  for (uint8_t i = 0; i < SETTINGS_SLOT_BYTES; ++i) {
    cells[current + i] ^= 1;
    assert(matches(b));
    cells[current + i] ^= 1;
  }
  /* Cancel with a write in flight. A second owner must still wait. */
  assert(settings_save(&w, a));
  assert(!settings_step(&w) && !ready);
  settings_cancel(&w);
  assert(!settings_save(&w, b) && !w.values);
  ready = true;
  assert(matches(c));

  for (unsigned i = 0; i < 260; ++i) {
    uint8_t expected[] = {255, (uint8_t)i, 77};
    assert(settings_change(&w, 1, (uint8_t)i));
    while (!settings_step(&w)) ready = true;
    assert(matches(expected));
    assert(cells[settings_active() + 1] == (uint8_t)(3 + i));
  }
  for (unsigned i = 0; i < sizeof(cells); ++i)
    if (i < SETTINGS_CONF_AT || i >= SETTINGS_CONF_AT + SETTINGS_EEPROM_BYTES)
      assert(cells[i] == 0xff);
  return 0;
}
