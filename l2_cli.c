/*
 * Command line interface of the static L2 entries and the MAC ageing time
 * for the RTL837x platform
 * This code is in the Public Domain
 */

#include <stdint.h>
#include "rtl837x_common.h"
#include "cmd_parser.h"
#include "rtl837x_port.h"
#include "rtl837x_l2x.h"

#pragma codeseg BANK2
#pragma constseg BANK2

extern __xdata uint8_t cmd_buffer[CMD_BUF_SIZE];
extern __xdata uint8_t cmd_words_len;
extern __xdata uint8_t cmd_words_b[15];
extern __xdata uint16_t atoi_results_short;
extern __xdata uint8_t atoi_results_u8;
extern __xdata uint8_t mac_parse_result[6];
uint8_t cmd_compare(uint8_t start, __code const uint8_t * cmd);
uint8_t atoi_short(uint8_t idx);
uint8_t parse_mac(uint8_t idx);
uint8_t cmd_parse_port_separator(uint8_t idx);


static void l2_err(__code const char * __xdata msg)
{
	err_status = ERR_INVALID_ARGUMENT;
	print_string("Error: ");
	print_string(msg);
}


/* A decimal argument that fills its word (followed by SPACE or NUL).
 * Returns 0 when not a number; the value is in atoi_results_short. */
static uint8_t l2_number(__xdata uint8_t idx)
{
	uint8_t n = atoi_short(idx);

	if (!n)
		return 0;
	if (cmd_buffer[idx + n] != ' ' && cmd_buffer[idx + n] != NUL)
		return 0;
	return 1;
}


/* A static entry needs a unicast, non-zero address that is not the
 * management MAC (the latter is pinned by port_l2_static_mgmt). */
static uint8_t l2_mac_ok(__xdata uint8_t idx)
{
	uint8_t i;

	if (!parse_mac(idx) || (mac_parse_result[0] & 0x01))
		return 0;
	for (i = 0; i < 6; i++) {
		if (mac_parse_result[i])
			break;
	}
	if (i == 6)
		return 0;
	/* Not "return memcmp(...) != 0": SDCC keeps that comparison in a bit
	 * spill slot, which costs a byte of the stack's internal RAM. */
	if (memcmp(mac_parse_result, uip_ethaddr.addr, 6))
		return 1;
	return 0;
}


/* l2 static <mac> <vid> <port>|d
 * Everything is validated before the table is touched. */
static void l2_cli_static(void)
{
	/* statics: these live across calls, and a plain local would take DSEG */
	static __xdata uint16_t vid;
	static __xdata uint8_t port;
	static __xdata uint8_t remove;

	if (cmd_words_len != 5 || !l2_mac_ok(cmd_words_b[2])) {
		l2_err("l2 static <unicast mac> <vid 1-4094> <port>|d\n");
		return;
	}
	if (!l2_number(cmd_words_b[3]) || atoi_results_short < 1 || atoi_results_short > 4094) {
		l2_err("l2 static <unicast mac> <vid 1-4094> <port>|d\n");
		return;
	}
	vid = atoi_results_short;
	remove = cmd_compare(4, "d");
	port = 0;
	if (!remove) {
		// the CPU port is not a valid target for a user entry
		if (!cmd_parse_port_separator(cmd_words_b[4]) || atoi_results_u8 == CPU_LOGICAL_PORT) {
			l2_err("l2 static <unicast mac> <vid 1-4094> <port>|d\n");
			return;
		}
		port = atoi_results_u8;
	}
	port_l2_static(mac_parse_result, vid, port, remove);
}


/* l2 age [<10-13107>]: no argument prints the current value */
static void l2_cli_age(void)
{
	static __xdata uint16_t raw;

	if (cmd_words_len == 2) {
		raw = l2x_age_raw_get();
		print_string("L2 age: ");
		itoa_short(raw / L2X_AGE_RAW_PER_S);
		print_string(" s (raw ");
		print_short(raw);
		print_string(")\n");
		return;
	}
	if (cmd_words_len != 3 || !l2_number(cmd_words_b[2]) ||
	    atoi_results_short < L2X_AGE_MIN_S || atoi_results_short > L2X_AGE_MAX_S) {
		l2_err("l2 age [<10-13107>]\n");
		return;
	}
	l2x_age_raw_set(atoi_results_short * L2X_AGE_RAW_PER_S);
}


void l2_parse(void) __banked __reentrant
{
	if (cmd_compare(1, "forget")) {
		port_l2_forget();
		return;
	}
	if (cmd_compare(1, "static")) {
		l2_cli_static();
		return;
	}
	if (cmd_compare(1, "age")) {
		l2_cli_age();
		return;
	}
	// any other argument list shows the table, as the old "l2" branch did
	port_l2_learned();
}
