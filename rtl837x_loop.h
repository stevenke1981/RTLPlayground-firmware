/*
 * Loop detection for the RTL837x platform
 * This code is in the Public Domain
 */

#ifndef _RTL837X_LOOP_H_
#define _RTL837X_LOOP_H_

#include <stdint.h>

#define LOOP_INTERVAL_DEFAULT_S	5
#define LOOP_INTERVAL_MAX_S	60
#define LOOP_RECOVER_DEFAULT_S	60
#define LOOP_RECOVER_MIN_S	10
#define LOOP_RECOVER_MAX_S	3600

extern __xdata uint8_t loop_enabled;
extern __xdata uint8_t loop_interval;
extern __xdata uint16_t loop_recover;

void loop_enable(void) __banked;
void loop_disable(void) __banked;
void loop_release_all(void) __banked;
void loop_recover_set(__xdata uint16_t secs) __banked;
void loop_in(void) __banked;
void loop_tick(void) __banked;
void loop_show(void) __banked;
void send_loop(void) __banked;
void loop_parse(void) __banked __reentrant;

#endif
