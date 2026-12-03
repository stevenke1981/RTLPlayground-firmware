/*
 * Command line interface of the SNMP agent for the RTL837x platform
 * This code is in the Public Domain
 */

#include <stdint.h>
#include "rtl837x_common.h"
#include "cmd_parser.h"
#include "snmp.h"

#pragma codeseg BANK2
#pragma constseg BANK2

extern __xdata uint8_t cmd_buffer[CMD_BUF_SIZE];
extern __xdata uint8_t cmd_words_len;
extern __xdata uint8_t cmd_words_b[15];
uint8_t cmd_compare(uint8_t start, __code const uint8_t * cmd);


/* Community characters: [A-Za-z0-9_.-], the set a v1/v2c name is written with */
static uint8_t snmp_char_ok(uint8_t c)
{
	if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
	    c == '_' || c == '.' || c == '-')
		return 1;
	return 0;
}


/* Checks the whole word before writing, so a bad name leaves the old one in place */
static uint8_t snmp_cli_community(void)
{
	__xdata uint8_t *s = &cmd_buffer[cmd_words_b[2]];
	uint8_t n;

	for (n = 0; s[n] && s[n] != ' '; n++)
		if (n == SNMP_COMM_MAX || !snmp_char_ok(s[n]))
			return 0;
	if (!n)
		return 0;
	memcpy(snmp_community, s, n);
	snmp_community[n] = 0;
	snmp_comm_len = n;
	return 1;
}


static void snmp_show(void)
{
	print_string("SNMP v1/v2c, read-only: ");
	if (snmp_enabled)
		print_string("on\n");
	else
		print_string("off\n");
	print_string("Community: ");
	print_string_x(snmp_community);
	write_char('\n');
}


void snmp_parse(void) __banked __reentrant
{
	if (cmd_words_len < 2) {
		snmp_show();
		return;
	}
	if (cmd_compare(1, "on")) {
		if (cmd_words_len != 2)
			goto err;
		if (snmp_enabled) {
			print_string("SNMP is already running\n");
			return;
		}
		if (!snmp_start()) {
			/* an error, so that /cmd fails and the line is not stored */
			err_status = ERR_INVALID_ARGUMENT;
			print_string("Error: no free UDP socket for SNMP\n");
			return;
		}
		print_string("Started SNMP on UDP port 161\n");
		return;
	}
	if (cmd_compare(1, "off")) {
		if (cmd_words_len != 2)
			goto err;
		snmp_stop();
		return;
	}
	if (cmd_words_len != 3 || !cmd_compare(1, "community"))
		goto err;
	if (!snmp_cli_community())
		goto err;
	return;
err:
	err_status = ERR_INVALID_ARGUMENT;
	print_string("Error: snmp [on|off|community <1-16 chars of A-Z a-z 0-9 _ . ->]\n");
}
