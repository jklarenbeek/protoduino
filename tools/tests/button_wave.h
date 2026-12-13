/* Active-low pin replay in tools/test_button.sh, expressed as logical levels. */
static inline bool button_down_at(uint8_t ms)
{
  return (ms >= 10 && ms < 12) || (ms >= 14 && ms < 40) || (ms >= 42 && ms < 44);
}
