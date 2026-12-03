/*
 * Command line interface of the QoS for the RTL837x platform
 * This code is in the Public Domain
 */

#include <stdint.h>
#include "rtl837x_common.h"
#include "cmd_parser.h"
#include "machine.h"
#include "rtl837x_qos.h"

#pragma codeseg BANK2
#pragma constseg BANK2

extern __xdata uint8_t cmd_buffer[CMD_BUF_SIZE];
extern __xdata uint8_t cmd_words_len;
extern __xdata uint8_t cmd_words_b[15];
extern __xdata uint8_t atoi_results_u8;
uint8_t cmd_compare(uint8_t start, __code const uint8_t * cmd);
uint8_t cmd_parse_port_separator(uint8_t idx);


static void qos_err(__code const char *msg)
{
	err_status = ERR_INVALID_ARGUMENT;
	print_string("Error: ");
	print_string(msg);
}


/* One digit 0-7 that fills its word (followed by SPACE or NUL). Returns 8 when not. */
static uint8_t qos_digit(uint8_t idx)
{
	uint8_t c = cmd_buffer[idx];

	if (c < '0' || c > '7')
		return 8;
	if (cmd_buffer[idx + 1] != ' ' && cmd_buffer[idx + 1] != NUL)
		return 8;
	return c - '0';
}


/* An 8-digit map word, one digit 0-7 per value (PCP 0 or class 0 first).
 * Checked in full before qos_arg is touched, so a bad word changes nothing. */
static uint8_t qos_map_arg(uint8_t idx)
{
	uint8_t i;

	for (i = 0; i < 8; i++) {
		if (cmd_buffer[idx + i] < '0' || cmd_buffer[idx + i] > '7')
			return 0;
	}
	if (cmd_buffer[idx + 8] != ' ' && cmd_buffer[idx + 8] != NUL)
		return 0;
	for (i = 0; i < 8; i++)
		qos_arg[i] = cmd_buffer[idx + i] - '0';
	return 1;
}


static uint8_t qos_cli_trust(void)
{
	if (cmd_words_len != 3)
		return 0;
	if (cmd_compare(2, "hw"))
		qos_trust_set(QOS_TRUST_HW);
	else if (cmd_compare(2, "port"))
		qos_trust_set(QOS_TRUST_PORT);
	else if (cmd_compare(2, "1p"))
		qos_trust_set(QOS_TRUST_1P);
	else if (cmd_compare(2, "dscp"))
		qos_trust_set(QOS_TRUST_DSCP);
	else
		return 0;
	return 1;
}


static uint8_t qos_cli_pri(void)
{
	static __xdata uint8_t port;
	uint8_t val;

	if (cmd_words_len != 4)
		return 0;
	if (!cmd_parse_port_separator(cmd_words_b[2]) || !MACHINE_PORT_VALID(atoi_results_u8))
		return 0;
	port = atoi_results_u8;
	val = qos_digit(cmd_words_b[3]);
	if (val > 7)
		return 0;
	qos_port_pri_set(port, val);
	return 1;
}


static uint8_t qos_cli_map(__xdata uint8_t which)
{
	if (cmd_words_len != 3)
		return 0;
	if (!qos_map_arg(cmd_words_b[2]))
		return 0;
	qos_map_set(which);
	return 1;
}


void qos_parse(void) __banked __reentrant
{
	if (cmd_words_len == 1) {
		qos_show();
		return;
	}
	if (cmd_compare(1, "trust")) {
		if (qos_cli_trust())
			return;
		goto err;
	}
	if (cmd_compare(1, "pri")) {
		if (qos_cli_pri())
			return;
		goto err;
	}
	if (cmd_compare(1, "1p")) {
		if (qos_cli_map(QOS_MAP_1P))
			return;
		goto err;
	}
	if (cmd_compare(1, "dscp")) {
		if (qos_cli_map(QOS_MAP_DSCP))
			return;
		goto err;
	}
	if (cmd_compare(1, "queue")) {
		if (qos_cli_map(QOS_MAP_QUEUE))
			return;
		goto err;
	}
err:
	qos_err("qos [trust hw|port|1p|dscp | pri <port> <0-7> | 1p|dscp|queue <8 digits 0-7>]\n");
}
