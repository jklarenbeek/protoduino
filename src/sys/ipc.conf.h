// file: ./src/sys/ipc.conf.h

#ifndef __IPC_CONF_H__
#define __IPC_CONF_H__

/* Maximum number of argv slots in ipc_msg_t. Keep small for AVR. */
#ifndef IPC_MSG_MAX_ARGS
#define IPC_MSG_MAX_ARGS 4
#endif

/* A dedicated single-byte path avoids 16-bit division in a busy RX ISR.
 * Opt in across the build when the throughput is worth the flash. */
#ifndef IPC_CONF_FAST_BYTE
#define IPC_CONF_FAST_BYTE 0
#endif

#endif
