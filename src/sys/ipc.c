// file: ./src/sys/ipc.c

#include <protoduino.h>
#include "ipc.h"
#include <string.h>
#include <stdio.h> /* snprintf used only in debug helper */

/* -------------------------------------------------------------------------
 * IPC pool implementation (fixed-block free-list). Deterministic & tiny.
 * CC_ATOMIC_SHARED() protects the free list against interrupts on AVR
 * and callers on the other core on RP2.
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
 * protected by CC_ATOMIC_SHARED() during transfer and index updates.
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

/* Caller holds the shared lock and has checked the available space. */
static CC_ALWAYS_INLINE void pipe_append(ipc_pipe_t *p, const uint8_t *src, size_t towrite)
{
  size_t h = p->head;
  /* first chunk until end of buffer */
  size_t first = p->size - h;
  if (first > towrite)
    first = towrite;
  memcpy(&p->buf[h], src, first);
  if (first < towrite)
  {
    size_t second = towrite - first;
    memcpy(p->buf, src + first, second);
    h = second; /* wrapped, and at most size - 1 bytes in total */
  }
  else
  {
    h += first;
    if (h == p->size) h = 0;
  }
  CC_MEMORY_BARRIER(); /* the bytes before the index that shows them */
  p->head = h;
}

size_t ipc_pipe_write(ipc_pipe_t *p, const uint8_t *src, size_t len)
{
  if (!p || !src || len == 0)
    return 0;
  size_t written = 0;
  bool was_empty = false;

#if IPC_CONF_FAST_BYTE
  /* Keep constant one-byte writes independent of the bulk copy path. */
  if (len == 1) {
    if (!p->size)
      return 0;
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
    if (space == 0)
    {
      written = 0;
    }
    else
    {
      size_t towrite = (len <= space) ? len : space;
      was_empty = p->head == p->tail;
      pipe_append(p, src, towrite);
      written = towrite;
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

/* Command payloads and UTF-8 fragments must either fit or stay untouched.
 * Check and append under the same lock, even with multiple writers. */
bool ipc_pipe_write_exact(ipc_pipe_t *p, const uint8_t *src, size_t n)
{
  if (!p || !src || !n)
    return false;
  bool wake;
  CC_ATOMIC_SHARED() {
    if (ipc_pipe_space(p) < n)
      return false;
    wake = p->head == p->tail;
    pipe_append(p, src, n);
  }
  if (wake && p->wake_cb)
    p->wake_cb(p->wake_ctx);
  return true;
}

bool ipc_pipe_write_pair(ipc_pipe_t *a, const uint8_t *first, size_t n,
                         ipc_pipe_t *b, const uint8_t *second, size_t m)
{
  if (!a || !b || a == b || !first || !second || !n || !m)
    return false;

  bool wake_a, wake_b;
  CC_ATOMIC_SHARED() {
    if (ipc_pipe_space(a) < n || ipc_pipe_space(b) < m)
      return false;
    wake_a = a->head == a->tail;
    wake_b = b->head == b->tail;
    pipe_append(a, first, n);
    pipe_append(b, second, m);
  }
  /* A wake callback can itself post mail or touch a pipe. */
  if (wake_a && a->wake_cb) a->wake_cb(a->wake_ctx);
  if (wake_b && b->wake_cb) b->wake_cb(b->wake_ctx);
  return true;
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
      if (first < toread)
      {
        size_t second = toread - first;
        memcpy(dst + first, p->buf, second);
        t = second;
      }
      else
      {
        t += first;
        if (t == p->size) t = 0;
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
