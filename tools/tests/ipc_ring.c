#include <assert.h>
#include <sys/ipc_ring.h>

IPC_RING(r, 3);
IPC_RING(one, 1);
IPC_RING(deep, 255);
static char utf8[] = "21\xc2\xb0\xf0\x9f\x8c\x8d";
static ipc_msg_t a = {1, 1, {utf8}}, b = {2, 0, {NULL}}, c = {3, 0, {NULL}};
static ipc_msg_t bad = {0, IPC_MSG_MAX_ARGS + 1, {NULL}};

static void take(ipc_ring_t *ring, uint8_t bit, const ipc_msg_t *expected)
{
  assert(ipc_ring_receive(ring, bit) == expected);
  assert(!ipc_ring_receive(ring, bit));
  assert(!ipc_ring_release(ring, bit, &bad));
  assert(ipc_ring_release(ring, bit, expected));
  assert(!ipc_ring_release(ring, bit, expected));
}

int main(void)
{
  assert(ipc_ring_publish(&r, NULL) == IPC_INVALID);
  assert(ipc_ring_publish(&r, &bad) == IPC_INVALID);
  assert(ipc_ring_publish(&r, &a) == IPC_NO_READERS);
  assert(!ipc_ring_add(&r, 0, IPC_DROP));
  assert(!ipc_ring_add(&r, 3, IPC_ALL));
  assert(!ipc_ring_add(&r, 1, IPC_DIRECT));
  assert(ipc_ring_add(&r, 1, IPC_ALL));
  assert(!ipc_ring_add(&r, 1, IPC_LATEST));
  assert(ipc_ring_add(&r, 2, IPC_LATEST));
  assert(ipc_ring_add(&r, 128, IPC_DROP));
  assert(ipc_ring_publish(&r, &a) == IPC_PUBLISHED);
  assert(ipc_ring_add(&r, 4, IPC_ALL));
  assert(!ipc_ring_receive(&r, 4));
  assert(!ipc_ring_receive(&r, 3));
  assert(ipc_ring_publish(&r, &b) == IPC_PUBLISHED);
  assert(ipc_ring_publish(&r, &c) == IPC_PUBLISHED);
  assert(ipc_ring_publish(&r, &a) == IPC_WOULD_BLOCK);
  take(&r, 2, &c); /* failed publication did not remove the latest */
  take(&r, 1, &a);
  assert(ipc_ring_in_use(&r, &a));
  assert(ipc_ring_publish(&r, &c) == IPC_PUBLISHED);
  assert(!ipc_ring_in_use(&r, &a)); /* only DROP lost the oldest */
  take(&r, 128, &b);
  take(&r, 128, &c);
  take(&r, 128, &c);
  take(&r, 4, &b);
  assert(ipc_ring_remove(&r, 4, false));
  take(&r, 1, &b);
  take(&r, 1, &c);
  take(&r, 1, &c);
  assert(ipc_ring_in_use(&r, &c));
  take(&r, 2, &c);
  assert(!ipc_ring_in_use(&r, &c));

  assert(ipc_ring_remove(&r, 1, false));
  assert(ipc_ring_publish(&r, &a) == IPC_PUBLISHED);
  assert(ipc_ring_receive(&r, 2)->argv[0] == utf8);
  assert(ipc_ring_publish(&r, &b) == IPC_PUBLISHED);
  assert(ipc_ring_publish(&r, &c) == IPC_PUBLISHED);
  assert(ipc_ring_publish(&r, &b) == IPC_WOULD_BLOCK);
  assert(!ipc_ring_remove(&r, 2, false));
  assert(ipc_ring_release(&r, 2, &a));
  take(&r, 2, &c);

  assert(ipc_ring_add(&one, 1, IPC_DROP));
  assert(ipc_ring_publish(&one, &a) == IPC_PUBLISHED);
  assert(ipc_ring_receive(&one, 1) == &a);
  assert(ipc_ring_publish(&one, &b) == IPC_WOULD_BLOCK);
  assert(ipc_ring_remove(&one, 1, true));
  assert(!ipc_ring_in_use(&one, &a));

  assert(ipc_ring_add(&deep, 128, IPC_ALL));
  for (int pass = 0; pass < 3; ++pass) {
    for (int i = 0; i < 255; ++i)
      assert(ipc_ring_publish(&deep, i % 2 ? &a : &b) == IPC_PUBLISHED);
    assert(ipc_ring_publish(&deep, &c) == IPC_WOULD_BLOCK);
    for (int i = 0; i < 255; ++i) take(&deep, 128, i % 2 ? &a : &b);
  }
  return 0;
}
