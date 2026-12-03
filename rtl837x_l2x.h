/*
 * Static L2 entries and MAC ageing time of the RTL837x platform
 * This code is in the Public Domain
 */

#ifndef _RTL837X_L2X_H_
#define _RTL837X_L2X_H_

#include <stdint.h>

/* The ageing register holds seconds * 5 (the SDK writes timer * 5; the unit is not yet verified on hardware) */
#define L2X_AGE_RAW_PER_S	5
#define L2X_AGE_MIN_S		10
#define L2X_AGE_MAX_S		13107	/* 65535 / L2X_AGE_RAW_PER_S */

uint16_t l2x_age_raw_get(void) __banked;
void l2x_age_raw_set(__xdata uint16_t raw) __banked;
void send_l2cfg(void) __banked;
void l2_parse(void) __banked __reentrant;

#endif
