// file: ./src/mod/shell.h

#ifndef __MOD_SHELL_H__
#define __MOD_SHELL_H__

/* shell: a command line for the processes of a running system.
 *
 * The shell is a process like any other. It reads a line from its input,
 * carries it out and writes the answer to its output. "ps" and "p" are
 * the same. Spell "sub" and "unsub" in full to distinguish stop and unjoin.
 *
 *   ps                 processes: name, state, priority
 *                      I started  R running  W waiting  P paused  X ending
 *   stop <name>        pause a process: it gets no events until "cont"
 *   cont <name>        let a paused process continue
 *   kill <name>        end a process
 *   mods               modules that can be run: number, name, + when running
 *   run <id> [args]    start a module by number or optional name
 *   get <number>       receive a module into a flash slot (XMODEM-CRC)   [1]
 *   del <number>       end the module of a flash slot and take it out    [1]
 *   ipc                pipes "ticker > blink" and messages "temp => led all"
 *   sub <a> <b> [mode] subscribe b to messages from a
 *   unsub <a> <b>      remove just this subscription
 *   join <a> <b>       connect the output of a to the input of b
 *   unjoin <a>         take the output of a away
 *   write <name> text  write text to the input of a process
 *   log                what the kernel logged: name, severity, event, code
 *
 * - The modules are the process types the sketch lists between
 *   SHELL_MODULES_BEGIN and SHELL_MODULES_END, each with the instance it
 *   runs in.
 * - The flash slots come first in the list when the sketch includes
 *   <sys/module.h> with MODULE_CONF_SUPPORT set before this header, so the
 *   number of a slot in the list is the number of the slot. A slot shows
 *   the name of its module, or "(free)".
 * - [1] when the sketch includes <mod/loader.h> before this header. "get"
 *   hands the line to the loader: send the .elf file of the module with
 *   XMODEM-CRC, and the shell is back when the loader ends, with "ok" when
 *   the module is in its slot and running.
 * - With SHELL_CONF_READONLY the shell is a monitor: "ps", "mods", "ipc"
 *   and "log" are all it knows, so whoever sits at the line can look at
 *   the system and cannot change it.
 * - The line the shell talks on is the device SHELL_CONF_DEVICE, by default
 *   serial_process0_proc. The device has to be started before the shell.
 * - Give the shell to process_init() as the logger and "log" has something
 *   to show.
 * - Needs the tick (sys/tick.h): its answers wait for room in the pipe.
 * - No static variables.
 */

#include <sys/process.h>
#if IPC_MESSAGES_ENABLED
#include <sys/ipc_messages.h>
#endif
#if defined(__AVR__)
#include <avr/pgmspace.h>
#endif

#ifndef SHELL_CONF_LINE
#if IPC_MESSAGES_ENABLED
#define SHELL_CONF_LINE 40
#else
#define SHELL_CONF_LINE 24
#endif
#endif

#if SHELL_CONF_LINE < 16 || SHELL_CONF_LINE > 254
#error "SHELL_CONF_LINE must be 16..254 bytes"
#endif

#ifndef SHELL_CONF_ECHO
#define SHELL_CONF_ECHO 1
#endif

// flag for a shell that only shows: no command that changes anything.
#ifndef SHELL_CONF_READONLY
#define SHELL_CONF_READONLY 0
#endif

#include "shell/args.h"
#ifndef SHELL_CONF_NAMES
#define SHELL_CONF_NAMES 0
#endif
#ifndef SHELL_CONF_ARGS
#define SHELL_CONF_ARGS 0
#endif
#ifndef SHELL_CONF_SETTINGS
#define SHELL_CONF_SETTINGS 0
#endif
#if SHELL_CONF_SETTINGS && !SHELL_CONF_ARGS
#error "SHELL_CONF_SETTINGS needs SHELL_CONF_ARGS"
#endif
#include "shell/presets.h"
#include "shell/edit.h"
#ifndef SHELL_CONF_SCRIPTING
#define SHELL_CONF_SCRIPTING 0
#endif
#ifndef SHELL_CONF_AUTOSTART
#define SHELL_CONF_AUTOSTART 0
#endif
#if SHELL_CONF_SCRIPTING && !SHELL_CONF_READONLY
#define SHELL_SCRIPTS 1
#define SHELL_SCRIPT_FIELDS const char *script; struct process *pending;
#ifdef SHELL_CONF_SCRIPT
static const char shell_script[] CC_PROGMEM = SHELL_CONF_SCRIPT;
#elif SHELL_CONF_AUTOSTART
#error "Provide SHELL_CONF_SCRIPT to start a script at boot"
#endif
#else
#define SHELL_SCRIPTS 0
#define SHELL_SCRIPT_FIELDS
#endif
#ifndef SHELL_CONF_HELP
#define SHELL_CONF_HELP 0
#endif
#ifndef SHELL_CONF_PIPELINES
#define SHELL_CONF_PIPELINES 0
#endif
#if SHELL_CONF_PIPELINES && (PROCESS_CONF_PIPELINES_MAX_STAGES < 2 || PROCESS_CONF_PIPELINES_MAX_STAGES > 254)
#error "Set PROCESS_CONF_PIPELINES_MAX_STAGES to 2..254"
#endif
#if SHELL_CONF_PIPELINES && !SHELL_CONF_READONLY
#define SHELL_CHAINS 1
#define SHELL_SAY_CONNECT '|'
#define SHELL_CHAIN_FIELDS struct process *stages[PROCESS_CONF_PIPELINES_MAX_STAGES]; uint8_t count, owned;
#else
#define SHELL_CHAINS 0
#define SHELL_CHAIN_FIELDS
#endif
#ifndef SHELL_CONF_INSTANCES
#define SHELL_CONF_INSTANCES 0
#endif
#ifndef SHELL_CONF_ALIAS
#define SHELL_CONF_ALIAS 10
#endif
#if SHELL_CONF_INSTANCES && (!SHELL_CONF_ARGS || SHELL_CONF_ALIAS < 2 || SHELL_CONF_ALIAS > SHELL_CONF_LINE)
#error "Named instances need SHELL_CONF_ARGS and 2..SHELL_CONF_LINE alias bytes"
#endif
#ifndef SHELL_CONF_ARG_BYTES
#define SHELL_CONF_ARG_BYTES 24
#endif

#ifndef SHELL_CONF_DEVICE
#include <sys/process/serial.h>
#define SHELL_CONF_DEVICE (&serial_process0_proc.base)
#endif

// what the sketch brought along
#if defined(MODULE_CONF_SUPPORT) && MODULE_CONF_SUPPORT > 0
#define SHELL_SLOTS MODULE_CONF_SLOTS
#else
#define SHELL_SLOTS 0
#endif
#if defined(__MOD_LOADER_H__) && !SHELL_CONF_READONLY
#define SHELL_LOADER 1
#else
#define SHELL_LOADER 0
#endif

/* ------------------------------------------------------------------ */
/* The modules a shell can run                                         */
/* ------------------------------------------------------------------ */

#if SHELL_CONF_ARGS
/* Each instance owns its arguments through INIT and subsequent commands. */
typedef struct {
  process_args_t args;
  char text[SHELL_CONF_ARG_BYTES];
#if SHELL_CONF_INSTANCES
  char alias[SHELL_CONF_ALIAS];
#endif
} shell_slot_t;
/* Check without side effects when p is NULL. Apply accepted values to a
 * freshly cleared instance before INIT, or during a live configuration. */
typedef bool (*shell_config_fn)(struct process *p, const process_args_t *args);
#endif

typedef struct shell_module {
  const process_type_t *type;     /* what to run        */
  struct process       *instance; /* where it runs      */
#if SHELL_CONF_ARGS
  shell_slot_t *slot;
  shell_config_fn configure;
#endif
#if SHELL_CONF_HELP
  const char *usage;
#endif
} shell_module_t;

extern const shell_module_t shell_modules[];
extern const uint8_t        shell_module_count;

#define SHELL_MODULES_BEGIN const shell_module_t shell_modules[] CC_PROGMEM = {
#if SHELL_CONF_HELP
#define SHELL_USAGE(usage) , usage
#else
#define SHELL_USAGE(usage)
#endif
#if SHELL_CONF_ARGS
#define SHELL_CONFIG(slot, fn) , slot, fn
#define SHELL_MODULE_ARGS_HELP(name, instance, storage, config, usage) \
  { &process_type_##name, &(instance).base, &(storage), config SHELL_USAGE(usage) },
#define SHELL_MODULE_ARGS(name, instance, storage, config) \
  SHELL_MODULE_ARGS_HELP(name, instance, storage, config, NULL)
#else
#define SHELL_CONFIG(slot, fn)
#endif
#define SHELL_MODULE_HELP(name, instance, usage) \
  { &process_type_##name, &(instance).base SHELL_CONFIG(NULL, NULL) SHELL_USAGE(usage) },
#define SHELL_MODULE(name, instance) SHELL_MODULE_HELP(name, instance, NULL)
#define SHELL_MODULES_END \
  }; \
  const uint8_t shell_module_count = sizeof(shell_modules) / sizeof(shell_modules[0]);

/* ------------------------------------------------------------------ */
/* The process                                                         */
/* ------------------------------------------------------------------ */

PROCESS_DEFINE(shell, "shell", 2,
  SHELL_CHAIN_FIELDS
  SHELL_NV_FIELDS
  SHELL_SCRIPT_FIELDS
  SHELL_EDIT_FIELDS
  char            line[SHELL_CONF_LINE]; /* the command                    */
  char            out[SHELL_CONF_LINE];  /* one line of the answer         */
  uint8_t         len;                   /* characters in line             */
  uint8_t         n;                     /* characters in out              */
  uint8_t         i;                     /* where a list has got to        */
  uint8_t         list;                  /* what the answer still has to say */
  uint8_t         byte;
  struct process *it;                    /* where a walk has got to        */
  const char     *text;                  /* where a text in flash has got to */
);

static const char shell_help[] CC_PROGMEM =
#if SHELL_CONF_HELP
  "help "
#endif
#if SHELL_CONF_READONLY
  "ps mods ipc log"
#else
  "ps stop cont kill mods run ipc join unjoin write log"
#if SHELL_CONF_SETTINGS
  " set show"
#ifdef SHELL_SAY_NV
  " save load"
#endif
#endif
#if SHELL_SCRIPTS && defined(SHELL_CONF_SCRIPT)
  " script"
#endif
#if SHELL_CHAINS
  " |"
#endif
#if IPC_MESSAGES_ENABLED
  " sub unsub"
#if IPC_CONF_BROKER
  " topic"
#endif
#endif
#if SHELL_LOADER
  " get del"
#endif
#endif
  "\r\n";
static const char shell_states[] CC_PROGMEM = "?IRWXP??";

static void shell_put(process_shell_t *s, char c)
{
  if (s->n < sizeof(s->out))
    s->out[s->n++] = c;
}

static void shell_eol(process_shell_t *s)
{
  shell_put(s, '\r');
  shell_put(s, '\n');
}

static void shell_hex(process_shell_t *s, uint8_t v)
{
  uint8_t d = v >> 4;
  shell_put(s, (char)(d < 10 ? '0' + d : 'a' - 10 + d));
  d = v & 15;
  shell_put(s, (char)(d < 10 ? '0' + d : 'a' - 10 + d));
}

// a text in flash, such as the name of a process
static void shell_text(process_shell_t *s, const char *text)
{
  char c;

  if (text == NULL)
  {
    shell_put(s, '?');
    return;
  }
  while ((c = (char)pgm_read_byte(text++)) != 0)
    shell_put(s, c);
}

// the n-th word of the line, 0 being the command; its length, 0 if none
static uint8_t shell_word(const process_shell_t *s, uint8_t n, const char **word)
{
  const char *p = s->line;
  uint8_t len;

  for (;;)
  {
    while (*p == ' ')
      p++;
    for (len = 0; p[len] != 0 && p[len] != ' '; len++) { }
    if (n-- == 0 || len == 0)
      break;
    p += len;
  }
  *word = p;
  return len;
}

#include "shell/instances.h"

// the first letter of the command
static uint8_t shell_first(const process_shell_t *s)
{
  const char *word;

  uint8_t n = shell_word(s, 0, &word);
#if SHELL_SCRIPTS
  if (n > 1) {
    const char *names = shell_help;
    while (pgm_read_byte(names) > ' ') {
      const char *first = names;
      while (pgm_read_byte(names) > ' ') ++names;
      if (names - first == n && !strncmp_P(word, first, n)) break;
      if (pgm_read_byte(names) != ' ') return '!';
      ++names;
    }
  }
#endif
  /* Disabled extensions must never fall through to stop or log. */
  if (n > 1 && *word == 's' && word[1] != 'u' &&
      (n != 4 || strncmp_P(word, PSTR("stop"), 4))) return '!';
  if (n > 1 && *word == 'l' && (n != 3 || strncmp_P(word, PSTR("log"), 3))) return '!';
  /* Even with messaging off, a subscription must never stop a process
   * or take its pipe away. Keep the existing s and u shortcuts. */
  if ((word[0] == 's' && word[1] == 'u') ||
      (word[0] == 'u' && word[1] == 'n' && word[2] == 's'))
    return '!';
  return (uint8_t)word[0];
}

#if !SHELL_CONF_READONLY
// the process the n-th word names
static struct process *shell_process(const process_shell_t *s, uint8_t n)
{
  const char *word;
  uint8_t len = shell_word(s, n, &word);

  return len ? shell_lookup(word, len) : NULL;
}
#endif

// the pipe a process writes into, and the one that is written to reach it.
// A device publishes them the other way round (see process_connect()).
static ipc_pipe_t *shell_pipe(const struct process *p, uint8_t into)
{
  if ((p->type == PROCESS_TYPE_DEVICE) != (into != 0))
    return p->has_pipeout ? p->pipeout : NULL;
  return p->has_pipein ? p->pipein : NULL;
}

// a module of the list
static const process_type_t *shell_module(uint8_t i, struct process **instance)
{
  *instance = (struct process *)pgm_read_ptr(&shell_modules[i].instance);
  return (const process_type_t *)pgm_read_ptr(&shell_modules[i].type);
}

/* One line of a list each. They are plain functions on purpose: a local
 * variable does not survive a wait, and in C++ a thread may not even resume
 * behind the initialisation of one. So the thread at the end only loops
 * and waits, and everything that needs locals happens in functions. */

static void shell_line_process(process_shell_t *s, const struct process *p)
{
  shell_name(s, p);
  while (s->n < 9)
    shell_put(s, ' ');
  shell_put(s, (char)pgm_read_byte(&shell_states[p->state]));
  shell_put(s, ' ');
  shell_put(s, (char)('0' + p->prio));
  shell_eol(s);
}

#if SHELL_SLOTS
static const char shell_free[] CC_PROGMEM = "(free)";
#endif

static void shell_line_module(process_shell_t *s, uint8_t i)
{
  struct process *instance;
  const process_type_t *type;

  if (i >= 100) shell_put(s, '0' + i / 100);
  if (i >= 10) shell_put(s, '0' + i / 10 % 10);
  shell_put(s, '0' + i % 10);
  shell_put(s, ' ');
#if SHELL_SLOTS
  if (i < SHELL_SLOTS)
  {
    // a flash slot
    if (!module_is_installed(i))
    {
      shell_text(s, shell_free);
      shell_eol(s);
      return;
    }
    type = module_type(i);
    instance = module_process(i);
  }
  else
#endif
  type = shell_module(i - SHELL_SLOTS, &instance);
  shell_text(s, (const char *)pgm_read_ptr(&type->name));
  shell_put(s, ' ');
  shell_put(s, instance->state != PROCESS_STATE_NONE ? '+' : '-');
  shell_eol(s);
}

// "a > b" when somebody reads what p writes; nothing otherwise
static void shell_line_ipc(process_shell_t *s, const struct process *p)
{
  ipc_pipe_t *pipe = shell_pipe(p, 1);
  struct process *reader = pipe ? process_reader(pipe) : NULL;

  if (reader == NULL || reader == p)
    return;
  shell_name(s, p);
  shell_put(s, ' ');
  shell_put(s, '>');
  shell_put(s, ' ');
  shell_name(s, reader);
  shell_eol(s);
}

#if IPC_MESSAGES_ENABLED
static uint8_t shell_line_subscription(process_shell_t *s)
{
  ipc_policy_t policy;
  struct process *p = ipc_subscriber(s->it, s->i++, &policy);
  if (!p) return 0;
  shell_name(s, s->it);
  shell_text(s, PSTR(" => "));
  shell_name(s, p);
#if IPC_CONF_BROKER
  uint8_t topic;
  if (ipc_get_topic(s->it, p, &topic)) {
    shell_text(s, PSTR(" topic "));
    if (topic >= 100) shell_put(s, '0' + topic / 100);
    if (topic >= 10) shell_put(s, '0' + topic / 10 % 10);
    shell_put(s, '0' + topic % 10);
    shell_eol(s);
    return 1;
  }
#endif
  switch (policy) {
#if IPC_CONF_CHANNELS
    case IPC_ALL:    shell_text(s, PSTR(" all")); break;
    case IPC_LATEST: shell_text(s, PSTR(" latest")); break;
    case IPC_DROP:   shell_text(s, PSTR(" drop")); break;
#endif
#if IPC_CONF_ROUTES
    case IPC_DIRECT: shell_text(s, PSTR(" direct")); break;
#endif
    default: break;
  }
  shell_eol(s);
  return 1;
}
#endif

static void shell_line_log(process_shell_t *s, const struct error_info *e)
{
  shell_name(s, e->source);
  shell_put(s, ' ');
  shell_put(s, (char)('0' + e->severity));
  shell_put(s, ' ');
  shell_hex(s, e->event);
  shell_put(s, ' ');
  shell_hex(s, e->error);
  shell_eol(s);
}

#if !SHELL_CONF_READONLY
#include "shell/launch.h"
#endif

// Command results: 0 on failure, 1 on success, 2 while loading.
#define SHELL_REPLIED 3
#if SHELL_CONF_READONLY
static uint8_t shell_command(process_shell_t *s, struct process *self, uint8_t cmd)
{
  (void)s;
  (void)self;
  (void)cmd;
  return 0; // a monitor changes nothing
}
#else
static uint8_t shell_command(process_shell_t *s, struct process *self, uint8_t cmd)
{
  struct process *p = shell_process(s, 1);
  const char *word;
  uint8_t len = shell_word(s, 1, &word);

  if (cmd == 'r' || cmd == 'g' || cmd == 'd')
  {
    uint8_t number;
    const char *args;
    shell_word(s, 2, &args);
    if (!shell_id(word, len, &number)) return 0;
    if (cmd == 'r') {
      if (!shell_launch(number, args)) return 0;
#if SHELL_SCRIPTS
      if (s->script) {
#if SHELL_SLOTS
        if (number < SHELL_SLOTS) s->pending = module_process(number);
        else
#endif
        shell_module(number - SHELL_SLOTS, &s->pending);
      }
#endif
      return 1;
    }
    if (*args) return 0;
#if SHELL_SLOTS && SHELL_LOADER
    struct process *instance;
    if (number < SHELL_SLOTS)
    {
      if (cmd == 'g')
      {
        // only into a free slot: "del" comes first. Then the loader takes
        // the line, and the thread waits until it has ended.
        if (module_is_installed(number)
            || module_process(number)->state != PROCESS_STATE_NONE
            || loader_start(number, SHELL_CONF_DEVICE) == NULL)
          return 0;
        s->i = number;
        return 2;
      }
      if (!module_is_installed(number) || loader_is_running() || !flash_is_writable())
        return 0;
      // Remove the entry before scheduling cleanup. The slot stays busy
      // until the scheduler finishes its last cleanup step.
      module_table_write(number, false, loader_workspace.bytes);
      instance = module_process(number);
      process_destroy(instance);
      return 1;
    }
#endif
    return 0;
  }

  if (p == NULL)
    return 0; // nobody by that name

#if IPC_MESSAGES_ENABLED
#if IPC_CONF_BROKER
  if (cmd == 't') {
    len = shell_word(s, 0, &word);
    if (len != 5 || strncmp_P(word, PSTR("topic"), 5) || shell_word(s, 4, &word)) return 0;
    uint16_t topic;
    len = shell_word(s, 3, &word);
    return shell_uint(word, len, &topic) && topic < 256 &&
           ipc_subscribe_topic(p, shell_process(s, 2), (uint8_t)topic);
  }
#endif
  if (cmd == '!')
  {
    struct process *reader = shell_process(s, 2);
    if (!reader || shell_word(s, 4, &word)) return 0;
    len = shell_word(s, 0, &word);
    if (len == 5 && !strncmp_P(word, PSTR("unsub"), 5))
      return !shell_word(s, 3, &word) && ipc_unsubscribe(p, reader);
    if (len != 3 || strncmp_P(word, PSTR("sub"), 3)) return 0;
    len = shell_word(s, 3, &word);
#if IPC_CONF_ROUTES
    if ((!IPC_CONF_CHANNELS && !len) || (len == 6 && !strncmp_P(word, PSTR("direct"), 6)))
      return ipc_subscribe(p, reader, IPC_DIRECT);
#endif
#if IPC_CONF_CHANNELS
    if (!len || (len == 3 && !strncmp_P(word, PSTR("all"), 3)))
      return ipc_subscribe(p, reader, IPC_ALL);
    if (len == 6 && !strncmp_P(word, PSTR("latest"), 6))
      return ipc_subscribe(p, reader, IPC_LATEST);
    if (len == 4 && !strncmp_P(word, PSTR("drop"), 4))
      return ipc_subscribe(p, reader, IPC_DROP);
#endif
    return 0;
  }
#endif
  if (cmd == 's')
    return (uint8_t)process_pause(p);
  if (cmd == 'c')
    return (uint8_t)process_resume(p);
  if (cmd == 'j')
    return (uint8_t)process_connect(p, shell_process(s, 2));
  if (cmd == 'u')
  {
    process_disconnect(p);
    return 1;
  }
  if (cmd == 'k')
  {
    if (p == self || p->type == PROCESS_TYPE_DEVICE)
      return 0;
#if SHELL_CHAINS
    if (p->has_pipein) {
      for (struct process *w = process_next(NULL); w; w = process_next(w))
        if (w->type != PROCESS_TYPE_DEVICE && w->has_pipeout && w->pipeout == p->pipein)
          process_disconnect(w);
    }
#endif
    process_destroy(p);
#if SHELL_SCRIPTS
    if (s->script) s->pending = p;
#endif
    return 1;
  }
  if (cmd == 'w')
  {
    ipc_pipe_t *pipe = shell_pipe(p, 0);

    len = shell_word(s, 2, &word);
    if (pipe == NULL || len == 0)
      return 0;
#if PROCESS_CONF_CORES > 1
    /* A remote filter can start writing to our terminal before this
     * thread returns. Publish the entire reply before waking it. */
    if (p->core != PROCESS_CORE()) {
      static const uint8_t reply[] = "\r\nok\r\n> ";
      if (!self->has_pipeout ||
          !ipc_pipe_write_pair(self->pipeout, reply, sizeof(reply) - 1,
                               pipe, (const uint8_t *)word, strlen(word)))
        return 0;
      return SHELL_REPLIED;
    }
#endif
    return ipc_pipe_write_exact(pipe, (const uint8_t *)word, strlen(word));
  }
  return 0;
}

#endif /* SHELL_CONF_READONLY */

/* What the shell still has to say (s->list). An answer is produced one
 * line at a time: the thread asks for the next piece, writes it, and asks
 * again. That leaves the thread with one place where it writes and one
 * where it reads, and everything else in plain functions. */
#define SHELL_SAY_NOTHING 0    /* the shell reads a line                  */
#define SHELL_SAY_PROMPT  '>'
#define SHELL_SAY_OK      'o'
#define SHELL_SAY_NO      '?'
#define SHELL_SAY_HELP    'h'
#define SHELL_SAY_LOADING 'g'  /* nothing: the loader has the line        */
/* 'p' 'm' 'i' 'l': the lists, named after their commands */

#include "shell/commands.h"
#if SHELL_CONF_EDIT
#include "shell/editor.h"
#endif
#if SHELL_CHAINS
#include "shell/pipeline.h"
#endif

// the next piece of the answer into s->out; nothing when there is none
static void shell_more(process_shell_t *s)
{
  while (s->n == 0 && s->list != SHELL_SAY_NOTHING && s->list != SHELL_SAY_LOADING)
  {
    uint8_t list = s->list;
#if SHELL_SCRIPTS
    if (list == SHELL_SAY_NO) s->script = NULL;
    if (list == SHELL_SAY_PROMPT && s->script) {
      s->list = SHELL_SAY_NOTHING;
      return;
    }
#endif

    s->list = SHELL_SAY_PROMPT; // what follows, unless the list goes on

#if SHELL_CONF_EDIT && SHELL_CONF_ECHO
    if (list == 'E' || list == 'K' || list == 'R') {
      shell_redraw(s, list);
      continue;
    }
#endif
    if (list == 'p' || list == 'i')
    {
      if (s->it != NULL)
      {
        if (list == 'p')
          shell_line_process(s, s->it);
        else {
          shell_line_ipc(s, s->it);
#if IPC_MESSAGES_ENABLED
          s->i = 0;
          s->list = 'a';
          continue;
#endif
        }
        s->it = process_next(s->it);
        s->list = list;
      }
    }
#if IPC_MESSAGES_ENABLED
    else if (list == 'a')
    {
      if (shell_line_subscription(s))
        s->list = list;
      else {
        s->it = process_next(s->it);
        s->list = 'i';
      }
    }
#endif
    else if (list == 'm')
    {
      if (s->i < shell_module_count + SHELL_SLOTS)
      {
        shell_line_module(s, s->i++);
        s->list = list;
      }
    }
    else if (list == 'l')
    {
      const struct error_info *e = process_log_entry(s->i++);

      if (e != NULL)
      {
        shell_line_log(s, e);
        s->list = list;
      }
    }
#if SHELL_CONF_SETTINGS && !SHELL_CONF_READONLY
    else if (list == SHELL_SAY_VALUES) {
      for (const char *v = s->line; *v; ++v) shell_put(s, *v);
      shell_eol(s);
    }
#endif
    else if (list == SHELL_SAY_HELP)
    {
      char c;

      while ((c = (char)pgm_read_byte(s->text)) != 0 && s->n < sizeof(s->out))
      {
        shell_put(s, c);
        s->text++;
      }
      if (c != 0)
        s->list = list;
    }
    else if (list == SHELL_SAY_PROMPT)
    {
      shell_put(s, '>');
      shell_put(s, ' ');
      s->list = SHELL_SAY_NOTHING;
    }
    else
    {
      if (list == SHELL_SAY_OK)
      {
        shell_put(s, 'o');
        shell_put(s, 'k');
      }
      else
      {
        shell_put(s, '?');
      }
      shell_eol(s);
    }
  }
}

// the character in s->byte: one more of the line, or the end of it
static void shell_key(process_shell_t *s, struct process *self)
{
  uint8_t c = s->byte;

  if (c == '\r' || c == '\n')
  {
#if SHELL_CONF_EDIT
    if (s->input.need || s->escape) s->len = UINT8_MAX;
    s->input.need = s->escape = s->cursor = 0;
#endif
    if (s->len == UINT8_MAX) {
      s->len = 0;
      shell_eol(s);
      s->list = SHELL_SAY_NO;
      return;
    }
    s->line[s->len] = 0;
#if SHELL_CONF_HISTORY
#if SHELL_SCRIPTS
    if (!s->script)
#endif
    shell_remember(s);
#endif
    s->len = 0;
    shell_eol(s);

    /* ---- the command: a list, or one that ends in "ok" or "?" ---- */
    c = shell_first(s);
    s->i = 0;
    s->it = process_next(NULL);
    s->text = shell_help;

#if SHELL_CHAINS
    if (shell_chain_command(s)) return;
#endif
#if SHELL_SCRIPTS
    if (s->script && (c == 'g' || c == 'd')) {
      s->list = SHELL_SAY_NO; /* loader needs an interactive transfer */
      return;
    }
#endif
    if (shell_extended(s)) return;
    if (c == 0)
      s->list = SHELL_SAY_PROMPT; // an empty line
    else if (c == 'p' || c == 'm' || c == 'i' || c == 'l')
      s->list = c;
    else if (c == 'h' || c == '?')
      s->list = SHELL_SAY_HELP;
    else
    {
      c = shell_command(s, self, c);
#if PROCESS_CONF_CORES > 1
      if (c == SHELL_REPLIED) {
        s->n = 0; /* the reply includes the initial line ending */
        s->list = SHELL_SAY_NOTHING;
        return;
      }
#endif
      s->list = c == 2 ? SHELL_SAY_LOADING : c ? SHELL_SAY_OK : SHELL_SAY_NO;
    }
    return;
  }

  /* Discard an invalid line through its terminator. Never execute a prefix. */
  if (s->len == UINT8_MAX) return;
#if SHELL_CONF_EDIT
  shell_edit(s, c);
#else
  if (c == 8 || c == 127)
  {
    if (s->len > 0) {
      --s->len;
      while (s->len && (s->line[s->len] & 0xc0) == 0x80) --s->len;
    }
  }
  else if (c && s->len < sizeof(s->line) - 1)
  {
    s->line[s->len++] = (char)c;
  }
  else s->len = UINT8_MAX;
#if SHELL_CONF_ECHO
  shell_put(s, (char)c);
#endif
#endif
}

#if SHELL_SCRIPTS
/* Run flash text directly. Each activation consumes at most one bounded
 * line. The interactive path handles validation and any pending output. */
static void shell_script_step(process_shell_t *s)
{
  uint8_t c;
  if (s->pending && (s->pending->state == PROCESS_STATE_INIT ||
                     s->pending->state == PROCESS_STATE_EXITING)) return;
  s->pending = NULL;
  while ((c = pgm_read_byte(s->script)) != 0 && c != '\n') {
    ++s->script;
    if (c == '\r' && pgm_read_byte(s->script) == '\n') continue;
    if (s->len == sizeof(s->line) - 1 || c < ' ') {
      s->len = UINT8_MAX;
      break;
    }
    s->line[s->len++] = (char)c;
  }
  if (c == '\n') ++s->script;
  s->byte = '\r';
  shell_key(s, &s->base);
  if (!pgm_read_byte(s->script) || s->list == SHELL_SAY_NO) {
    s->script = NULL;
    s->pending = NULL;
  }
}
#endif

PROCESS_THREAD(shell, ev, data)
{
  process_shell_t *self = PROCESS_SELF(shell);
  (void)ev;
  (void)data;

  PROCESS_BEGIN();

  /* What the device receives is the input of the shell, and the shell
   * writes to what the device transmits. */
  process_connect(SHELL_CONF_DEVICE, pt_process);
  process_connect(pt_process, SHELL_CONF_DEVICE);
  self->list = SHELL_SAY_PROMPT;
#if SHELL_SCRIPTS && SHELL_CONF_AUTOSTART
  self->script = shell_script;
#endif

  while (1)
  {
    /* ---- whatever there is to say, a piece at a time ---- */
#ifdef SHELL_SAY_NV
    if (self->list == SHELL_SAY_NV) {
      if (SHELL_CONF_STORE_READY()) process_poll(pt_process);
      PROCESS_WAIT_EVENT();
      shell_nv_step(self);
      continue;
    }
#endif
#if SHELL_CHAINS
    if (self->list == SHELL_SAY_CONNECT) {
      process_poll(pt_process);
      PROCESS_WAIT_EVENT();
      shell_link(self);
      continue;
    }
#endif
    shell_more(self);
    if (self->n > 0)
    {
      PROCESS_PIPE_WRITE(self->out, self->n);
      self->n = 0;
      continue;
    }

#if SHELL_LOADER
    if (self->list == SHELL_SAY_LOADING)
    {
      /* "get": the loader has the line and gives it back when it ends. The
       * tick brings us round to look. */
      PROCESS_WAIT_EVENT_UNTIL(!loader_is_running());
      self->list = module_is_installed(self->i) ? SHELL_SAY_OK : SHELL_SAY_NO;
      continue;
    }
#endif

#if SHELL_SCRIPTS
    if (self->script) {
      process_poll(pt_process);
      PROCESS_WAIT_EVENT();
      shell_script_step(self);
      continue;
    }
#endif
    /* ---- nothing: the next character of a line ---- */
    PROCESS_WAIT_UNTIL(ipc_pipe_available(PROCESS_PIPEIN()) > 0);
    ipc_pipe_read(PROCESS_PIPEIN(), &self->byte, 1);
    shell_key(self, pt_process);
  }

  PT_FINALLY(&pt_process->pt)
#if SHELL_CHAINS
  shell_unwind(self);
#endif

  PROCESS_END();
}

#endif /* __MOD_SHELL_H__ */
