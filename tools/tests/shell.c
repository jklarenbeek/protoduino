/* Drive the same line parser, scheduler and pipes as a serial terminal. */
#include <assert.h>
#include <string.h>
#include <sys/process.h>
static struct process device;
#define SHELL_CONF_DEVICE (&device)
#define SHELL_CONF_ECHO 0
#include <mod/shell.h>

PROCESS_DEFINE(probe, "probe", 3, process_args_t *received; uint16_t number;);
PROCESS_INSTANCE(probe, first);
PROCESS_INSTANCE(probe, second);

PROCESS_THREAD(probe, ev, data)
{
  if (ev == PROCESS_EVENT_INIT) PROCESS_SELF(probe)->received = data;
  return ev == PROCESS_EVENT_EXIT ? PT_FINALIZED : PT_WAITING;
}

#if SHELL_CONF_ARGS
static shell_slot_t one;
static bool checked(struct process *p, const process_args_t *a)
{
  uint16_t number;
  if (a->argc != 2 || !shell_arg_uint(a, 0, 1, 1000, &number)) return false;
  if (p) ((process_probe_t *)p)->number = number;
  return true;
}
#endif
SHELL_MODULES_BEGIN
#if SHELL_CONF_ARGS
  SHELL_MODULE_ARGS(probe, first, one, checked)
#else
  SHELL_MODULE(probe, first)
#endif
  SHELL_MODULE(probe, second)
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

int main(void)
{
  process_init(NULL);
  const char *bad[] = {"run", "run 20", "run 1xyz", "run 65536", "run 1 foo",
                       "run -1", "run 1                       discarded"};
  for (size_t i = 0; i < sizeof(bad) / sizeof(*bad); ++i)
    assert(cmd(bad[i]) == SHELL_SAY_NO);
  key('r'); key(' '); key('1'); key(0); key(8);
  assert(cmd("") == SHELL_SAY_NO);
  assert(first.base.state == PROCESS_STATE_NONE && second.base.state == PROCESS_STATE_NONE);

  process_args_t a;
  char text[24];
  assert(shell_parse_args(&a, text, sizeof(text), "  65535 \"a b\" c\\ d ''"));
  assert(a.argc == 4 && !strcmp(a.argv[1], "a b") && !strcmp(a.argv[2], "c d") && !strcmp(a.argv[3], ""));
  uint16_t number;
  assert(shell_arg_uint(&a, 0, 0, 65535, &number) && number == 65535);
  assert(!shell_parse_args(&a, text, sizeof(text), "1 2 3 4 5"));
  assert(!shell_parse_args(&a, text, sizeof(text), "bad\\"));
  assert(!shell_parse_args(&a, text, sizeof(text), "'open"));
  assert(!shell_parse_args(&a, text, 2, "ab"));
  assert(shell_parse_args(&a, text, 3, "ab"));
#if SHELL_CONF_ARGS
  assert(cmd("run 0 0 bad") == SHELL_SAY_NO);
  assert(cmd("run 0 1001 bad") == SHELL_SAY_NO);
  assert(cmd("run 0 1x bad") == SHELL_SAY_NO);
#if SHELL_CONF_NAMES
  assert(cmd("run probe 5 '21°C x'") == SHELL_SAY_OK);
#else
  assert(cmd("run 0 5 '21°C x'") == SHELL_SAY_OK);
#endif
  assert(cmd("run 0 42 overwrite") == SHELL_SAY_NO);
  assert(first.number == 5 && !first.received);
  process_run();
  assert(first.received == &one.args && !strcmp(first.received->argv[1], "21°C x"));
#else
  assert(cmd("run 0 5 bad") == SHELL_SAY_NO);
#if !SHELL_CONF_NAMES
  assert(cmd("run probe") == SHELL_SAY_NO);
#endif
  assert(cmd("r 0") == SHELL_SAY_OK);
  process_run();
  assert(!first.received);
#endif
  ipc_pipe_t pipe;
  uint8_t buf[8], out[8];
  assert(ipc_pipe_init(&pipe, buf, sizeof(buf), NULL, NULL) == ERR_SUCCESS);
  first.base.pipein = &pipe;
  first.base.has_pipein = 1;
  assert(cmd("write probe abcdef°") == SHELL_SAY_NO);
  assert(!ipc_pipe_available(&pipe));
  assert(cmd("write probe 123456") == SHELL_SAY_OK);
  assert(cmd("write probe °") == SHELL_SAY_NO);
  assert(ipc_pipe_read(&pipe, out, 5) == 5);
  assert(cmd("write probe 21°C") == SHELL_SAY_OK);
  assert(ipc_pipe_read(&pipe, out, 6) == 6 && !memcmp(out, "621°C", 6));
  return 0;
}
