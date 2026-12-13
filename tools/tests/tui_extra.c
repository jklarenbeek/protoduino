#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <lib/tui/tui.h>

static tui_context_t ui;
static tui_screen_t screen;
static tui_cell_t visible[TUI_SCREEN_CELLS(3, 10)], desired[30];
static tui_canvas_t canvas;
static ipc_pipe_t tx;
static uint8_t bytes[128];
static mcurses_t terminal;
static char output[600];
static size_t used;

static void present(void)
{
  tui_screen_result_t rc;
  used = 0;
  unsigned steps = 0;
  do {
    rc = tui_canvas_step(&screen, &canvas, &terminal);
    assert(rc != TUI_SCREEN_ERROR && ++steps < 50);
    used += ipc_pipe_read(&tx, (uint8_t *)output + used, sizeof(output) - used);
  } while (rc != TUI_SCREEN_DONE);
  assert(used < sizeof(output));
  output[used] = 0;
  assert(!memcmp(desired, visible, sizeof(desired)));
}

static void profiles(void)
{
  assert(tui_screen_width("é", 3, false) == 1);
  assert(tui_screen_width("界", 3, true) == 2);
#if TUI_SCREEN_WIDTH_PROFILE
  const char *samples[] = {"👩‍💻","👍🏽","🇳🇱","❤️","1️⃣","👨‍👩‍👧‍👦"};
#if TUI_SCREEN_GLYPH_BYTES >= 25
#if TUI_SCREEN_WIDTH_PROFILE == TUI_WIDTH_KONSOLE
  const uint8_t widths[] = {2,2,2,2,2,2};
#else
  const uint8_t widths[] = {4,4,2,1,1,8};
#endif
  for (uint8_t i = 0; i < 6; ++i) {
    tui_canvas_clear(&canvas, 0);
    uint8_t len = strlen(samples[i]), w = widths[i];
    assert(tui_screen_width(samples[i], len, true) == w);
    assert(tui_canvas_text(&canvas, 10-w, 1, samples[i], len, false, 1) == w);
    present();
    assert(strstr(output, samples[i]));
    present();
    assert(!used);
#ifdef TUI_TERMINAL_PROBE
    /* Send the real canvas bytes at and just beyond the clipping edge.
     * Each line starts with the expected cursor advance. */
    for (uint8_t bound = w; bound >= w-1 && bound; --bound) {
      tui_canvas_clear(&canvas, 0);
      uint8_t advance = tui_canvas_text(&canvas, 10-bound, 0, samples[i], len, false, 1);
      printf("%u ", (unsigned)advance);
      for (uint8_t col = 10-bound; col < 10-bound + advance; ++col)
        for (size_t j = 0; j < sizeof(desired[col].utf8) && desired[col].utf8[j]; ++j)
          putchar((unsigned char)desired[col].utf8[j]);
      putchar('\n');
    }
#endif
    if (w == 2) assert(!tui_canvas_text(&canvas, 9, 0, samples[i], len, false, 1));
  }
#else
  assert(tui_canvas_text(&canvas, 0, 0, samples[2], 8, false, 0) == 1);
  assert(desired[0].utf8[0] == '?');
#endif
#endif
}

static void edits(void)
{
  tui_canvas_clear(&canvas, 0);
  assert(!tui_canvas_line(&canvas, 0, 0, 10, 0, '-', 5));
  assert(tui_canvas_line(&canvas, 9, 2, 0, 0, 'x', 1));
  assert(desired[0].utf8[0] == 'x' && desired[29].utf8[0] == 'x');
  assert(tui_canvas_text(&canvas, 3, 1, "界!", 4, false, 1) == 3);
  assert(!desired[14].utf8[0]);
  assert(tui_canvas_line(&canvas, 4, 1, 4, 1, 'Y', 2));
  assert(desired[13].utf8[0] == ' ' && desired[14].utf8[0] == 'Y');
  present();
  tui_canvas_scroll(&canvas, 1, 3);
  assert(desired[4].utf8[0] == 'Y' && desired[29].attr == 3);
  present();
  tui_canvas_scroll(&canvas, -1, 4);
  assert(desired[14].utf8[0] == 'Y' && desired[0].attr == 4);
  tui_canvas_scroll(&canvas, INT16_MIN, 6);
  for (int i = 0; i < 30; ++i) assert(desired[i].utf8[0] == ' ' && desired[i].attr == 6);
  present();
  present();
  assert(used == 0);
}

static tui_mouse_t mouse;
static unsigned events, keys;
static void handle(void *unused, const ansi_csi_t *c)
{
  (void)unused;
  if (tui_mouse_decode(c, &mouse)) ++events;
  else if (ansi_key_from_csi(c, NULL)) ++keys;
}
static void controls(void)
{
  ansi_handlers_t callbacks = { .on_csi = handle };
  ansi_parser_t parser;
  ansi_parser_init(&parser, &callbacks, NULL, NULL, 0);
  const char *samples = "\033[A\033[<0;0;1M\033[<256;1;2M\033[<2;3;600m\033[<1;2;3;4M"
                        "\033[<0;4;2M\033[<35;5;2M\033[<64;5;3M\033[<4;5;2m";
  for (const char *p = samples; *p; ++p) ansi_parse(&parser, *p);
  assert(events == 4 && keys == 1 && mouse.released && mouse.code == TUI_MOUSE_SHIFT);
  assert(mouse.x == 4 && mouse.y == 1);
  assert(tui_mouse_reporting(&tx, true, true) && tui_mouse_reporting(&tx, false, true));
  assert(ipc_pipe_read(&tx, (uint8_t *)output, sizeof(output)) == 32);
  assert(!memcmp(output, "\033[?1006h\033[?1002h\033[?1006l\033[?1002l", 32));
  assert(ipc_pipe_init(&tx, bytes, 16, NULL, NULL) == ERR_SUCCESS);
  assert(!tui_mouse_reporting(&tx, true, false) && !ipc_pipe_available(&tx));
  tui_init(&ui, 3, 10);
  ui.elem_count = 3;
  for (int i = 0; i < 3; ++i) {
    ui.elements[i].flags = TUI_FLAG_FOCUSABLE | TUI_FLAG_VISIBLE;
    ui.elements[i].x = i * 2;
    ui.elements[i].y = 1;
    ui.elements[i].w = i == 2 ? 255 : 5;
    ui.elements[i].h = 1;
  }
  for (int pass = 0; pass < 3; ++pass) {
    uint8_t row[10];
    for (uint8_t y = 0; y < 3; ++y) {
      assert(!tui_hit_row(&ui, y, row, 9));
      assert(tui_hit_row(&ui, y, row, 10));
      for (uint8_t x = 0; x < 10; ++x) assert(tui_hit_test(&ui, x, y) == row[x]);
    }
    assert(tui_hit_test(&ui, mouse.x, mouse.y) == 2-pass);
    ui.elements[2-pass].flags = pass ? TUI_FLAG_VISIBLE : TUI_FLAG_FOCUSABLE;
  }
  assert(tui_hit_test(&ui, 10, 1) == TUI_INDEX_NONE);
}

int main(void)
{
  assert(ipc_pipe_init(&tx, bytes, 64, NULL, NULL) == ERR_SUCCESS);
  mcurses_init(&terminal, &tx, NULL, 3, 10);
  assert(tui_screen_init(&screen, visible, TUI_SCREEN_CELLS(3, 10), 3, 10));
  assert(!tui_canvas_init(&canvas, desired, 29, 3, 10));
  assert(tui_canvas_init(&canvas, desired, 30, 3, 10));
  profiles();
  edits();
  controls();
  return 0;
}
