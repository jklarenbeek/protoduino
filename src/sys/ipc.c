// file: ./src/sys/ipc.c

#include <protoduino.h>
#include "ipc.h"
#include <string.h>
#include <stdio.h> /* snprintf used only in debug helper */

/* -------------------------------------------------------------------------
 * IPC pool implementation (fixed-block free-list). Deterministic & tiny.
 * All modifications to pool's free list are wrapped in CC_ATOMIC_RESTORE()
 * so they're safe across ISR/foreground boundaries on AVR when using the
 * CC_ATOMIC_RESTORE() macro that maps to ATOMIC_BLOCK(ATOMIC_RESTORESTATE).
 * ----------------------------------------------------------------------*/

int ipc_pool_init(struct ipc_pool *p, void *buffer, size_t block_size, uint16_t n_blocks)
{
  if (!p || !buffer || n_blocks == 0)
    return ERR_ARG_NULL;
  if (block_size < sizeof(void *))
    block_size = sizeof(void *);
#if !defined(__AVR__)
  /* a free block holds a pointer: on an Arm it has to be aligned for one,
   * or the first access faults (a Cortex-M0+ takes no unaligned access) */
  if (((uintptr_t)buffer % sizeof(void *)) != 0 || (block_size % sizeof(void *)) != 0)
    return ERR_ARG_INVALID;
#endif
  p->buffer = (uint8_t *)buffer;
  p->block_size = block_size;
  p->n_blocks = n_blocks;
  p->free_count = n_blocks;
  p->free_list = NULL;
  /* Build free list: place pointer to next in first sizeof(void*) bytes of each block */
  for (int i = (int)n_blocks - 1; i >= 0; --i)
  {
    void *blk = p->buffer + (size_t)i * block_size;
    /* push blk onto free_list */
    *((void **)blk) = p->free_list;
    p->free_list = blk;
  }
  return ERR_SUCCESS;
}

void *ipc_pool_alloc(struct ipc_pool *p)
{
  if (!p)
    return NULL;
  void *blk = NULL;
  CC_ATOMIC_SHARED() /* both cores may take from a pool */
  {
    blk = p->free_list;
    if (blk)
    {
      p->free_list = *((void **)blk);
      p->free_count--;
    }
  }
  return blk;
}

void ipc_pool_free(struct ipc_pool *p, void *blk)
{
  if (!p || !blk)
    return;
  CC_ATOMIC_SHARED()
  {
    *((void **)blk) = p->free_list;
    p->free_list = blk;
    p->free_count++;
  }
}

uint16_t ipc_pool_count_free(struct ipc_pool *p)
{
  return (p ? p->free_count : 0);
}

/* -------------------------------------------------------------------------
 * Message helpers (msg struct uses argv pointers only - no deep-copy)
 * ----------------------------------------------------------------------*/

ipc_msg_t *ipc_msg_alloc_from_pool(struct ipc_pool *pool)
{
  if (!pool)
    return NULL;
  return (ipc_msg_t *)ipc_pool_alloc(pool);
}

void ipc_msg_free_to_pool(struct ipc_pool *pool, ipc_msg_t *m)
{
  if (!pool || !m)
    return;
  ipc_pool_free(pool, (void *)m);
}

int ipc_msg_init(ipc_msg_t *m, uint8_t type, uint8_t argc, void *argv[])
{
  if (!m)
    return ERR_ARG_NULL;
  if (argc > IPC_MSG_MAX_ARGS)
    return ERR_ARG_RANGE;
  m->type = type;
  m->argc = argc;
  /* copy pointers (no deep copy) */
  for (uint8_t i = 0; i < IPC_MSG_MAX_ARGS; ++i)
  {
    m->argv[i] = (i < argc && argv) ? argv[i] : NULL;
  }
  return ERR_SUCCESS;
}

int ipc_msg_set_arg(ipc_msg_t *m, uint8_t idx, void *arg)
{
  if (!m)
    return ERR_ARG_NULL;
  if (idx >= IPC_MSG_MAX_ARGS)
    return ERR_ARG_RANGE;
  m->argv[idx] = arg;
  if (idx >= m->argc)
    m->argc = idx + 1;
  return ERR_SUCCESS;
}

/* -------------------------------------------------------------------------
 * Pipe implementation: ring buffer for bytes. Minimal, deterministic, and
 * racing protected by CC_ATOMIC_RESTORE() for atomic head/tail updates.
 *
 * Notifications: writer calls wake_cb(void) if configured and if the
 * pipe changed from empty->non-empty. The wake callback must be safe to call
 * from the context you're in (ISR or thread), or you must use your ISR
 * variant that posts to the scheduler.
 * ----------------------------------------------------------------------*/

int ipc_pipe_init(ipc_pipe_t *p, void *buffer, size_t size, ipc_wake_cb_t wake_cb, void *wake_ctx)
{
  if (!p || !buffer || size < 2)
    return ERR_ARG_INVALID;
  p->buf = (uint8_t *)buffer;
  p->size = size;
  p->head = 0;
  p->tail = 0;
  p->wake_cb = wake_cb;
  p->wake_ctx = wake_ctx;
  return ERR_SUCCESS;
}

size_t ipc_pipe_available(const ipc_pipe_t *p)
{
  if (!p)
    return 0;
  size_t h = p->head;
  size_t t = p->tail;
  return (h >= t) ? (h - t) : (p->size + h - t);
}

size_t ipc_pipe_space(const ipc_pipe_t *p)
{
  if (!p)
    return 0;
  /* leave one slot empty to differentiate full vs empty */
  return p->size ? (p->size - ipc_pipe_available(p) - 1) : 0;
}

size_t ipc_pipe_write(ipc_pipe_t *p, const uint8_t *src, size_t len)
{
  if (!p || !src || len == 0)
    return 0;
  size_t written = 0;
  bool was_empty = false;

#if IPC_CONF_FAST_BYTE
  if (len == 1 && p->size) {
    CC_ATOMIC_SHARED() {
      size_t h = p->head;
      size_t next = (h + 1 == p->size) ? 0 : h + 1;
      if (next != p->tail) {
        was_empty = h == p->tail;
        p->buf[h] = *src;
        CC_MEMORY_BARRIER();
        p->head = next;
        written = 1;
      }
    }
  } else
#endif
  CC_ATOMIC_SHARED() /* a pipe may have writers on both cores */
  {
    size_t space = ipc_pipe_space(p);
#if defined(CC_ARCH_RP2)
    size_t before = ipc_pipe_available(p);
#endif
    if (space == 0)
    {
      written = 0;
    }
    else
    {
      size_t towrite = (len <= space) ? len : space;
      size_t h = p->head;
      /* first chunk until end of buffer */
      size_t first = p->size - h;
      if (first > towrite)
        first = towrite;
      memcpy(&p->buf[h], src, first);
      h = (h + first) % p->size;
      if (first < towrite)
      {
        size_t second = towrite - first;
        memcpy(&p->buf[h], src + first, second);
        h = (h + second) % p->size;
      }
      CC_MEMORY_BARRIER(); /* the bytes before the index that shows them */
      p->head = h;
      written = towrite;
#if defined(CC_ARCH_RP2)
      /* empty before: the reader on the other core may have taken some of
       * these already, and waits for the wake all the same */
      was_empty = (towrite > 0 && before == 0);
#else
      was_empty = (towrite > 0 && ipc_pipe_available(p) == towrite);
#endif
    }
  } /* atomic end */

  /* Notify reader if we transitioned empty->non-empty (call outside atomic block
   * is also okay; in our case we call after the atomic block; that's safe).
   */
  if (was_empty && p->wake_cb)
  {
    p->wake_cb(p->wake_ctx);
  }
  return written;
}

size_t ipc_pipe_read(ipc_pipe_t *p, uint8_t *dst, size_t len)
{
  if (!p || !dst || len == 0)
    return 0;
  size_t read = 0;

  CC_ATOMIC_SHARED()
  {
    size_t avail = ipc_pipe_available(p);
    if (avail == 0)
    {
      read = 0;
    }
    else
    {
      size_t toread = (len <= avail) ? len : avail;
      size_t t = p->tail;
      CC_MEMORY_BARRIER(); /* the index before the bytes it shows */
      size_t first = p->size - t;
      if (first > toread)
        first = toread;
      memcpy(dst, &p->buf[t], first);
#if IPC_CONF_FAST_BYTE
      t += first; /* first stops at or before the end of the ring */
      if (t == p->size) t = 0;
#else
      t = (t + first) % p->size;
#endif
      if (first < toread)
      {
        size_t second = toread - first;
        memcpy(dst + first, &p->buf[t], second);
        t = (t + second) % p->size;
      }
      CC_MEMORY_BARRIER(); /* read before the room is given back */
      p->tail = t;
      read = toread;
    }
  } /* atomic end */

  return read;
}

size_t ipc_pipe_peek(const ipc_pipe_t *p, const uint8_t **data)
{
  if (!data) return 0;
  *data = NULL;
  if (!p) return 0;
  size_t count = 0;
  CC_ATOMIC_SHARED() {
    count = ipc_pipe_available(p);
    if (count) {
      if (count > p->size - p->tail) count = p->size - p->tail;
      CC_MEMORY_BARRIER();
      *data = p->buf + p->tail;
    }
  }
  return count;
}

size_t ipc_pipe_discard(ipc_pipe_t *p, size_t len)
{
  if (!p || !len) return 0;
  size_t count = 0;
  CC_ATOMIC_SHARED() {
    count = ipc_pipe_available(p);
    if (count > len) count = len;
    if (count > p->size - p->tail) count = p->size - p->tail;
    CC_MEMORY_BARRIER();
    p->tail += count;
    if (p->tail == p->size) p->tail = 0;
  }
  return count;
}

void ipc_pipe_clear(ipc_pipe_t *p)
{
  if (!p)
    return;
  CC_ATOMIC_SHARED()
  {
    p->head = p->tail = 0;
  }
}
