/* Exercises failure paths even before INIT or while output is pending. */
#include <assert.h>
#include <string.h>
#include <sys/process.h>
static struct process device;
#define SHELL_CONF_DEVICE (&device)
#define SHELL_CONF_LINE 56
#define SHELL_CONF_ARGS 1
#define SHELL_CONF_INSTANCES 1
#define SHELL_CONF_NAMES 1
#define SHELL_CONF_SETTINGS 1
#define SHELL_CONF_PIPELINES 1
#define SHELL_CONF_HELP 1
#include <mod/shell.h>

PROCESS_DEFINE(source, "source", 3, uint16_t value;);
PROCESS_DEFINE(filter, "filter", 3, ipc_pipe_t in; uint8_t bytes[8];);
PROCESS_INSTANCE(source, a);
PROCESS_INSTANCE(source, b);
PROCESS_INSTANCE(filter, f);
PROCESS_INSTANCE(filter, sink);
PROCESS_THREAD(source, ev, data)
{
  (void)pt_process; (void)data;
  return ev == PROCESS_EVENT_EXIT ? PT_FINALIZED : PT_WAITING;
}
PROCESS_THREAD(filter, ev, data)
{
  (void)data;
  process_filter_t *p = PROCESS_SELF(filter);
  if (ev == PROCESS_EVENT_INIT) {
    ipc_pipe_init(&p->in, p->bytes, sizeof(p->bytes), NULL, NULL);
    PROCESS_SET_PIPEIN(&p->in);
  }
  return ev == PROCESS_EVENT_EXIT ? PT_FINALIZED : PT_WAITING;
}

static shell_slot_t left, right;
static bool apply(struct process *p, const process_args_t *args)
{
  uint16_t v;
  if (args->argc != 2 || !shell_arg_uint(args, 0, 1, 999, &v)) return false;
  if (p) ((process_source_t *)p)->value = v;
  return true;
}

static const char usage[] CC_PROGMEM = "source number label (two required words, including a UTF-8 label)\r\n";
SHELL_MODULES_BEGIN
  SHELL_MODULE_ARGS_HELP(source, a, left, apply, usage)
  SHELL_MODULE_ARGS_HELP(source, b, right, apply, usage)
  SHELL_MODULE(filter, f)
  SHELL_MODULE(filter, sink)
SHELL_MODULES_END

static process_shell_t sh;
static void key(uint8_t c)
{
  sh.n = 0;
  sh.byte = c;
  shell_key(&sh, &sh.base);
}
static uint8_t cmd(const char *s)
{
  while (*s) key((uint8_t)*s++);
  key('\r');
  return sh.list;
}
static void pump(void)
{
  for (int i = 0; i < 6; ++i) {
    process_run();
#if !SHELL_CONF_READONLY
    if (sh.list == SHELL_SAY_CONNECT) shell_link(&sh);
#endif
  }
}
static void response(const char *expected)
{
  while (sh.list != SHELL_SAY_PROMPT) {
    sh.n = 0;
    shell_more(&sh);
    assert(sh.n && strlen(expected) >= sh.n && !memcmp(sh.out, expected, sh.n));
    expected += sh.n;
  }
  assert(!*expected);
}
int main(void)
{
  process_init(NULL);
  assert(cmd("help source") == SHELL_SAY_HELP);
  response(usage);
  assert(cmd("help 1") == SHELL_SAY_HELP);
  response(usage);
  assert(cmd("help missing") == SHELL_SAY_NO);
#if SHELL_CONF_READONLY
  assert(cmd("run source 1 bad") == SHELL_SAY_NO);
  assert(cmd("source 1 x | filter") == SHELL_SAY_NO);
  assert(cmd("set source 1 bad") == SHELL_SAY_NO);
  pump();
  assert(!a.base.state && !f.base.state);
#else
  assert(cmd("run source fast 1 'a|b'") == SHELL_SAY_OK);
  assert(cmd("set fast 3 c") == SHELL_SAY_NO);
  assert(cmd("run source fast 1 duplicate") == SHELL_SAY_NO);
  assert(cmd("run source filter 1 conflict") == SHELL_SAY_NO);
  assert(cmd("run source @slow 2 x") == SHELL_SAY_OK);
  assert(cmd("run source next 3 y") == SHELL_SAY_NO);
  pump();
  assert(a.value == 1 && b.value == 2);
  assert(cmd("kill source") == SHELL_SAY_NO);
  assert(cmd("stop slow") == SHELL_SAY_OK);
  assert(cmd("set slow 1000 x") == SHELL_SAY_NO);
  assert(cmd("set slow 3 '21°C x'") == SHELL_SAY_OK);
  assert(b.value == 3 && a.value == 1 && !strcmp(right.args.argv[1], "21°C x"));
  assert(cmd("set slow 4") == SHELL_SAY_NO && b.value == 3);
  assert(cmd("show slow") == SHELL_SAY_VALUES);
  response("3 \"21°C x\"\r\n");
  assert(cmd("show fast") == SHELL_SAY_VALUES);
  response("1 \"a|b\"\r\n");
  assert(cmd("kill fast") == SHELL_SAY_OK);
  pump();
  assert(!shell_lookup("fast", 4));
  const char *bad[] = {"source 1 x | missing", "source 1 x |", "| filter",
    "source 1 x || filter", "source 1 x | filter | 3 | extra",
    "source @bad 1 x | bad", "filter | slow"};
  for (size_t i = 0; i < sizeof(bad) / sizeof(*bad); ++i) {
    cmd(bad[i]);
    pump();
    assert(sh.list == SHELL_SAY_NO && !a.base.state && !f.base.state && !sink.base.state);
    assert(b.base.state == PROCESS_STATE_PAUSED && b.value == 3);
  }
  assert(cmd("cont slow") == SHELL_SAY_OK);
  assert(cmd("filter | slow") == SHELL_SAY_CONNECT);
  pump();
  assert(sh.list == SHELL_SAY_NO && !f.base.state && b.base.state == PROCESS_STATE_CALLED);
  assert(cmd("run source fast 4 x | filter | 3") == SHELL_SAY_CONNECT);
  pump();
  assert(sh.list == SHELL_SAY_OK && a.base.pipeout == &f.in && f.base.pipeout == &sink.in);
  assert(cmd("write filter a|b") == SHELL_SAY_OK);
  assert(ipc_pipe_available(&f.in) == 3);
  assert(cmd("kill filter") == SHELL_SAY_OK);
  pump();
  assert(!a.base.has_pipeout && !f.base.state && sink.base.state);
#endif
  return 0;
}
