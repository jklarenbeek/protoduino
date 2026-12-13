// file: ./src/sys/ipc.conf.h

#ifndef __IPC_CONF_H__
#define __IPC_CONF_H__

/* Maximum number of argv slots in ipc_msg_t. Keep small for AVR. */
#ifndef IPC_MSG_MAX_ARGS
#define IPC_MSG_MAX_ARGS 4
#endif

/* A dedicated single-byte write avoids the bulk copy in a busy RX ISR.
 * Opt in across the build and compare the linked sketch size. */
#ifndef IPC_CONF_FAST_BYTE
#define IPC_CONF_FAST_BYTE 0
#endif

/* Set for every translation unit. Zero leaves the scheduler unchanged. */
#ifndef IPC_CONF_CHANNELS
#define IPC_CONF_CHANNELS 0
#endif
#ifndef IPC_CONF_SUBSCRIBERS
#define IPC_CONF_SUBSCRIBERS 4
#endif
/* Global number of direct producer/consumer pairs. No ring per route. */
#ifndef IPC_CONF_ROUTES
#define IPC_CONF_ROUTES 0
#endif
#ifndef IPC_CONF_BROKER
#define IPC_CONF_BROKER 0
#endif
#ifndef IPC_CONF_BROKER_BUDGET
#define IPC_CONF_BROKER_BUDGET 1
#endif
#if IPC_CONF_BROKER && (IPC_CONF_CHANNELS < 2 || IPC_CONF_BROKER_BUDGET < 1 || IPC_CONF_BROKER_BUDGET > 8)
#error "IPC_CONF_BROKER needs at least two channels and a budget of 1..8"
#endif
#define IPC_MESSAGES_ENABLED (IPC_CONF_CHANNELS || IPC_CONF_ROUTES)
#if IPC_CONF_CHANNELS < 0 || IPC_CONF_CHANNELS > 255
#error "IPC_CONF_CHANNELS must be 0..255"
#endif
#if IPC_CONF_SUBSCRIBERS < 1 || IPC_CONF_SUBSCRIBERS > 8
#error "IPC_CONF_SUBSCRIBERS must be 1..8"
#endif
#if IPC_CONF_ROUTES < 0 || IPC_CONF_ROUTES > 255 || \
    (IPC_CONF_CHANNELS && IPC_CONF_ROUTES + IPC_CONF_SUBSCRIBERS > 255)
#error "IPC_CONF_ROUTES and any channel subscribers must fit a byte index"
#endif

#endif
