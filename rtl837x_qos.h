/*
 * Priority classification and queue mapping (QoS) for the RTL837x platform
 * This code is in the Public Domain
 */

#ifndef _RTL837X_QOS_H_
#define _RTL837X_QOS_H_

#include <stdint.h>

/* Priority source, as qos_trust_set() takes it */
#define QOS_TRUST_HW		0
#define QOS_TRUST_PORT		1
#define QOS_TRUST_1P		2
#define QOS_TRUST_DSCP		3

/* Map selection, as qos_map_set() takes it; the values are in qos_arg[] */
#define QOS_MAP_1P		0
#define QOS_MAP_DSCP		1
#define QOS_MAP_QUEUE		2

/* Eight map values (0-7) filled by the CLI before qos_map_set() */
extern __xdata uint8_t qos_arg[8];

void qos_trust_set(__xdata uint8_t mode) __banked;
void qos_port_pri_set(__xdata uint8_t port, __xdata uint8_t pri) __banked;
void qos_map_set(uint8_t which) __banked;
void qos_show(void) __banked;
void send_qos(void) __banked;
void qos_parse(void) __banked __reentrant;

#endif
