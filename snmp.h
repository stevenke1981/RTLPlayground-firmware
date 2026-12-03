/*
 * SNMP v1/v2c agent (read-only) for the RTL837x platform
 * This code is in the Public Domain
 */

#ifndef _SNMP_H_
#define _SNMP_H_

#include <stdint.h>

#define SNMP_PORT		161
#define SNMP_COMM_MAX		16

/* 1 while the UDP socket is open (set by "snmp on"; default off) */
extern __xdata uint8_t snmp_enabled;
extern __xdata uint8_t snmp_comm_len;
extern __xdata char snmp_community[SNMP_COMM_MAX + 1];

/* Open the socket; returns 0 when it cannot be created */
uint8_t snmp_start(void) __banked;
void snmp_stop(void) __banked;
void snmp_callback(uint16_t lport) __banked;
void snmp_parse(void) __banked __reentrant;

#endif
