// Process bindings for channels and direct routes. Configure the whole build.
#ifndef PROTODUINO_IPC_MESSAGES_H
#define PROTODUINO_IPC_MESSAGES_H

#include "process.h"
#include "ipc_ring.h"

#ifdef __cplusplus
extern "C" {
#endif

#if IPC_CONF_CHANNELS
#if IPC_CONF_BROKER
typedef struct {
  uint8_t topic[IPC_CONF_SUBSCRIBERS];
  uint8_t remaining;
} ipc_topics_t;
#define IPC_TOPICS_INIT , NULL
bool ipc_subscribe_topic(struct process *broker, struct process *reader, uint8_t topic);
bool ipc_get_topic(struct process *broker, struct process *reader, uint8_t *topic);
#else
#define IPC_TOPICS_INIT
#endif
typedef struct {
  ipc_ring_t ring;
  struct process *producer;
  struct process *reader[IPC_CONF_SUBSCRIBERS];
  bool waiting;
#if IPC_CONF_BROKER
  ipc_topics_t *topics;
#endif
} ipc_channel_t;

#define IPC_CHANNEL(name, depth) \
  IPC_RING_STORAGE(name, depth); \
  static ipc_channel_t name = { IPC_RING_INIT(name), NULL, { NULL }, false IPC_TOPICS_INIT }

/* Zero-initialize one per consumer. Keep it across turns for round-robin
 * delivery from multiple sources. Only the borrowing process may release. */
typedef struct {
  const ipc_msg_t *message;
  ipc_channel_t *channel;
  uint8_t next;
} ipc_delivery_t;

/* A static channel belongs to one running producer until it exits. */
bool ipc_bind(ipc_channel_t *channel, struct process *producer);
/* Retry IPC_WOULD_BLOCK on the producer's next poll. No data is copied. */
ipc_result_t ipc_publish(ipc_channel_t *channel, const ipc_msg_t *message);
bool ipc_in_use(ipc_channel_t *channel, const ipc_msg_t *message);
/* One message per turn. Release schedules another poll if work remains. */
bool ipc_receive(ipc_delivery_t *delivery);
bool ipc_release(ipc_delivery_t *delivery);
#endif

#if IPC_CONF_ROUTES
/* Counts of directed PROCESS_EVENT_MSG posts, not acknowledgements.
 * The descriptor and arguments must be immutable for the sketch lifetime. */
typedef struct {
  uint8_t accepted, rejected;
} ipc_send_result_t;
ipc_send_result_t ipc_send(struct process *producer, const ipc_msg_t *message);
#endif

#if IPC_MESSAGES_ENABLED
bool ipc_subscribe(struct process *producer, struct process *reader, ipc_policy_t policy);
bool ipc_unsubscribe(struct process *producer, struct process *reader);
/* Enumerate active connections starting at index zero. */
struct process *ipc_subscriber(struct process *producer, uint8_t index, ipc_policy_t *policy);
/* Scheduler hook after the last cleanup turn, before storage reuse. */
void ipc_process_exit(struct process *p);
#endif

#ifdef __cplusplus
}
#endif
#endif
