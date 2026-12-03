/*
 * Static L2 entries, MAC ageing time and port security of the RTL837x platform
 * This code is in the Public Domain
 */

#ifndef _RTL837X_L2X_H_
#define _RTL837X_L2X_H_

#include <stdint.h>

/* The ageing register holds seconds * 5 (the SDK writes timer * 5; the unit is not yet verified on hardware) */
#define L2X_AGE_RAW_PER_S	5
#define L2X_AGE_MIN_S		10
#define L2X_AGE_MAX_S		13107	/* 65535 / L2X_AGE_RAW_PER_S */

/* Port security: the boot value of the per-port limit (rtl837x_port.c:465) means "no user limit" */
#define PSEC_LIMIT_OFF		0x1040
#define PSEC_LIMIT_MAX		4096

/* Bit per logical port: psec_on = a user limit is set, psec_full = the port is at its limit */
extern __xdata uint16_t psec_on;
extern __xdata uint16_t psec_full;

uint16_t l2x_age_raw_get(void) __banked;
void l2x_age_raw_set(__xdata uint16_t raw) __banked;
void psec_limit_set(__xdata uint8_t port, __xdata uint16_t limit) __banked;
void psec_action_set(uint8_t act) __banked;
void psec_tick(void) __banked;
void psec_show(void) __banked;
void send_l2cfg(void) __banked;
void l2_parse(void) __banked __reentrant;
void psec_parse(void) __banked __reentrant;

#endif
