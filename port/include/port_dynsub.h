#ifndef _IN_PORT_DYNSUB_H
#define _IN_PORT_DYNSUB_H

#include <ultra64.h>

#define PORT_DYN_SUB_BYTES (2 * 1024 * 1024)
extern u8 g_PortDynSub[2][PORT_DYN_SUB_BYTES];   /* port_dynsub.c; by the frame's buffer parity */

#endif
