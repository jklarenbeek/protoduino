/* Drive the command parser with real process records. */
#include <assert.h>
#include <string.h>
#include <sys/ipc_messages.h>
static struct process device;
#define SHELL_CONF_DEVICE (&device)
#define SHELL_CONF_ECHO 0
#include <mod/shell.h>

PROCESS(dummy, "src", 3);
PROCESS_THREAD(dummy, ev, data)
{
  (void)pt_process; (void)ev; (void)data;
  return PT_WAITING;
}

SHELL_MODULES_BEGIN
  SHELL_MODULE(dummy, dummy)
SHELL_MODULES_END

static process_shell_t console;
static process_dummy_t sink;
static ipc_pipe_t pipe;
#if IPC_CONF_CHANNELS
IPC_CHANNEL(channel, 2);
#endif

static uint8_t command(const char *line)
{
  console.n = 0;
  while (*line) {
    console.byte = *line++;
    shell_key(&console, &console.base);
  }
  console.byte = '\r';
  shell_key(&console, &console.base);
  return console.list;
}

int main(void)
{
  process_init(NULL);
  struct process *src = process_new(&process_type_dummy, &dummy);
  struct process *dst = process_new(&process_type_dummy, &sink);
  process_run();
  dst->name = "dst";
  src->pipeout = &pipe;
  src->has_pipeout = 1;
#if IPC_CONF_CHANNELS
  assert(ipc_bind(&channel, src));
#endif
#if IPC_MESSAGES_ENABLED && !SHELL_CONF_READONLY
  assert(command("sub src dst bogus") == SHELL_SAY_NO);
  assert(command("sub src dst drop extra") == SHELL_SAY_NO);
#if IPC_CONF_ROUTES
  assert(command("sub src dst direct") == SHELL_SAY_OK);
  assert(command("unsub src dst") == SHELL_SAY_OK);
#else
  assert(command("sub src dst direct") == SHELL_SAY_NO);
#endif
#if IPC_CONF_CHANNELS
  assert(command("sub src dst drop") == SHELL_SAY_OK);
#else
  assert(command("sub src dst drop") == SHELL_SAY_NO);
  assert(command("sub src dst") == SHELL_SAY_OK);
#endif
  assert(command("sub src dst") == SHELL_SAY_NO);
  assert(command("unsub src dst all") == SHELL_SAY_NO);
  assert(command("unsub src dst") == SHELL_SAY_OK);
  assert(command("sub src dst") == SHELL_SAY_OK);
#else
  assert(command("sub src dst") == SHELL_SAY_NO);
  assert(command("unsub src dst") == SHELL_SAY_NO);
#if IPC_CONF_CHANNELS
  assert(ipc_subscribe(src, dst, IPC_ALL));
#elif IPC_CONF_ROUTES
  assert(ipc_subscribe(src, dst, IPC_DIRECT));
#endif
#endif
  assert(command("S src dst") == SHELL_SAY_NO);
  assert(command("U src dst") == SHELL_SAY_NO);
  assert(command("subx src dst") == SHELL_SAY_NO);
  assert(command("unsubx src dst") == SHELL_SAY_NO);
  assert(src->state == PROCESS_STATE_CALLED && src->has_pipeout && src->pipeout == &pipe);
#if IPC_MESSAGES_ENABLED
  assert(command("ipc") == 'i');
  console.n = 0;
  shell_more(&console);
  const char *line = IPC_CONF_CHANNELS ? "src => dst all\r\n" : "src => dst direct\r\n";
  assert(console.n == strlen(line) && !memcmp(console.out, line, console.n));
#endif
#if !SHELL_CONF_READONLY
  assert(command("s src") == SHELL_SAY_OK && src->state == PROCESS_STATE_PAUSED);
  assert(command("cont src") == SHELL_SAY_OK && src->state == PROCESS_STATE_CALLED);
  assert(command("u src") == SHELL_SAY_OK && !src->has_pipeout);
#endif
  return 0;
}
